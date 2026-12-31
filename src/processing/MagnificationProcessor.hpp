#pragma once

#include <opencv2/core.hpp>

#include "processing/IProcessor.hpp"
#include "processing/magnification/MagnifyCore.hpp"

namespace livim {

// CPU magnification. Resets its temporal state when the frame geometry, mode or levels change.
class MagnificationProcessor : public IProcessor {
public:
    MemSpace inputSpace() const override { return MemSpace::Cpu; }
    MemSpace outputSpace() const override { return MemSpace::Cpu; }

    FrameRef process(const FrameRef& in, const ProcessorConfig& cfg) override;
    void reset() override;

private:
    magcore::StructuralTracker tracker_;
    magcore::MotionState       motion_;
    magcore::ColorState        color_;
    magcore::RieszState        riesz_;
};

} // namespace livim
