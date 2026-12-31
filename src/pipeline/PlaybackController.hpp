#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <string>

#include "core/AtomicConfig.hpp"
#include "core/FramePool.hpp"
#include "core/Instrumentation.hpp"
#include "core/LatestFrameMailbox.hpp"
#include "core/PipelineTypes.hpp"
#include "processing/IProcessor.hpp"
#include "source/CameraEnumerator.hpp"

namespace livim {

class ISource;
class ProcessingChain;
class IVideoRenderer;
class RecordingBuffer;

// Owns the pipeline: source thread -> queue -> processing thread -> mailbox -> renderer.
class PlaybackController {
public:
    PlaybackController();
    ~PlaybackController();

    // Either of the two may be destroyed first.
    void bindRenderer(IVideoRenderer* renderer);

    // On failure the previous source stays open. A camera is always closed first, since only one handle can
    // have it, so check hasSource().
    bool openFile(const std::string& path);
    bool openCamera(const CameraDevice& device);
    bool hasSource();

    // False if the source had to be reopened and that failed.
    bool play();
    void pause();
    void stop();

    bool isPlaying();

    // True once a camera has stopped delivering frames. play() tries to reopen it.
    bool cameraLost();

    // Re-renders the paused frame, e.g. after something else was drawn into the mailbox.
    void refresh();

    // Kept across Stop and Play. No effect on a camera.
    void setLoop(bool enabled);

    // The source's native rate, 0 without a source.
    double reportedFps();

    // Kept across Stop and Play. A new source starts at its reported rate.
    void setPlaybackFps(double fps);

    bool seekable();
    std::int64_t frameCount();
    std::int64_t currentFrame();
    void seekFrame(std::int64_t frame);
    void setInOut(std::int64_t in, std::int64_t out); // out is exclusive, -1 = to the end

    // The target rate, or the reported rate when unset.
    double playbackFps();

    // True when a file has played to its end.
    bool atEnd();

    void publishConfig(ProcessorConfig cfg) { config_.publish(std::move(cfg)); }
    StatsSnapshot stats();
    void logPlayback(const StatsSnapshot& s);

    // The processing settings below apply live and are kept when the source changes.
    void setGrayscale(bool enabled);
    bool grayscaleEnabled();

    void setPipelineMode(PipelineMode mode);
    PipelineMode pipelineMode();

    // 1 = grayscale, 3 = BGR, 0 = no frame yet.
    int sourceChannels();

    void setMagnification(const MagnificationParams& params);
    MagnificationParams magnification();

    // Turns magnification off without losing its parameters.
    void setMagnificationActive(bool active);

    // For the current frame size, 0 if there is none.
    int maxPyramidLevels();

    // Divisor 1, 2, 4 or 8 per dimension.
    void setDownscale(int divisor);

    // Replaces the ROI. The rect is normalized to the displayed image, so inside a crop it refines it.
    void setRoi(RoiMode mode, float x, float y, float w, float h);

    // Keeps the region. No effect without an ROI.
    void setRoiMode(RoiMode mode);
    void clearRoi();

    PreprocessParams preprocess();

    // Routes the camera into `buffer`, bypassing magnification. Reopens a stopped camera. False if that
    // fails or no camera is selected.
    bool beginCameraRecording(std::shared_ptr<RecordingBuffer> buffer);

    // Pauses the camera. The caller then takes the frames from its own reference to the buffer.
    void endCameraRecording();

    LatestFrameMailbox* mailbox() { return &mailbox_; }
    Instrumentation* instrumentation() { return &instr_; }

private:
    enum class State { Idle, Playing, Paused, Stopped };

    using SourceFactory = std::function<std::unique_ptr<ISource>()>;

    void startPipeline(std::unique_ptr<ISource> source); // takes an opened source, starts paused
    bool rebuildPipeline();
    void installProcessors();
    void teardownThreads();  // keeps factory_

    bool isPlayingLocked() const; // caller holds mu_

    // Caller holds mu_.
    ProcessorConfig composeConfig() const;

    template <class F>
    void mutateConfig(F&& mutate) {
        std::lock_guard<std::mutex> lg(mu_);
        mutate();
        config_.publish(composeConfig());
    }

    // For changes to the picture itself, not only its motion. Also redraws when paused.
    template <class F>
    void mutatePicture(F&& mutate) {
        mutateConfig(std::forward<F>(mutate));
        refresh();
    }

    static constexpr std::size_t kPoolCapacity = 12;
    static constexpr std::size_t kQueueCapacity = 2;

    FramePool pool_;
    FrameQueue queue_;
    LatestFrameMailbox mailbox_;
    Instrumentation instr_;
    AtomicConfig<ProcessorConfig> config_;

    SourceFactory factory_; // recreates the current source for Stop and Play
    std::unique_ptr<ISource> source_;
    std::unique_ptr<ProcessingChain> chain_;
    IVideoRenderer* renderer_ = nullptr;

    State state_ = State::Idle;

    // Kept across source rebuilds.
    bool loop_ = false;
    bool cameraSource_ = false;
    PipelineMode pipelineMode_ = PipelineMode::Cpu;
    bool grayscale_ = false;
    PreprocessParams preprocess_;
    MagnificationParams magParams_;
    bool magnifyActive_ = true;
    double playbackFps_ = 0.0;  // 0 = the source's reported rate
    double reportedFps_ = 0.0;

    std::shared_ptr<RecordingBuffer> recordBuf_; // set only while recording
    std::mutex mu_;
};

} // namespace livim
