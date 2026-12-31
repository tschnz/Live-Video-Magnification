#pragma once

#include <opencv2/core.hpp>

namespace livim {

// Ordered, finite sequence of raw frames. Used from the export thread only.
class IExportFrameSource {
public:
    virtual ~IExportFrameSource() = default;

    virtual bool open() = 0;

    // After trimming. -1 = unknown.
    virtual int frameCount() const = 0;

    virtual cv::Size size() const = 0;

    // BGR8 or single channel. False at the end of the stream.
    virtual bool next(cv::Mat& outBgr) = 0;

    virtual void close() = 0;
};

} // namespace livim
