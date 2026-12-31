#include "processing/PreprocessProcessor.hpp"

#include <algorithm>
#include <cmath>

#include <opencv2/imgproc.hpp>

namespace livim {

cv::Rect roiRect(const PreprocessParams& p, cv::Size size) {
    const auto toPixels = [](float fraction, int length) {
        return static_cast<int>(std::lround(static_cast<double>(fraction) * length));
    };
    const int x = std::clamp(toPixels(p.roiX, size.width), 0, size.width - 1);
    const int y = std::clamp(toPixels(p.roiY, size.height), 0, size.height - 1);
    const int w = std::clamp(toPixels(p.roiW, size.width), 1, size.width - x);
    const int h = std::clamp(toPixels(p.roiH, size.height), 1, size.height - y);
    return {x, y, w, h};
}

FrameRef PreprocessProcessor::process(const FrameRef& in, const ProcessorConfig& cfg) {
    if (in->space != MemSpace::Cpu || in->cpu.empty()) return in;

    const PreprocessParams& p = cfg.preprocess;
    const int divisor = std::clamp(p.downscale, 1, 8);
    const bool crop = p.roiMode == RoiMode::Crop;
    if (!crop && divisor == 1) return in;

    const cv::Mat& src = in->cpu;

    const cv::Rect roi = crop ? roiRect(p, src.size()) : cv::Rect(cv::Point(), src.size());

    // The pooled input frame is reused after this returns, so a plain crop has to be copied.
    cv::Mat cropped = src(roi);
    cv::Mat outMat;
    if (divisor > 1) {
        const int dw = std::max(1, cropped.cols / divisor);
        const int dh = std::max(1, cropped.rows / divisor);
        cv::resize(cropped, outMat, cv::Size(dw, dh), 0, 0, cv::INTER_AREA);
    } else {
        cropped.copyTo(outMat);
    }

    auto out = std::make_shared<Frame>(*in);
    out->cpu = outMat;
    out->width = outMat.cols;
    out->height = outMat.rows;
    return out;
}

} // namespace livim
