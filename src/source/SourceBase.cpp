#include "source/SourceBase.hpp"

#include <algorithm>
#include <chrono>
#include <exception>
#include <thread>
#include <utility>

#include "core/FramePool.hpp"
#include "core/IFrameSink.hpp"
#include "core/Instrumentation.hpp"
#include "core/Log.hpp"

namespace livim {

SourceBase::SourceBase(FrameQueue* out, FramePool* pool, Instrumentation* instr)
    : pool_(pool), instr_(instr), out_(out) {}

SourceBase::~SourceBase() { stop(); }

void SourceBase::start() {
    if (thread_.joinable()) return;
    thread_ = std::thread([this] {
        try {
            run();
        } catch (const std::exception& e) {
            LIVIM_LOG_ERROR("the source stopped: " << e.what());
        }
        finished_.store(!stop_.load(std::memory_order_acquire), std::memory_order_release);
    });
}

void SourceBase::stop() {
    stop_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lg(pauseMu_);
        paused_.store(false, std::memory_order_release);
    }
    pauseCv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void SourceBase::play() {
    {
        std::lock_guard<std::mutex> lg(pauseMu_);
        paused_.store(false, std::memory_order_release);
        refreshRequested_ = false;
    }
    pauseCv_.notify_all();
}

void SourceBase::pause() {
    std::lock_guard<std::mutex> lg(pauseMu_);
    paused_.store(true, std::memory_order_release);
}

void SourceBase::refresh() {
    {
        std::lock_guard<std::mutex> lg(pauseMu_);
        if (!paused_.load(std::memory_order_acquire)) return;
        refreshRequested_ = true;
    }
    pauseCv_.notify_all();
}

Clock::duration SourceBase::waitWhilePaused(const std::function<bool()>& extraWake) {
    std::unique_lock<std::mutex> lk(pauseMu_);
    auto resumed = [&] {
        return !paused_.load(std::memory_order_acquire) || stop_.load(std::memory_order_acquire) ||
               (extraWake && extraWake());
    };
    if (resumed()) return Clock::duration::zero();
    const Timestamp start = now();
    while (!resumed()) {
        pauseCv_.wait(lk, [&] { return refreshRequested_ || resumed(); });
        if (std::exchange(refreshRequested_, false) && !resumed()) {
            lk.unlock();
            emitLastFrameAgain();
            lk.lock();
        }
    }
    return now() - start;
}

void SourceBase::emitLastFrameAgain() {
    if (!lastFrame_) return;
    auto again = std::make_shared<Frame>(*lastFrame_);
    again->cpu = lastFrame_->cpu.clone(); // the pool reuses the original's buffer
    again->seq = seq_++;
    again->captureTs = now();
    if (instr_) instr_->onCaptured();
    (void)emit(std::move(again));
}

void SourceBase::wakePauseWaiters() {
    std::lock_guard<std::mutex> lg(pauseMu_);
    pauseCv_.notify_all();
}

void SourceBase::setPlaybackFps(double fps) {
    if (fps < 0.1) fps = 0.1;
    playbackIntervalUs_.store(1'000'000.0 / fps, std::memory_order_relaxed);
}

void SourceBase::setRecordTarget(std::shared_ptr<IFrameSink> sink, LatestFrameMailbox* preview) {
    auto target = std::make_shared<RecordTarget>();
    target->sink = std::move(sink);
    target->preview = preview;
    recordTarget_.store(std::move(target), std::memory_order_release);
}

void SourceBase::clearRecordTarget() {
    recordTarget_.store(nullptr, std::memory_order_release);
}

void SourceBase::paceFrame() {
    const auto interval = std::chrono::duration_cast<Clock::duration>(
        std::chrono::duration<double, std::micro>(
            playbackIntervalUs_.load(std::memory_order_relaxed)));
    const Timestamp t = now();
    if (!pacingValid_) {
        nextDeadline_ = t;
        pacingValid_ = true;
    }
    nextDeadline_ += interval;
    if (t >= nextDeadline_) {
        nextDeadline_ = now(); // too late: continue from now without catching up
        return;
    }
    // sleep_until cannot be interrupted, so sleep in slices to notice stop() within 20 ms.
    while (!stopRequested()) {
        const Timestamp n = now();
        if (n >= nextDeadline_) break;
        std::this_thread::sleep_until(std::min(nextDeadline_, n + std::chrono::milliseconds(20)));
    }
}

MutableFrameRef SourceBase::acquireFrame() {
    if (stopRequested()) return nullptr;
    return pool_->acquire();
}

void SourceBase::stampFrame(Frame& f) {
    const int channels = f.cpu.channels();
    f.seq = seq_++;
    f.segment = segment_;
    f.captureTs = now();
    f.width = f.cpu.cols;
    f.height = f.cpu.rows;
    f.format = (channels == 1) ? PixelFormat::Gray8 : PixelFormat::BGR8;
    f.space = MemSpace::Cpu;
    setNativeChannels(channels);
}

bool SourceBase::emit(FrameRef f) {
    if (stopRequested()) return false;
    lastFrame_ = f;
    return out_->push(std::move(f));
}

} // namespace livim
