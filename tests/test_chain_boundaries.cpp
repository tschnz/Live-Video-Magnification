#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "core/Frame.hpp"
#include "core/GpuSupport.hpp"
#include "processing/ChainBuilder.hpp"
#include "processing/IProcessor.hpp"
#include "processing/MagnificationParamsUi.hpp"
#include "processing/magnification/MagnifyCore.hpp"

using namespace livim;

namespace {
int g_checks = 0;
int g_failures = 0;

void check(bool condition, const std::string& what) {
    ++g_checks;
    if (condition) {
        std::printf("  %s -> ok\n", what.c_str());
    } else {
        std::printf("  %s -> FAIL\n", what.c_str());
        ++g_failures;
    }
}

class CpuStage : public IProcessor {
public:
    MemSpace inputSpace() const override { return MemSpace::Cpu; }
    MemSpace outputSpace() const override { return MemSpace::Cpu; }
    FrameRef process(const FrameRef& in, const ProcessorConfig&) override { return in; }
};

class GpuStage : public IProcessor {
public:
    MemSpace inputSpace() const override { return MemSpace::Gpu; }
    MemSpace outputSpace() const override { return MemSpace::Gpu; }
    FrameRef process(const FrameRef& in, const ProcessorConfig&) override { return in; }
};

class CpuToGpuStage : public IProcessor {
public:
    MemSpace inputSpace() const override { return MemSpace::Cpu; }
    MemSpace outputSpace() const override { return MemSpace::Gpu; }
    FrameRef process(const FrameRef& in, const ProcessorConfig&) override {
        if (in->space == MemSpace::Cpu) {
            auto out = std::make_shared<Frame>();
            out->seq = in->seq;
            out->ptsUs = in->ptsUs;
            out->captureTs = in->captureTs;
            out->width = in->width;
            out->height = in->height;
            out->format = in->format;
            out->space = MemSpace::Gpu;
            in->cpu.copyTo(out->cpu);
            return out;
        }
        return in;
    }
};

class GpuToCpuStage : public IProcessor {
public:
    MemSpace inputSpace() const override { return MemSpace::Gpu; }
    MemSpace outputSpace() const override { return MemSpace::Cpu; }
    FrameRef process(const FrameRef& in, const ProcessorConfig&) override {
        if (in->space == MemSpace::Gpu) {
            auto out = std::make_shared<Frame>();
            out->seq = in->seq;
            out->ptsUs = in->ptsUs;
            out->captureTs = in->captureTs;
            out->width = in->width;
            out->height = in->height;
            out->format = in->format;
            out->space = MemSpace::Cpu;
            in->cpu.copyTo(out->cpu);
            return out;
        }
        return in;
    }
};

void testCpuOnlyChain() {
    std::vector<std::unique_ptr<IProcessor>> procs;
    procs.push_back(std::make_unique<CpuStage>());
    procs.push_back(std::make_unique<CpuStage>());
    procs.push_back(std::make_unique<CpuStage>());

    auto result = insertSpaceBoundaries(std::move(procs), MemSpace::Cpu);

    check(result.size() == 3, "CPU-only chain: 3 processors, no boundaries");
    if (result.size() == 3) {
        check(result[0]->inputSpace() == MemSpace::Cpu && result[0]->outputSpace() == MemSpace::Cpu,
              "CPU-only chain: stage 0 is Cpu->Cpu");
        check(result[1]->inputSpace() == MemSpace::Cpu && result[1]->outputSpace() == MemSpace::Cpu,
              "CPU-only chain: stage 1 is Cpu->Cpu");
        check(result[2]->inputSpace() == MemSpace::Cpu && result[2]->outputSpace() == MemSpace::Cpu,
              "CPU-only chain: stage 2 is Cpu->Cpu");
    }
}

void testGpuChainToCpuRenderer() {
    std::vector<std::unique_ptr<IProcessor>> procs;
    procs.push_back(std::make_unique<CpuStage>());
    procs.push_back(std::make_unique<GpuStage>());
    procs.push_back(std::make_unique<GpuStage>());

    auto result = insertSpaceBoundaries(std::move(procs), MemSpace::Cpu);

    check(result.size() == 5, "GPU chain to Cpu renderer: 5 processors (3 + 2 boundaries)");
    if (result.size() == 5) {
        check(result[0]->inputSpace() == MemSpace::Cpu && result[0]->outputSpace() == MemSpace::Cpu,
              "GPU chain to Cpu renderer: stage 0 is Cpu->Cpu");
        check(result[1]->inputSpace() == MemSpace::Cpu && result[1]->outputSpace() == MemSpace::Gpu,
              "GPU chain to Cpu renderer: stage 1 is Upload (Cpu->Gpu)");
        check(result[2]->inputSpace() == MemSpace::Gpu && result[2]->outputSpace() == MemSpace::Gpu,
              "GPU chain to Cpu renderer: stage 2 is Gpu->Gpu");
        check(result[3]->inputSpace() == MemSpace::Gpu && result[3]->outputSpace() == MemSpace::Gpu,
              "GPU chain to Cpu renderer: stage 3 is Gpu->Gpu");
        check(result[4]->inputSpace() == MemSpace::Gpu && result[4]->outputSpace() == MemSpace::Cpu,
              "GPU chain to Cpu renderer: stage 4 is Download (Gpu->Cpu)");
    }
}

void testGpuChainToGpuRenderer() {
    std::vector<std::unique_ptr<IProcessor>> procs;
    procs.push_back(std::make_unique<CpuStage>());
    procs.push_back(std::make_unique<GpuStage>());
    procs.push_back(std::make_unique<GpuStage>());

    auto result = insertSpaceBoundaries(std::move(procs), MemSpace::Gpu);

    check(result.size() == 4, "GPU chain to Gpu renderer: 4 processors (3 + 1 Upload, no Download)");
    if (result.size() == 4) {
        check(result[0]->inputSpace() == MemSpace::Cpu && result[0]->outputSpace() == MemSpace::Cpu,
              "GPU chain to Gpu renderer: stage 0 is Cpu->Cpu");
        check(result[1]->inputSpace() == MemSpace::Cpu && result[1]->outputSpace() == MemSpace::Gpu,
              "GPU chain to Gpu renderer: stage 1 is Upload (Cpu->Gpu)");
        check(result[2]->inputSpace() == MemSpace::Gpu && result[2]->outputSpace() == MemSpace::Gpu,
              "GPU chain to Gpu renderer: stage 2 is Gpu->Gpu");
        check(result[3]->inputSpace() == MemSpace::Gpu && result[3]->outputSpace() == MemSpace::Gpu,
              "GPU chain to Gpu renderer: stage 3 is Gpu->Gpu (no Download)");
    }
}

void testAlternatingSpaces() {
    std::vector<std::unique_ptr<IProcessor>> procs;
    procs.push_back(std::make_unique<CpuToGpuStage>());
    procs.push_back(std::make_unique<GpuToCpuStage>());
    procs.push_back(std::make_unique<CpuStage>());

    auto result = insertSpaceBoundaries(std::move(procs), MemSpace::Cpu);

    check(result.size() == 3, "Alternating spaces: 3 processors, no redundant boundaries");
    if (result.size() == 3) {
        check(result[0]->inputSpace() == MemSpace::Cpu && result[0]->outputSpace() == MemSpace::Gpu,
              "Alternating: stage 0 is Cpu->Gpu");
        check(result[1]->inputSpace() == MemSpace::Gpu && result[1]->outputSpace() == MemSpace::Cpu,
              "Alternating: stage 1 is Gpu->Cpu");
        check(result[2]->inputSpace() == MemSpace::Cpu && result[2]->outputSpace() == MemSpace::Cpu,
              "Alternating: stage 2 is Cpu->Cpu");
    }
}

void testEmptyChain() {
    std::vector<std::unique_ptr<IProcessor>> procs;
    auto result = insertSpaceBoundaries(std::move(procs), MemSpace::Cpu);
    check(result.size() == 0, "Empty chain: no processors added");
}

void testEmptyChainToGpuRenderer() {
    std::vector<std::unique_ptr<IProcessor>> procs;
    auto result = insertSpaceBoundaries(std::move(procs), MemSpace::Gpu);
    check(result.size() == 1, "Empty chain to Gpu renderer: 1 Upload boundary");
    if (result.size() == 1) {
        check(result[0]->inputSpace() == MemSpace::Cpu && result[0]->outputSpace() == MemSpace::Gpu,
              "Empty chain to Gpu renderer: stage 0 is Upload (Cpu->Gpu)");
    }
}

void testTrackerModeChange() {
    magcore::StructuralTracker tracker;
    ProcessorConfig cfg;
    cfg.magnification.mode = MagnificationMode::Laplace;
    cfg.magnification.levels = 4;

    bool changed = tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);
    check(changed, "StructuralTracker: mode Laplace initial -> true");
    check(tracker.mode == MagnificationMode::Laplace, "StructuralTracker: mode = Laplace");

    cfg.magnification.mode = MagnificationMode::Color;
    changed = tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);
    check(changed, "StructuralTracker: mode Laplace -> Color -> true");
    check(tracker.mode == MagnificationMode::Color, "StructuralTracker: mode = Color after change");
}

void testTrackerLevelsChange() {
    magcore::StructuralTracker tracker;
    ProcessorConfig cfg;
    cfg.magnification.mode = MagnificationMode::Laplace;
    cfg.magnification.levels = 4;

    tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);
    check(tracker.levels == 4, "StructuralTracker: levels = 4");

    bool changed = tracker.update(cfg, 5, 1, cv::Size(320, 240), 0);
    check(changed, "StructuralTracker: levels 4 -> 5 -> true");
    check(tracker.levels == 5, "StructuralTracker: levels = 5 after change");
}

void testTrackerSizeChange() {
    magcore::StructuralTracker tracker;
    ProcessorConfig cfg;
    cfg.magnification.mode = MagnificationMode::Laplace;
    cfg.magnification.levels = 4;

    tracker.update(cfg, 4, 1, cv::Size(640, 480), 0);
    check(tracker.size == cv::Size(640, 480), "StructuralTracker: size = (640, 480)");

    bool changed = tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);
    check(changed, "StructuralTracker: size (640,480) -> (320,240) -> true");
    check(tracker.size == cv::Size(320, 240), "StructuralTracker: size = (320, 240) after change");
}

void testTrackerChannelsChange() {
    magcore::StructuralTracker tracker;
    ProcessorConfig cfg;
    cfg.magnification.mode = MagnificationMode::Laplace;
    cfg.magnification.levels = 4;

    tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);
    check(tracker.channels == 1, "StructuralTracker: channels = 1");

    bool changed = tracker.update(cfg, 4, 3, cv::Size(320, 240), 0);
    check(changed, "StructuralTracker: channels 1 -> 3 -> true");
    check(tracker.channels == 3, "StructuralTracker: channels = 3 after change");
}

void testTrackerPreprocessDownscaleChange() {
    magcore::StructuralTracker tracker;
    ProcessorConfig cfg;
    cfg.magnification.mode = MagnificationMode::Laplace;
    cfg.magnification.levels = 4;
    cfg.preprocess.downscale = 1;

    tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);
    check(tracker.preprocess.downscale == 1, "StructuralTracker: preprocess.downscale = 1");

    cfg.preprocess.downscale = 2;
    bool changed = tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);
    check(changed, "StructuralTracker: preprocess.downscale 1 -> 2 -> true");
    check(tracker.preprocess.downscale == 2, "StructuralTracker: preprocess.downscale = 2 after change");
}

void testTrackerPreprocessRoiChange() {
    magcore::StructuralTracker tracker;
    ProcessorConfig cfg;
    cfg.magnification.mode = MagnificationMode::Laplace;
    cfg.magnification.levels = 4;
    cfg.preprocess.roiMode = RoiMode::None;

    tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);
    check(tracker.preprocess.roiMode == RoiMode::None, "StructuralTracker: ROI initially disabled");

    cfg.preprocess.roiMode = RoiMode::Crop;
    cfg.preprocess.roiX = 0.1f;
    cfg.preprocess.roiY = 0.1f;
    cfg.preprocess.roiW = 0.8f;
    cfg.preprocess.roiH = 0.8f;
    bool changed = tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);
    check(changed, "StructuralTracker: ROI disable -> enable -> true");
    check(tracker.preprocess.roiMode == RoiMode::Crop, "StructuralTracker: ROI enabled after change");
}

void testTrackerColorFramerateChange() {
    magcore::StructuralTracker tracker;
    ProcessorConfig cfg;
    cfg.magnification.mode = MagnificationMode::Color;
    cfg.magnification.framerate = 30.0;
    cfg.magnification.levels = 3;

    tracker.update(cfg, 3, 1, cv::Size(320, 240), 0);
    check(tracker.framerate == 30.0, "StructuralTracker: Color framerate = 30.0");

    cfg.magnification.framerate = 60.0;
    bool changed = tracker.update(cfg, 3, 1, cv::Size(320, 240), 0);
    check(changed, "StructuralTracker: Color framerate 30.0 -> 60.0 -> true");
    check(tracker.framerate == 60.0, "StructuralTracker: Color framerate = 60.0 after change");
}

void testTrackerMotionFramerateNoChange() {
    magcore::StructuralTracker tracker;
    ProcessorConfig cfg;
    cfg.magnification.mode = MagnificationMode::Laplace;
    cfg.magnification.framerate = 30.0;
    cfg.magnification.levels = 4;

    tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);

    cfg.magnification.framerate = 60.0;
    bool changed = tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);
    check(!changed, "StructuralTracker: Laplace framerate 30.0 -> 60.0 -> false (ignored)");
}

void testTrackerIdenticalConfigNoChange() {
    magcore::StructuralTracker tracker;
    ProcessorConfig cfg;
    cfg.magnification.mode = MagnificationMode::Laplace;
    cfg.magnification.levels = 4;
    cfg.preprocess.downscale = 1;

    tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);

    bool changed = tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);
    check(!changed, "StructuralTracker: identical config -> false");
}

void testTrackerDisable() {
    magcore::StructuralTracker tracker;
    ProcessorConfig cfg;
    cfg.magnification.mode = MagnificationMode::Laplace;
    cfg.magnification.levels = 4;
    cfg.preprocess.downscale = 2;

    tracker.update(cfg, 4, 3, cv::Size(640, 480), 0);

    check(tracker.mode == MagnificationMode::Laplace, "StructuralTracker.disable: mode is Laplace before disable");
    check(tracker.levels == 4, "StructuralTracker.disable: levels = 4 before disable");
    check(tracker.channels == 3, "StructuralTracker.disable: channels = 3 before disable");
    check(tracker.size == cv::Size(640, 480), "StructuralTracker.disable: size = (640, 480) before disable");

    tracker.disable();

    check(tracker.mode == MagnificationMode::None, "StructuralTracker.disable: mode -> None");
    check(tracker.levels == -1, "StructuralTracker.disable: levels -> -1");
    check(tracker.channels == -1, "StructuralTracker.disable: channels -> -1");
    check(tracker.size == cv::Size(0, 0), "StructuralTracker.disable: size -> (0, 0)");
    check(tracker.preprocess.downscale == 2, "StructuralTracker.disable: preprocess.downscale preserved");
}

void testTrackerReset() {
    magcore::StructuralTracker tracker;
    ProcessorConfig cfg;
    cfg.magnification.mode = MagnificationMode::Color;
    cfg.magnification.framerate = 30.0;
    cfg.magnification.levels = 3;
    cfg.preprocess.downscale = 2;

    tracker.update(cfg, 3, 1, cv::Size(640, 480), 0);

    check(tracker.mode == MagnificationMode::Color, "StructuralTracker.reset: mode is Color before reset");
    check(tracker.framerate == 30.0, "StructuralTracker.reset: framerate = 30.0 before reset");
    check(tracker.preprocess.downscale == 2, "StructuralTracker.reset: preprocess.downscale = 2 before reset");

    tracker.reset();

    check(tracker.mode == MagnificationMode::None, "StructuralTracker.reset: mode -> None");
    check(tracker.levels == -1, "StructuralTracker.reset: levels -> -1");
    check(tracker.channels == -1, "StructuralTracker.reset: channels -> -1");
    check(tracker.size == cv::Size(0, 0), "StructuralTracker.reset: size -> (0, 0)");
    check(tracker.preprocess.downscale == 1, "StructuralTracker.reset: preprocess reset to default");
    check(tracker.framerate == -1.0, "StructuralTracker.reset: framerate -> -1.0");
}

void testTrackerUpdateAfterReset() {
    magcore::StructuralTracker tracker;
    ProcessorConfig cfg;
    cfg.magnification.mode = MagnificationMode::Laplace;
    cfg.magnification.levels = 4;

    tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);
    tracker.reset();

    bool changed = tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);
    check(changed, "StructuralTracker.update after reset: returns true (all fields changed)");
    check(tracker.mode == MagnificationMode::Laplace, "StructuralTracker.update after reset: mode = Laplace");
}

void testTrackerUpdateAfterDisableToColor() {
    magcore::StructuralTracker tracker;
    ProcessorConfig cfg;
    cfg.magnification.mode = MagnificationMode::Laplace;
    cfg.magnification.levels = 4;

    tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);
    tracker.disable();

    check(tracker.mode == MagnificationMode::None, "StructuralTracker: mode is None after disable");

    cfg.magnification.mode = MagnificationMode::Color;
    cfg.magnification.levels = 3;
    cfg.magnification.framerate = 30.0;
    bool changed = tracker.update(cfg, 3, 1, cv::Size(320, 240), 0);
    check(changed, "StructuralTracker.update after disable: mode None -> Color -> true");
    check(tracker.mode == MagnificationMode::Color, "StructuralTracker.update after disable: mode = Color");
}

FrameRef movingFrame(int index) {
    auto f = std::make_shared<Frame>();
    f->seq = static_cast<std::uint64_t>(index);
    f->width = 320;
    f->height = 240;
    f->cpu.create(240, 320, CV_8UC3);
    const double shift = 2.0 * std::sin(index * 0.6);
    for (int y = 0; y < 240; ++y)
        for (int x = 0; x < 320; ++x) {
            const double v = 128.0 + 60.0 * std::sin((x + shift) * 0.1) * std::cos(y * 0.08);
            f->cpu.at<cv::Vec3b>(y, x) = {cv::saturate_cast<uchar>(v), cv::saturate_cast<uchar>(v * 0.7),
                                          cv::saturate_cast<uchar>(v * 0.5 + 60.0)};
        }
    return f;
}

void testProcessRoi(PipelineMode engine, bool grayscale, int downscale) {
    const std::string label = std::string(engine == PipelineMode::Gpu ? "GPU" : "CPU") +
                              (grayscale ? ", gray" : ", color") + ", 1/" + std::to_string(downscale) + ": ";
    ProcessorConfig process;
    process.grayscale = grayscale;
    process.magnification = toParams(defaultsFor(MagnificationMode::Phase));
    process.preprocess = {downscale, RoiMode::Process, 0.25f, 0.25f, 0.5f, 0.5f};
    ProcessorConfig crop = process;
    crop.preprocess.roiMode = RoiMode::Crop;

    // As in the live view, which takes Gpu frames from the GPU engine.
    const MemSpace space = engine == PipelineMode::Gpu ? MemSpace::Gpu : MemSpace::Cpu;
    const auto processChain = insertSpaceBoundaries(buildProcessors(engine), space);
    const auto cropChain = insertSpaceBoundaries(buildProcessors(engine), MemSpace::Cpu);

    FrameRef out, original, cropped, unused;
    for (int i = 0; i < 20; ++i) {
        const FrameRef in = movingFrame(i);
        out = runChainOnce(processChain, in, process, original);
        cropped = runChainOnce(cropChain, in, crop, unused);
    }

    const cv::Size full(320 / downscale, 240 / downscale);
    const cv::Rect roi(full.width / 4, full.height / 4, full.width / 2, full.height / 2);
    check(out->space == MemSpace::Cpu && out->cpu.size() == full && original->cpu.size() == full &&
              out->width == full.width && out->height == full.height,
          label + "the full picture stays");

    check(processRoi(process, original) == roi, label + "the outline is on the ROI");
    check(processRoi(crop, unused).empty(), label + "a crop has no outline");

    cv::Mat expected = cropped->cpu;
    if (expected.channels() == 1) cv::cvtColor(expected, expected, cv::COLOR_GRAY2BGR);
    check(cv::norm(out->cpu(roi), expected, cv::NORM_INF) == 0.0, label + "the ROI matches the crop");
    check(cv::norm(out->cpu(roi), original->cpu(roi), cv::NORM_INF) > 5.0, label + "the ROI is magnified");

    cv::Mat outside = out->cpu.clone();
    original->cpu(roi).copyTo(outside(roi));
    check(cv::norm(outside, original->cpu, cv::NORM_INF) == 0.0, label + "the rest is untouched");
}

void testProcessRoiWithoutMagnification() {
    ProcessorConfig cfg;
    cfg.magnification.mode = MagnificationMode::None;
    cfg.preprocess = {1, RoiMode::Process, 0.25f, 0.25f, 0.5f, 0.5f};
    const auto chain = insertSpaceBoundaries(buildProcessors(PipelineMode::Cpu), MemSpace::Cpu);
    FrameRef original;
    const FrameRef in = movingFrame(0);
    check(runChainOnce(chain, in, cfg, original) == in, "nothing to process passes the frame through");
}

} // namespace

int main() {
    std::printf("=== insertSpaceBoundaries tests ===\n");
    testCpuOnlyChain();
    testGpuChainToCpuRenderer();
    testGpuChainToGpuRenderer();
    testAlternatingSpaces();
    testEmptyChain();
    testEmptyChainToGpuRenderer();

    std::printf("\n=== Process ROI tests ===\n");
    for (const PipelineMode engine : {PipelineMode::Cpu, PipelineMode::Gpu}) {
        if (engine == PipelineMode::Gpu && gpuUnavailableReason()) {
            std::printf("  GPU skipped\n");
            continue;
        }
        testProcessRoi(engine, false, 1);
        testProcessRoi(engine, true, 1);
        testProcessRoi(engine, false, 2);
    }
    testProcessRoiWithoutMagnification();

    std::printf("\n=== StructuralTracker tests ===\n");
    testTrackerModeChange();
    testTrackerLevelsChange();
    testTrackerSizeChange();
    testTrackerChannelsChange();
    testTrackerPreprocessDownscaleChange();
    testTrackerPreprocessRoiChange();
    testTrackerColorFramerateChange();
    testTrackerMotionFramerateNoChange();
    testTrackerIdenticalConfigNoChange();
    testTrackerDisable();
    testTrackerReset();
    testTrackerUpdateAfterReset();
    testTrackerUpdateAfterDisableToColor();

    std::printf("\n");
    if (g_failures == 0) {
        std::printf("Chain boundaries and structural tracking: all %d checks passed.\n", g_checks);
        return 0;
    }
    std::fprintf(stderr, "Chain boundaries and structural tracking: %d check(s) failed out of %d.\n",
                 g_failures, g_checks);
    return 1;
}
