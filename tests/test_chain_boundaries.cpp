#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "core/Frame.hpp"
#include "processing/ChainBuilder.hpp"
#include "processing/IProcessor.hpp"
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
    cfg.preprocess.roiEnabled = false;

    tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);
    check(!tracker.preprocess.roiEnabled, "StructuralTracker: ROI initially disabled");

    cfg.preprocess.roiEnabled = true;
    cfg.preprocess.roiX = 0.1f;
    cfg.preprocess.roiY = 0.1f;
    cfg.preprocess.roiW = 0.8f;
    cfg.preprocess.roiH = 0.8f;
    bool changed = tracker.update(cfg, 4, 1, cv::Size(320, 240), 0);
    check(changed, "StructuralTracker: ROI disable -> enable -> true");
    check(tracker.preprocess.roiEnabled, "StructuralTracker: ROI enabled after change");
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

} // namespace

int main() {
    std::printf("=== insertSpaceBoundaries tests ===\n");
    testCpuOnlyChain();
    testGpuChainToCpuRenderer();
    testGpuChainToGpuRenderer();
    testAlternatingSpaces();
    testEmptyChain();
    testEmptyChainToGpuRenderer();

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
