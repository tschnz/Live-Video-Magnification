#include "processing/wgpu/WgpuUploadStage.hpp"

#include <memory>

#include "processing/wgpu/WgpuContext.hpp"
#include "processing/wgpu/WgpuOps.hpp"

namespace livim {

FrameRef WgpuUploadStage::process(const FrameRef& in, const ProcessorConfig&) {
    if (in->space == MemSpace::Gpu || in->cpu.empty()) return in;

    WgpuContext& ctx = WgpuContext::require();
    const cv::Mat& src = in->cpu.isContinuous() ? in->cpu : in->cpu.clone();

    auto out = std::make_shared<Frame>(*in);
    out->wgpu = std::make_shared<WgpuMat>();
    wgpuUpload(ctx, src, *out->wgpu);
    out->cpu.release();
    out->space = MemSpace::Gpu;
    return out;
}

} // namespace livim
