#pragma once

#include <opencv2/core.hpp>

namespace livim {

// Lives in core/ so the source layer does not depend on the export layer.
class IFrameSink {
public:
    virtual ~IFrameSink() = default;

    // Must copy `bgr`, whose buffer the source reuses, and must not block the source thread.
    virtual void append(const cv::Mat& bgr) = 0;
};

} // namespace livim
