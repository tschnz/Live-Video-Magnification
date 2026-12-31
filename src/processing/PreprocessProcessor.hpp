#pragma once

#include <opencv2/core.hpp>

#include "processing/IProcessor.hpp"

namespace livim {

// The ROI in pixels, at least 1 x 1 and inside `size`.
cv::Rect roiRect(const PreprocessParams& p, cv::Size size);

// Crops to the ROI in RoiMode::Crop, then downscales.
class PreprocessProcessor : public IProcessor {
public:
    MemSpace inputSpace() const override { return MemSpace::Cpu; }
    MemSpace outputSpace() const override { return MemSpace::Cpu; }

    FrameRef process(const FrameRef& in, const ProcessorConfig& cfg) override;
};

} // namespace livim
