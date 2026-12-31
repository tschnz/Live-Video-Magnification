#include "processing/ChainBuilder.hpp"

#include <cstddef>
#include <utility>

#include <opencv2/imgproc.hpp>

#include "processing/GrayscaleProcessor.hpp"
#include "processing/MagnificationProcessor.hpp"
#include "processing/PreprocessProcessor.hpp"
#include "processing/wgpu/WgpuDownloadStage.hpp"
#include "processing/wgpu/WgpuMagnificationProcessor.hpp"
#include "processing/wgpu/WgpuUploadStage.hpp"

namespace livim {
namespace {

FrameRef cutOut(const FrameRef& full, const cv::Rect& roi) {
    auto out = std::make_shared<Frame>(*full);
    // A view would let the filters read across the ROI border.
    out->cpu = full->cpu(roi).clone();
    out->width = roi.width;
    out->height = roi.height;
    return out;
}

FrameRef pasteInto(const FrameRef& full, const FrameRef& patch, const cv::Rect& roi) {
    auto out = std::make_shared<Frame>(*full);
    out->cpu = full->cpu.clone();
    cv::Mat target = out->cpu(roi);
    if (patch->cpu.channels() == 1 && target.channels() == 3)
        cv::cvtColor(patch->cpu, target, cv::COLOR_GRAY2BGR);
    else
        patch->cpu.copyTo(target);
    return out;
}

} // namespace

std::vector<std::unique_ptr<IProcessor>> buildProcessors(PipelineMode mode) {
    std::vector<std::unique_ptr<IProcessor>> procs;
    procs.push_back(std::make_unique<PreprocessProcessor>());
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

cv::Rect processRoi(const ProcessorConfig& cfg, const FrameRef& original) {
    if (cfg.preprocess.roiMode != RoiMode::Process || original->space != MemSpace::Cpu ||
        original->cpu.empty())
        return {};
    return roiRect(cfg.preprocess, original->cpu.size());
}

FrameRef runChainOnce(const std::vector<std::unique_ptr<IProcessor>>& chain, const FrameRef& in,
                      const ProcessorConfig& cfg, FrameRef& original) {
    original = chain.empty() ? in : chain.front()->process(in, cfg);

    const cv::Rect roi = processRoi(cfg, original);
    const FrameRef source = roi.empty() ? original : cutOut(original, roi);

    FrameRef cur = source;
    for (std::size_t i = 1; i < chain.size(); ++i) cur = chain[i]->process(cur, cfg);

    if (roi.empty()) return cur;
    if (cur == source) return original;
    if (cur->space == MemSpace::Gpu) cur = WgpuDownloadStage().process(cur, cfg);
    return pasteInto(original, cur, roi);
}

} // namespace livim
