#include "source/FileSource.hpp"

#include <algorithm>
#include <limits>
#include <utility>

#include "core/Instrumentation.hpp"
#include "core/Log.hpp"
#include "source/CaptureInfo.hpp"

namespace livim {

FileSource::FileSource(std::string path, FrameQueue* out, FramePool* pool, Instrumentation* instr)
    : SourceBase(out, pool, instr), path_(std::move(path)) {}

bool FileSource::open() {
    if (!cap_.open(path_)) {
        LIVIM_LOG_ERROR("cannot open " << path_);
        return false;
    }
    const double fps = cap_.get(cv::CAP_PROP_FPS);
    reportedFps_ = (fps > 1.0) ? fps : 30.0;
    frameIntervalUs_ = 1'000'000.0 / reportedFps_;

    // A count of 0 disables the timeline, see seekable().
    const double count = cap_.get(cv::CAP_PROP_FRAME_COUNT);
    frameCount_ = count > 0.0 ? static_cast<std::int64_t>(count) : 0;
    outFrame_.store(-1, std::memory_order_release);

    LIVIM_LOG_INFO("opened " << path_ << ": " << captureInfo(cap_) << ", " << count << " frames");

    // OpenCV opens files whose codec it cannot decode, and reveals channels and size only with a frame.
    cv::Mat probe;
    if (!cap_.read(probe) || probe.empty()) {
        LIVIM_LOG_ERROR("cannot decode the first frame");
        return false;
    }
    setNativeChannels(probe.channels());
    setNativeSize(probe.cols, probe.rows);
    cap_.set(cv::CAP_PROP_POS_FRAMES, 0);
    nextFrame_ = 0;
    return true;
}

std::int64_t FileSource::effectiveOut() const {
    const std::int64_t out = outFrame_.load(std::memory_order_acquire);
    if (out >= 0) return out;
    return frameCount_ > 0 ? frameCount_ : std::numeric_limits<std::int64_t>::max();
}

void FileSource::seekFrame(std::int64_t frame) {
    const std::int64_t in = inFrame_.load(std::memory_order_acquire);
    const std::int64_t hi = std::max<std::int64_t>(in, effectiveOut() - 1);
    reachedEnd_.store(false, std::memory_order_release);
    pendingSeekFrame_.store(std::clamp<std::int64_t>(frame, in, hi), std::memory_order_release);
    wakePauseWaiters(); // a paused thread has to render the new frame
}

void FileSource::setInOut(std::int64_t in, std::int64_t out) {
    const std::int64_t total = frameCount_ > 0 ? frameCount_ : std::numeric_limits<std::int64_t>::max();
    const std::int64_t o = out < 0 ? -1 : std::clamp<std::int64_t>(out, 1, total);
    const std::int64_t hi = (o < 0 ? total : o) - 1;
    inFrame_.store(std::clamp<std::int64_t>(in, 0, std::max<std::int64_t>(0, hi)),
                   std::memory_order_release);
    outFrame_.store(o, std::memory_order_release);
}

void FileSource::jumpTo(std::int64_t frame) {
    nextFrame_ = frame;
    cap_.set(cv::CAP_PROP_POS_FRAMES, static_cast<double>(frame));
    beginSegment();
    resetPacing();
}

void FileSource::parkAtEnd(std::int64_t lastFrame) {
    currentFrame_.store(std::max<std::int64_t>(0, lastFrame), std::memory_order_release);
    // Pause first: a play() that sees reachedEnd_ must not be paused again by this thread.
    pause();
    reachedEnd_.store(true, std::memory_order_release);
    resetPacing();
}

void FileSource::run() {
    while (!stopRequested()) {
        const Clock::duration paused =
            waitWhilePaused([this] { return pendingSeekFrame_.load(std::memory_order_acquire) >= 0; });
        if (stopRequested()) break;
        if (paused > Clock::duration::zero()) resetPacing();

        const std::int64_t seekTo = pendingSeekFrame_.exchange(-1, std::memory_order_acq_rel);
        const bool didSeek = seekTo >= 0;
        if (didSeek) {
            const std::int64_t maxFrame = frameCount_ > 0 ? frameCount_ - 1 : seekTo;
            jumpTo(std::clamp<std::int64_t>(seekTo, 0, std::max<std::int64_t>(0, maxFrame)));
            reachedEnd_.store(false, std::memory_order_release);
        }

        const bool isPaused = this->paused();
        if (isPaused && !didSeek) continue;

        const bool looping = loop_.load(std::memory_order_acquire) && !isPaused;
        const std::int64_t in = inFrame_.load(std::memory_order_acquire);
        if (!isPaused && nextFrame_ >= effectiveOut()) {
            if (!looping) {
                parkAtEnd(effectiveOut() - 1);
                continue;
            }
            jumpTo(in);
        }

        MutableFrameRef frame = acquireFrame();
        if (!frame) break;

        if (!cap_.read(frame->cpu)) {
            if (nextFrame_ < frameCount_)
                LIVIM_LOG_WARNING("cannot read frame " << nextFrame_ << " of " << frameCount_
                                                       << ", treating it as the end");
            // An unreadable in-point would loop forever without delivering a frame.
            if (looping && nextFrame_ != in) {
                jumpTo(in);
                continue;
            }
            parkAtEnd(frameCount_ > 0 ? frameCount_ - 1 : nextFrame_ - 1);
            continue;
        }

        const std::int64_t emitted = nextFrame_;
        ++nextFrame_;

        // A newer seek has already replaced this frame.
        if (didSeek && pendingSeekFrame_.load(std::memory_order_acquire) >= 0) continue;

        stampFrame(*frame);
        frame->ptsUs = static_cast<std::int64_t>(static_cast<double>(emitted) * frameIntervalUs_);
        currentFrame_.store(emitted, std::memory_order_release);

        if (instr_) instr_->onCaptured();
        if (!isPaused) paceFrame();
        if (!emit(std::move(frame))) break;
    }
}

} // namespace livim
