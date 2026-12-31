#pragma once

#include "processing/IProcessor.hpp"

namespace livim {

// Crops to the ROI, then downscales.
class PreprocessProcessor : public IProcessor {
public:
    MemSpace inputSpace() const override { return MemSpace::Cpu; }
    MemSpace outputSpace() const override { return MemSpace::Cpu; }

    FrameRef process(const FrameRef& in, const ProcessorConfig& cfg) override;
};

} // namespace livim
