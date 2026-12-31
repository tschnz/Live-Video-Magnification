#include "processing/PreprocessProcessor.hpp"

#include <algorithm>
#include <cmath>

#include <opencv2/imgproc.hpp>

namespace livim {

FrameRef PreprocessProcessor::process(const FrameRef& in, const ProcessorConfig& cfg) {
    if (in->space != MemSpace::Cpu || in->cpu.empty()) return in;

    const PreprocessParams& p = cfg.preprocess;
    const int divisor = std::clamp(p.downscale, 1, 8);
    if (!p.roiEnabled && divisor == 1) return in;

    const cv::Mat& src = in->cpu;

    cv::Rect roi(0, 0, src.cols, src.rows);
    if (p.roiEnabled) {
        int x = static_cast<int>(std::lround(static_cast<double>(p.roiX) * src.cols));
        int y = static_cast<int>(std::lround(static_cast<double>(p.roiY) * src.rows));
        int w = static_cast<int>(std::lround(static_cast<double>(p.roiW) * src.cols));
        int h = static_cast<int>(std::lround(static_cast<double>(p.roiH) * src.rows));
        x = std::clamp(x, 0, src.cols - 1);
        y = std::clamp(y, 0, src.rows - 1);
        w = std::clamp(w, 1, src.cols - x);
        h = std::clamp(h, 1, src.rows - y);
        roi = cv::Rect(x, y, w, h);
    }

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
