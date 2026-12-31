#pragma once

#include "processing/IProcessor.hpp"

namespace livim {

class WgpuUploadStage : public IProcessor {
public:
    MemSpace inputSpace() const override { return MemSpace::Cpu; }
    MemSpace outputSpace() const override { return MemSpace::Gpu; }

    FrameRef process(const FrameRef& in, const ProcessorConfig& cfg) override;
};

} // namespace livim
