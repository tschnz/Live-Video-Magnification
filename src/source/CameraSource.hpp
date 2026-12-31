#pragma once

#include <cstdint>

#include <opencv2/videoio.hpp>

#include "source/CameraEnumerator.hpp"
#include "source/SourceBase.hpp"

namespace livim {

// Do not set CAP_PROP_BUFFERSIZE=1: dropped frames corrupt the temporal filters.
class CameraSource : public SourceBase {
public:
    CameraSource(CameraDevice device, FrameQueue* out, FramePool* pool, Instrumentation* instr);

    SourceKind kind() const override { return SourceKind::Camera; }
    bool open() override;
    bool isOpen() const override { return cap_.isOpened(); }
    double reportedFps() const override { return reportedFps_; }

protected:
    void run() override;

private:
    CameraDevice device_;
    cv::VideoCapture cap_;
    double reportedFps_ = 0.0;
};

} // namespace livim
