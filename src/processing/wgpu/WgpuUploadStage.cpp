#include "processing/wgpu/WgpuUploadStage.hpp"

#include <memory>

#include "processing/wgpu/WgpuContext.hpp"
#include "processing/wgpu/WgpuOps.hpp"

namespace livim {

FrameRef WgpuUploadStage::process(const FrameRef& in, const ProcessorConfig&) {
    if (in->space == MemSpace::Gpu) return in;

    WgpuContext* ctx = WgpuContext::instance();
    // Without a device the frame stays on the CPU and passes through.
    if (!ctx || ctx->broken() || in->cpu.empty()) return in;

    const cv::Mat& src = in->cpu.isContinuous() ? in->cpu : in->cpu.clone();

    auto out = std::make_shared<Frame>(*in);
    out->wgpu = std::make_shared<WgpuMat>();
    wgpuUpload(*ctx, src, *out->wgpu);
    out->cpu.release();
    out->space = MemSpace::Gpu;
    return out;
}

} // namespace livim
