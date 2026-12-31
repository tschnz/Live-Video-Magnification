#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include "core/AtomicSharedPtr.hpp"
#include "core/Clock.hpp"
#include "core/Frame.hpp"
#include "core/PipelineTypes.hpp"
#include "source/ISource.hpp"

namespace livim {

class FramePool;
class Instrumentation;
class IFrameSink;
class LatestFrameMailbox;

struct RecordTarget {
    std::shared_ptr<IFrameSink> sink;
    LatestFrameMailbox*         preview = nullptr;
};

// Owns the thread and the pause and stop handling. Subclasses implement the grab loop in run().
class SourceBase : public ISource {
public:
    SourceBase(FrameQueue* out, FramePool* pool, Instrumentation* instr);
    ~SourceBase() override;

    void start() override;
    void stop() override;
    void play() override;
    void pause() override;
    void refresh() override;

    void setPlaybackFps(double fps) override;

    void setRecordTarget(std::shared_ptr<IFrameSink> sink, LatestFrameMailbox* preview) override;
    void clearRecordTarget() override;

    bool finished() const override { return finished_.load(std::memory_order_acquire); }

    int nativeChannels() const override { return nativeChannels_.load(std::memory_order_acquire); }

    cv::Size nativeSize() const override {
        return cv::Size(nativeWidth_.load(std::memory_order_acquire),
                        nativeHeight_.load(std::memory_order_acquire));
    }

protected:
    virtual void run() = 0;

    void setNativeChannels(int channels) {
        nativeChannels_.store(channels, std::memory_order_release);
    }

    void setNativeSize(int width, int height) {
        nativeWidth_.store(width, std::memory_order_release);
        nativeHeight_.store(height, std::memory_order_release);
    }

    bool stopRequested() const { return stop_.load(std::memory_order_acquire); }
    bool paused() const { return paused_.load(std::memory_order_acquire); }

    // nullptr when not recording.
    std::shared_ptr<RecordTarget> recordTarget() const {
        return recordTarget_.load(std::memory_order_acquire);
    }

    // Returns the time spent paused. `extraWake` ends the wait early, e.g. for a pending seek.
    Clock::duration waitWhilePaused(const std::function<bool()>& extraWake = {});

    void wakePauseWaiters();

    // nullptr when stopping.
    MutableFrameRef acquireFrame();

    // Sets everything except ptsUs from the image in `f.cpu`.
    void stampFrame(Frame& f);

    // The next frame does not follow on from the last one, so the temporal filters restart.
    void beginSegment() { ++segment_; }

    // Blocks while the queue is full. False when stopping.
    bool emit(FrameRef f);

    // Call resetPacing() whenever playback starts. paceFrame() blocks until the next frame is due and does
    // not catch up when late.
    void resetPacing() { pacingValid_ = false; }
    void paceFrame();

    FramePool* pool_;
    Instrumentation* instr_;

private:
    void emitLastFrameAgain();

    FrameQueue* out_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> paused_{true};
    std::atomic<bool> finished_{false};
    std::atomic<int> nativeChannels_{0};
    std::atomic<int> nativeWidth_{0};
    std::atomic<int> nativeHeight_{0};
    AtomicSharedPtr<RecordTarget> recordTarget_{nullptr};
    std::mutex pauseMu_;
    std::condition_variable pauseCv_;
    bool refreshRequested_ = false; // guarded by pauseMu_

    // Source thread only.
    std::uint64_t seq_ = 0;
    std::uint32_t segment_ = 0;
    FrameRef lastFrame_;

    // The GUI writes playbackIntervalUs_, the other two belong to the source thread.
    std::atomic<double> playbackIntervalUs_{1'000'000.0 / 30.0};
    Timestamp nextDeadline_{};
    bool pacingValid_ = false;
};

} // namespace livim
