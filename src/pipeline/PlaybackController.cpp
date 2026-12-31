#include "pipeline/PlaybackController.hpp"

#include <algorithm>
#include <utility>
#include <vector>

#include "core/GpuSupport.hpp"
#include "export/RecordingBuffer.hpp"
#include "processing/ChainBuilder.hpp"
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
    // Unbind the renderer from the about-to-be-destroyed mailbox, independent of widget-vs-
    // controller destruction order. Worker threads are already joined.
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
    if (!source->open()) return false; // bad path / unsupported codec

    teardownThreads();
    factory_ = std::move(factory);
    cameraSource_ = false;
    playbackFps_ = 0.0; // follow the source's reported FPS until overridden
    startPipeline(std::move(source));
    state_ = State::Stopped; // loaded and paused at the start; play() begins playback
    return true;
}

bool PlaybackController::openCamera(int deviceIndex) {
    std::lock_guard<std::mutex> lg(mu_);
    SourceFactory factory = [this, deviceIndex] {
        return std::make_unique<CameraSource>(deviceIndex, &queue_, &pool_, &instr_);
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
    playbackFps_ = 0.0; // follow the source's reported FPS until overridden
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
    // Same processor list the Exporter uses, so live preview and export can never diverge.
    chain_->setProcessors(buildProcessors(pipelineMode_), rendererSpace);
}

void PlaybackController::startPipeline(std::unique_ptr<ISource> source) {
    // Re-arm shared infrastructure for a fresh run (threads must already be torn down).
    queue_.reset();
    // Camera: Drop, so the grab loop never stalls. File: Block, so no frame is ever lost.
    queue_.setPolicy(cameraSource_ ? OverflowPolicy::Drop : OverflowPolicy::Block);
    pool_.reset();
    instr_.reset();
    mailbox_.clear();

    chain_ = std::make_unique<ProcessingChain>(&queue_, &mailbox_, &instr_, &config_);
    installProcessors();

    source_ = std::move(source);
    source_->setLoop(loop_);

    // Seed the playback cadence before the thread starts so the first frame is paced correctly.
    reportedFps_ = source_->reportedFps();
    source_->setPlaybackFps(playbackFps_ > 0.0 ? playbackFps_ : reportedFps_);

    // magParams_.framerate is owned by the panel's Capture FPS and must survive a source rebuild.
    if (magParams_.framerate <= 0.0) magParams_.framerate = reportedFps_ > 0.0 ? reportedFps_ : 30.0;
    config_.publish(composeConfig());

    // Start the consumer before the producer so no frame waits on an unstarted chain.
    chain_->start();
    source_->start(); // begins paused
}

bool PlaybackController::play() {
    std::lock_guard<std::mutex> lg(mu_);
    if (!factory_) return true;

    if (source_ && !source_->finished()) {
        // A file parked at its end: restart from the beginning on Play.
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

    // Fresh source needed: after Stop (threads torn down) or a dead live source.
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
    // Seekable source (file): stay loaded but rewind and pause, so the timeline stays scrubbable
    // while stopped. Camera / finished sources are torn down; the next Play rebuilds from factory_.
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
    // Original-only view: bypass magnification entirely -- its output isn't displayed.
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
    // (x,y,w,h) are normalized to the CURRENTLY displayed image, so compose onto an active ROI to
    // keep it relative to the full source frame. New origin must use the OLD size.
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
    source_->play(); // make sure the camera is actually grabbing
    state_ = State::Playing;
    return true;
}

void PlaybackController::endCameraRecording() {
    std::lock_guard<std::mutex> lg(mu_);
    // Order matters: reject late appends FIRST, then quiesce the producer, then detach the target.
    if (recordBuf_) recordBuf_->close();
    if (source_) {
        source_->pause();
        source_->clearRecordTarget();
    }
    state_ = State::Paused;
    recordBuf_.reset(); // the caller still holds its own reference for takeFrames()
}

void PlaybackController::setPipelineMode(PipelineMode mode) {
    std::lock_guard<std::mutex> lg(mu_);
    if (mode == PipelineMode::Gpu && gpuUnavailableReason()) mode = PipelineMode::Cpu;
    if (mode == pipelineMode_) return;
    pipelineMode_ = mode;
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
    // Order matters for deadlock-freedom: unblock the queue and pool FIRST so a producer that
    // is blocked on push()/acquire() (backpressure) can return before we join its thread.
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

} // namespace livim
