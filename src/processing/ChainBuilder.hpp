#pragma once

#include <memory>
#include <vector>

#include "core/Frame.hpp"
#include "processing/IProcessor.hpp"

namespace livim {

// Shared by the live pipeline and the Exporter, so both give the same result.

// The first processor is always PreprocessProcessor.
std::vector<std::unique_ptr<IProcessor>> buildProcessors(PipelineMode mode);

// Inserts upload and download stages wherever the memory space changes, ending in rendererSpace.
std::vector<std::unique_ptr<IProcessor>> insertSpaceBoundaries(
    std::vector<std::unique_ptr<IProcessor>> procs, MemSpace rendererSpace);

// Sets `original` to the output of the first stage, which is the frame before magnification.
FrameRef runChainOnce(const std::vector<std::unique_ptr<IProcessor>>& chain, const FrameRef& in,
                      const ProcessorConfig& cfg, FrameRef& original);

} // namespace livim
