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

// The processed region in RoiMode::Process, otherwise empty.
cv::Rect processRoi(const ProcessorConfig& cfg, const FrameRef& original);

// Sets `original` to the output of the first stage, which is the frame before magnification.
// In RoiMode::Process the other stages only see the ROI, and the result is a Cpu frame.
FrameRef runChainOnce(const std::vector<std::unique_ptr<IProcessor>>& chain, const FrameRef& in,
                      const ProcessorConfig& cfg, FrameRef& original);

} // namespace livim
