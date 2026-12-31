#include "processing/wgpu/WgpuMagnificationProcessor.hpp"

#include <algorithm>
#include <memory>
#include <utility>

#include "processing/magnification/SpatialFilter.hpp"
#include "processing/wgpu/WgpuContext.hpp"

namespace livim {

void WgpuMagnificationProcessor::reset() {
    motion_.reset();
    riesz_.reset();
    color_.reset();
    tracker_.reset();
}

FrameRef WgpuMagnificationProcessor::process(const FrameRef& in, const ProcessorConfig& cfg) {
    const MagnificationParams& p = cfg.magnification;
    WgpuContext* ctx = WgpuContext::instance();

    const bool runnable = p.mode != MagnificationMode::None && ctx && !ctx->broken() &&
                          in->space == MemSpace::Gpu && in->wgpu && !in->wgpu->empty() &&
                          (in->wgpu->channels == 1 || in->wgpu->channels == 3);
    if (!runnable) {
        if (tracker_.mode != MagnificationMode::None) {
            motion_.reset();
            riesz_.reset();
            color_.reset();
            tracker_.disable();
        }
        return in;
    }

    const cv::Size size = in->wgpu->size();
    const int maxLevels = calculateMaxLevels(size);
    if (maxLevels < 1) return in;
    const int levels = std::clamp(p.levels, 1, maxLevels);
    const int channels = in->wgpu->channels;

    if (tracker_.update(cfg, levels, channels, size)) {
        motion_.reset();
        riesz_.reset();
        color_.reset();
    }

    WgpuMat out8u;
    bool produced = false;
    if (p.mode == MagnificationMode::Laplace)
        produced = wgpu_magcore::magnifyMotionWgpu(*ctx, *in->wgpu, p, levels, motion_, out8u);
    else if (p.mode == MagnificationMode::Color)
        produced = wgpu_magcore::magnifyColorWgpu(*ctx, *in->wgpu, p, levels, color_, out8u);
    else
        produced = wgpu_magcore::magnifyRieszWgpu(*ctx, *in->wgpu, p, levels, riesz_, out8u);
    if (!produced) return in;

    auto out = std::make_shared<Frame>(*in);
    out->cpu = cv::Mat();
    out->wgpu = std::make_shared<WgpuMat>(std::move(out8u));
    out->format = channels >= 3 ? PixelFormat::BGR8 : PixelFormat::Gray8;
    out->space = MemSpace::Gpu;
    return out;
}

} // namespace livim
