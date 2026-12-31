#pragma once

#include "processing/IProcessor.hpp"
#include "processing/magnification/MagnifyCore.hpp"
#include "processing/wgpu/WgpuMagnifyCore.hpp"

namespace livim {

// GPU counterpart of MagnificationProcessor. Passes the frame through when there is no usable device.
class WgpuMagnificationProcessor : public IProcessor {
public:
    MemSpace inputSpace() const override { return MemSpace::Gpu; }
    MemSpace outputSpace() const override { return MemSpace::Gpu; }

    FrameRef process(const FrameRef& in, const ProcessorConfig& cfg) override;
    void reset() override;

private:
    magcore::StructuralTracker    tracker_;
    wgpu_magcore::WgpuMotionState motion_;
    wgpu_magcore::WgpuRieszState  riesz_;
    wgpu_magcore::WgpuColorState  color_;
};

} // namespace livim
