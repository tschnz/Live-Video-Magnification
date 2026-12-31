#include "processing/wgpu/WgpuDownloadStage.hpp"

#include <memory>
#include <stdexcept>
#include <string>

#include "processing/wgpu/WgpuContext.hpp"
#include "processing/wgpu/WgpuOps.hpp"

namespace livim {

FrameRef WgpuDownloadStage::process(const FrameRef& in, const ProcessorConfig&) {
    if (in->space == MemSpace::Cpu) return in;

    WgpuContext* ctx = WgpuContext::instance();
    if (!ctx || !in->wgpu || in->wgpu->empty())
        throw std::runtime_error("WgpuDownloadStage: Gpu frame without a WebGPU payload");

    auto out = std::make_shared<Frame>(*in);
    // Detach first, or the readback would write into in->cpu's buffer.
    out->cpu = cv::Mat();
    if (!wgpuDownload(*ctx, *in->wgpu, out->cpu))
        throw std::runtime_error("WgpuDownloadStage: readback failed (" + ctx->lastError() + ")");
    out->wgpu.reset();
    out->space = MemSpace::Cpu;
    return out;
}

} // namespace livim
