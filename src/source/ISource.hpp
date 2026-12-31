#pragma once

#include <cstdint>
#include <memory>

#include <opencv2/core/types.hpp>

namespace livim {

class IFrameSink;
class LatestFrameMailbox;

enum class SourceKind { File, Camera };

// Runs its own thread. Lifecycle: open(), start(), play() / pause(), stop().
class ISource {
public:
    virtual ~ISource() = default;

    virtual SourceKind kind() const = 0;

    virtual bool open() = 0;
    virtual bool isOpen() const = 0;

    // The thread starts paused.
    virtual void start() = 0;

    // Unblocks any wait and joins the thread.
    virtual void stop() = 0;

    virtual void play() = 0;
    virtual void pause() = 0;

    // Emits the current frame again while paused, so changed settings show up.
    virtual void refresh() = 0;

    virtual void setLoop(bool /*enabled*/) {}

    // Native rate in Hz, 0 = unknown.
    virtual double reportedFps() const { return 0.0; }

    // 1 = grayscale, 3 = BGR; 0 until the first frame is grabbed.
    virtual int nativeChannels() const { return 0; }

    // 0x0 until the first frame is grabbed.
    virtual cv::Size nativeSize() const { return cv::Size(0, 0); }

    // Upper limit for the rate at which frames are emitted.
    virtual void setPlaybackFps(double /*fps*/) {}

    // Clones each grabbed frame into the sink and shows it raw in the preview, bypassing the queue.
    virtual void setRecordTarget(std::shared_ptr<IFrameSink> /*sink*/,
                                 LatestFrameMailbox* /*preview*/) {}
    virtual void clearRecordTarget() {}

    // The defaults describe a live source that cannot seek.
    virtual bool seekable() const { return false; }
    virtual std::int64_t frameCount() const { return 0; }   // 0 = unknown or live
    virtual std::int64_t currentFrame() const { return 0; } // latest emitted frame
    virtual void seekFrame(std::int64_t /*frame*/) {}
    // Limits playback to [in, out), out < 0 = to the end. Seeking is not limited.
    virtual void setInOut(std::int64_t /*in*/, std::int64_t /*out*/) {}

    // True when a file is parked at its end or out-point. It can still seek.
    virtual bool atEnd() const { return false; }

    // True once the grab loop ended on its own, not through stop().
    virtual bool finished() const = 0;
};

} // namespace livim
