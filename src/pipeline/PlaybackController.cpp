#include "pipeline/PlaybackController.hpp"

#include <algorithm>
#include <utility>
#include <vector>

#include "core/GpuSupport.hpp"
#include "core/Log.hpp"
#include "export/RecordingBuffer.hpp"
#include "processing/ChainBuilder.hpp"
#include "processing/ConfigArgs.hpp"
#include "processing/ProcessingChain.hpp"
#include "processing/magnification/SpatialFilter.hpp"
#include "source/CameraSource.hpp"
#include "source/FileSource.hpp"
#include "core/IVideoRenderer.hpp"

namespace livim {

PlaybackController::PlaybackController()
    : pool_(kPoolCapacity), queue_(kQueueCapacity) {
    if (!gpuUnavailableReason()) pipelineMode_ = PipelineMode::Gpu;
}

PlaybackController::~PlaybackController() {
    teardownThreads();
    // The renderer may outlive the mailbox.
    if (renderer_) renderer_->bindMailbox(nullptr);
}

void PlaybackController::bindRenderer(IVideoRenderer* renderer) {
    std::lock_guard<std::mutex> lg(mu_);
    renderer_ = renderer;
    if (renderer_) renderer_->bindMailbox(&mailbox_);
}

bool PlaybackController::openFile(const std::string& path) {
    std::lock_guard<std::mutex> lg(mu_);
    SourceFactory factory = [this, path] {
        return std::make_unique<FileSource>(path, &queue_, &pool_, &instr_);
    };
    std::unique_ptr<ISource> source = factory();
    if (!source->open()) return false;

    teardownThreads();
    factory_ = std::move(factory);
    cameraSource_ = false;
    playbackFps_ = 0.0; // 0 = the source's reported rate
    startPipeline(std::move(source));
    state_ = State::Stopped;
    return true;
}

bool PlaybackController::openCamera(const CameraDevice& device) {
    std::lock_guard<std::mutex> lg(mu_);
    SourceFactory factory = [this, device] {
        return std::make_unique<CameraSource>(device, &queue_, &pool_, &instr_);
    };
    if (cameraSource_) { // it may be the same device
        teardownThreads();
        factory_ = nullptr;
        cameraSource_ = false;
        state_ = State::Idle;
    }
    std::unique_ptr<ISource> source = factory();
    if (!source->open()) return false;

    teardownThreads();
    factory_ = std::move(factory);
    cameraSource_ = true;
    playbackFps_ = 0.0; // 0 = the source's reported rate
    startPipeline(std::move(source));
    state_ = State::Stopped;
    return true;
}

bool PlaybackController::hasSource() {
    std::lock_guard<std::mutex> lg(mu_);
    return factory_ != nullptr;
}

bool PlaybackController::rebuildPipeline() {
    teardownThreads();
    std::unique_ptr<ISource> source = factory_();
    if (!source->open()) {
        state_ = State::Stopped;
        return false;
    }
    startPipeline(std::move(source));
    return true;
}

void PlaybackController::installProcessors() {
    const MemSpace rendererSpace =
        (pipelineMode_ == PipelineMode::Gpu && renderer_ &&
         renderer_->preferredInputSpace() == MemSpace::Gpu)
            ? MemSpace::Gpu
            : MemSpace::Cpu;
    chain_->setProcessors(buildProcessors(pipelineMode_), rendererSpace);
}

void PlaybackController::startPipeline(std::unique_ptr<ISource> source) {
    queue_.reset();
    // A camera's grab loop must never stall, and a file must never lose a frame.
    queue_.setPolicy(cameraSource_ ? OverflowPolicy::Drop : OverflowPolicy::Block);
    pool_.reset();
    instr_.reset();
    mailbox_.clear();

    chain_ = std::make_unique<ProcessingChain>(&queue_, &mailbox_, &instr_, &config_);
    installProcessors();

    source_ = std::move(source);
    source_->setLoop(loop_);

    // Before start(), so the first frame is paced correctly.
    reportedFps_ = source_->reportedFps();
    source_->setPlaybackFps(playbackFps_ > 0.0 ? playbackFps_ : reportedFps_);

    // The Capture FPS set by the user must survive a source rebuild.
    if (magParams_.framerate <= 0.0) magParams_.framerate = reportedFps_ > 0.0 ? reportedFps_ : 30.0;
    config_.publish(composeConfig());

    // Consumer before producer, so no frame waits on a stopped chain.
    chain_->start();
    source_->start(); // begins paused
}

bool PlaybackController::play() {
    std::lock_guard<std::mutex> lg(mu_);
    if (!factory_) return true;

    if (source_ && !source_->finished()) {
        if (source_->atEnd()) {
            source_->seekFrame(0);
            source_->play();
            state_ = State::Playing;
            return true;
        }
        if (state_ != State::Playing) {
            source_->play();
            state_ = State::Playing;
        }
        return true;
    }

    // Stopped, or a live source that died.
    if (!rebuildPipeline()) return false;
    source_->play();
    state_ = State::Playing;
    return true;
}

void PlaybackController::pause() {
    std::lock_guard<std::mutex> lg(mu_);
    if (source_ && !source_->finished() && state_ == State::Playing) {
        source_->pause();
        state_ = State::Paused;
    }
}

void PlaybackController::stop() {
    std::lock_guard<std::mutex> lg(mu_);
    // A file stays loaded, so the timeline can be scrubbed while stopped.
    if (source_ && !source_->finished() && source_->seekable()) {
        source_->pause();
        source_->seekFrame(0);
        state_ = State::Stopped;
        return;
    }
    teardownThreads();
    state_ = State::Stopped;
}

bool PlaybackController::isPlaying() {
    std::lock_guard<std::mutex> lg(mu_);
    return isPlayingLocked();
}

bool PlaybackController::isPlayingLocked() const {
    return state_ == State::Playing && source_ && !source_->finished() && !source_->atEnd();
}

bool PlaybackController::cameraLost() {
    std::lock_guard<std::mutex> lg(mu_);
    return cameraSource_ && source_ && source_->finished();
}

void PlaybackController::refresh() {
    std::lock_guard<std::mutex> lg(mu_);
    if (source_) source_->refresh();
}

void PlaybackController::setLoop(bool enabled) {
    std::lock_guard<std::mutex> lg(mu_);
    loop_ = enabled;
    if (source_) source_->setLoop(enabled);
}

ProcessorConfig PlaybackController::composeConfig() const {
    ProcessorConfig cfg;
    cfg.grayscale = grayscale_;
    cfg.preprocess = preprocess_;
    cfg.magnification = magParams_;
    // The original view does not show the output.
    if (!magnifyActive_) cfg.magnification.mode = MagnificationMode::None;
    return cfg;
}

void PlaybackController::setGrayscale(bool enabled) {
    mutatePicture([&] { grayscale_ = enabled; });
}

bool PlaybackController::grayscaleEnabled() {
    std::lock_guard<std::mutex> lg(mu_);
    return grayscale_;
}

void PlaybackController::setMagnification(const MagnificationParams& params) {
    mutateConfig([&] {
        magParams_ = params;
        if (magParams_.framerate <= 0.0) magParams_.framerate = reportedFps_ > 0.0 ? reportedFps_ : 30.0;
    });
}

void PlaybackController::setMagnificationActive(bool active) {
    mutateConfig([&] { magnifyActive_ = active; });
}

MagnificationParams PlaybackController::magnification() {
    std::lock_guard<std::mutex> lg(mu_);
    return magParams_;
}

int PlaybackController::maxPyramidLevels() {
    std::lock_guard<std::mutex> lg(mu_);
    return source_ ? calculateMaxLevels(source_->nativeSize()) : 0;
}

void PlaybackController::setDownscale(int divisor) {
    mutatePicture([&] { preprocess_.downscale = std::clamp(divisor, 1, 8); });
}

void PlaybackController::setRoi(float x, float y, float w, float h) {
    // The rect is relative to the displayed image, which may already be cropped. The origin needs the
    // old size.
    mutatePicture([&] {
        if (preprocess_.roiEnabled) {
            preprocess_.roiX += x * preprocess_.roiW;
            preprocess_.roiY += y * preprocess_.roiH;
            preprocess_.roiW *= w;
            preprocess_.roiH *= h;
        } else {
            preprocess_.roiEnabled = true;
            preprocess_.roiX = x;
            preprocess_.roiY = y;
            preprocess_.roiW = w;
            preprocess_.roiH = h;
        }
    });
}

void PlaybackController::clearRoi() {
    mutatePicture([&] {
        preprocess_.roiEnabled = false;
        preprocess_.roiX = 0.0f;
        preprocess_.roiY = 0.0f;
        preprocess_.roiW = 1.0f;
        preprocess_.roiH = 1.0f;
    });
}

PreprocessParams PlaybackController::preprocess() {
    std::lock_guard<std::mutex> lg(mu_);
    return preprocess_;
}

bool PlaybackController::beginCameraRecording(std::shared_ptr<RecordingBuffer> buffer) {
    std::lock_guard<std::mutex> lg(mu_);
    if (!cameraSource_) return false;
    if ((!source_ || source_->finished()) && !rebuildPipeline()) return false;
    recordBuf_ = std::move(buffer);
    source_->setRecordTarget(recordBuf_, &mailbox_);
    source_->play();
    state_ = State::Playing;
    return true;
}

void PlaybackController::endCameraRecording() {
    std::lock_guard<std::mutex> lg(mu_);
    // Order matters: reject late appends, then pause the producer, then detach the target.
    if (recordBuf_) recordBuf_->close();
    if (source_) {
        source_->pause();
        source_->clearRecordTarget();
    }
    state_ = State::Paused;
    recordBuf_.reset(); // the caller holds its own reference
}

void PlaybackController::setPipelineMode(PipelineMode mode) {
    std::lock_guard<std::mutex> lg(mu_);
    if (mode == PipelineMode::Gpu && gpuUnavailableReason()) mode = PipelineMode::Cpu;
    if (mode == pipelineMode_) return;
    pipelineMode_ = mode;
    LIVIM_LOG_INFO("engine: " << (mode == PipelineMode::Gpu ? "GPU" : "CPU"));
    if (chain_) installProcessors();
}

PipelineMode PlaybackController::pipelineMode() {
    std::lock_guard<std::mutex> lg(mu_);
    return pipelineMode_;
}

int PlaybackController::sourceChannels() {
    std::lock_guard<std::mutex> lg(mu_);
    return source_ ? source_->nativeChannels() : 0;
}

double PlaybackController::reportedFps() {
    std::lock_guard<std::mutex> lg(mu_);
    return reportedFps_;
}

void PlaybackController::setPlaybackFps(double fps) {
    std::lock_guard<std::mutex> lg(mu_);
    playbackFps_ = fps;
    if (source_) source_->setPlaybackFps(fps);
}

bool PlaybackController::seekable() {
    std::lock_guard<std::mutex> lg(mu_);
    return source_ && source_->seekable();
}

std::int64_t PlaybackController::frameCount() {
    std::lock_guard<std::mutex> lg(mu_);
    return source_ ? source_->frameCount() : 0;
}

std::int64_t PlaybackController::currentFrame() {
    std::lock_guard<std::mutex> lg(mu_);
    return source_ ? source_->currentFrame() : 0;
}

void PlaybackController::seekFrame(std::int64_t frame) {
    std::lock_guard<std::mutex> lg(mu_);
    if (!source_) return;
    // A source parked at its end stays paused after the seek.
    if (source_->atEnd() && state_ == State::Playing) state_ = State::Paused;
    source_->seekFrame(frame);
}

void PlaybackController::setInOut(std::int64_t in, std::int64_t out) {
    std::lock_guard<std::mutex> lg(mu_);
    if (source_) source_->setInOut(in, out);
}

double PlaybackController::playbackFps() {
    std::lock_guard<std::mutex> lg(mu_);
    return playbackFps_ > 0.0 ? playbackFps_ : reportedFps_;
}

bool PlaybackController::atEnd() {
    std::lock_guard<std::mutex> lg(mu_);
    return source_ && source_->atEnd();
}

void PlaybackController::teardownThreads() {
    // Unblock queue and pool before joining, or a producer blocked on push() or acquire() deadlocks.
    queue_.stop();
    pool_.stop();

    if (source_) {
        source_->stop();
        source_.reset();
    }
    if (chain_) {
        chain_->stop();
        chain_.reset();
    }
    mailbox_.clear();
}

StatsSnapshot PlaybackController::stats() {
    instr_.setSourceDrops(queue_.drops());
    instr_.setQueueDepth(queue_.size());
    return instr_.snapshot(isPlaying());
}

void PlaybackController::logPlayback(const StatsSnapshot& s) {
    std::lock_guard<std::mutex> lg(mu_);
    LIVIM_LOG_INFO("playing at " << s.fps << " of " << (playbackFps_ > 0.0 ? playbackFps_ : reportedFps_)
                   << " fps, latency " << s.latencyMeanMs << " ms (p95 " << s.latencyP95Ms << "), frames: "
                   << s.captured << " read, " << s.processed << " processed, " << s.displayed << " displayed, "
                   << s.sourceDrops << " dropped, " << s.procErrors << " failed, " << s.readErrors
                   << " unreadable; settings: " << configArgs(composeConfig())
                   << (pipelineMode_ == PipelineMode::Gpu ? " --gpu" : ""));
}

} // namespace livim
