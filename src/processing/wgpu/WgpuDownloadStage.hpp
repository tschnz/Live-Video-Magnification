#pragma once

#include "processing/IProcessor.hpp"

namespace livim {

class WgpuDownloadStage : public IProcessor {
public:
    MemSpace inputSpace() const override { return MemSpace::Gpu; }
    MemSpace outputSpace() const override { return MemSpace::Cpu; }

    FrameRef process(const FrameRef& in, const ProcessorConfig& cfg) override;
};

} // namespace livim
