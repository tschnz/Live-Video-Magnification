#include "processing/ChainBuilder.hpp"

#include <cstddef>
#include <utility>

#include "processing/GrayscaleProcessor.hpp"
#include "processing/MagnificationProcessor.hpp"
#include "processing/PreprocessProcessor.hpp"
#include "processing/wgpu/WgpuDownloadStage.hpp"
#include "processing/wgpu/WgpuMagnificationProcessor.hpp"
#include "processing/wgpu/WgpuUploadStage.hpp"

namespace livim {

std::vector<std::unique_ptr<IProcessor>> buildProcessors(PipelineMode mode) {
    std::vector<std::unique_ptr<IProcessor>> procs;
    procs.push_back(std::make_unique<PreprocessProcessor>()); // also the "original" tap
    procs.push_back(std::make_unique<GrayscaleProcessor>());
    if (mode == PipelineMode::Gpu) procs.push_back(std::make_unique<WgpuMagnificationProcessor>());
    else procs.push_back(std::make_unique<MagnificationProcessor>());
    return procs;
}

std::vector<std::unique_ptr<IProcessor>> insertSpaceBoundaries(
    std::vector<std::unique_ptr<IProcessor>> procs, MemSpace rendererSpace) {
    std::vector<std::unique_ptr<IProcessor>> built;
    MemSpace cur = MemSpace::Cpu;

    auto insertBoundary = [&](MemSpace want) {
        if (want == cur) return;
        if (want == MemSpace::Gpu) built.push_back(std::make_unique<WgpuUploadStage>());
        else built.push_back(std::make_unique<WgpuDownloadStage>());
        cur = want;
    };

    for (auto& p : procs) {
        insertBoundary(p->inputSpace());
        cur = p->outputSpace();
        built.push_back(std::move(p));
    }
    insertBoundary(rendererSpace);
    return built;
}

FrameRef runChainOnce(const std::vector<std::unique_ptr<IProcessor>>& chain, const FrameRef& in,
                      const ProcessorConfig& cfg, FrameRef& original) {
    FrameRef cur = in;
    original = nullptr;
    for (std::size_t i = 0; i < chain.size(); ++i) {
        cur = chain[i]->process(cur, cfg);
        if (i == 0) original = cur; // pre-magnification tap
    }
    if (!original) original = in;
    return cur;
}

} // namespace livim
