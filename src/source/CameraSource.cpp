#include "source/CameraSource.hpp"

#include <chrono>
#include <optional>
#include <thread>
#include <utility>

#include <opencv2/videoio/registry.hpp>

#include "core/IFrameSink.hpp"
#include "core/Instrumentation.hpp"
#include "core/LatestFrameMailbox.hpp"
#include "core/Log.hpp"
#include "source/CaptureInfo.hpp"

namespace livim {
namespace {

// An unplugged camera fails every read at once, so space out the retries before giving up.
constexpr std::chrono::milliseconds kReadRetryDelay{20};
constexpr std::chrono::seconds kReadFailureLimit{2};

// -1 if the camera is gone.
int currentIndex(const CameraDevice& device) {
    if (device.id.empty()) return device.index;
    for (const CameraDevice& d : enumerateCameras())
        if (d.id == device.id) return d.index;
    return -1;
}

} // namespace

CameraSource::CameraSource(CameraDevice device, FrameQueue* out, FramePool* pool, Instrumentation* instr)
    : SourceBase(out, pool, instr), device_(std::move(device)) {}

bool CameraSource::open() {
    const int index = currentIndex(device_);
    if (index < 0) {
        LIVIM_LOG_ERROR("camera \"" << device_.name << "\" is not connected");
        return false;
    }

    bool opened = false;
    for (const int api : preferredCaptureApis()) {
        if (cap_.open(index, api)) {
            opened = true;
            break;
        }
        LIVIM_LOG_WARNING("cannot open camera \"" << device_.name << "\" (index " << index << ") with "
                          << cv::videoio_registry::getBackendName(static_cast<cv::VideoCaptureAPIs>(api)));
    }
    if (!opened) return false;

    // A stuck read would block teardown, which joins this thread. Not every backend honors this.
    cap_.set(cv::CAP_PROP_READ_TIMEOUT_MSEC, 5000);

#ifdef __APPLE__
    // OpenCV reports the lowest rate the camera may drop to. Setting a rate makes the lowest and the
    // highest equal, using the supported maximum closest to 30.
    cap_.set(cv::CAP_PROP_FPS, 30.0);
#endif

    // Webcam backends often report 0 or garbage.
    const double fps = cap_.get(cv::CAP_PROP_FPS);
    reportedFps_ = (fps > 1.0) ? fps : 30.0;

    LIVIM_LOG_INFO("opened camera \"" << device_.name << "\": " << captureInfo(cap_));

    // OpenCV reveals channels and size only with a decoded frame.
    cv::Mat probe;
    if (cap_.read(probe)) {
        setNativeChannels(probe.channels());
        setNativeSize(probe.cols, probe.rows);
    } else {
        LIVIM_LOG_WARNING("the camera sent no first frame");
    }
    return true;
}

void CameraSource::run() {
    // Never paced: reading slower than the camera adds latency and makes the driver drop frames.
    std::optional<Timestamp> failingSince;
    while (!stopRequested()) {
        if (waitWhilePaused() > Clock::duration::zero()) {
            beginSegment();
            failingSince.reset();
        }
        if (stopRequested()) break;

        MutableFrameRef frame = acquireFrame();
        if (!frame) break;

        if (!cap_.read(frame->cpu)) {
            if (stopRequested()) break;
            if (instr_) instr_->onSourceReadError();
            if (!failingSince) failingSince = now();
            if (now() - *failingSince >= kReadFailureLimit) {
                LIVIM_LOG_ERROR("camera \"" << device_.name << "\" stopped sending frames");
                break;
            }
            std::this_thread::sleep_for(kReadRetryDelay);
            continue;
        }
        failingSince.reset();

        stampFrame(*frame);
        // A live feed has no timestamps of its own.
        frame->ptsUs = std::chrono::duration_cast<std::chrono::microseconds>(
                           frame->captureTs.time_since_epoch())
                           .count();

        if (instr_) instr_->onCaptured();

        if (const auto target = recordTarget()) {
            if (target->sink) target->sink->append(frame->cpu);
            if (target->preview) {
                auto df = std::make_shared<DisplayFrame>();
                df->processed = frame;
                df->original = frame;
                target->preview->publish(std::move(df));
            }
            continue; // recording bypasses the queue
        }

        if (!emit(std::move(frame))) break;
    }
}

} // namespace livim
