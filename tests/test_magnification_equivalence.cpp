#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "core/Frame.hpp"
#include "core/GpuSupport.hpp"
#include "processing/ChainBuilder.hpp"
#include "processing/MagnificationProcessor.hpp"
#include "processing/wgpu/WgpuContext.hpp"
#include "processing/wgpu/WgpuDownloadStage.hpp"
#include "processing/wgpu/WgpuMagnificationProcessor.hpp"
#include "processing/wgpu/WgpuOps.hpp"
#include "processing/wgpu/WgpuUploadStage.hpp"

using namespace livim;

namespace {
cv::Mat makeFrame(int idx, cv::Size sz) {
    cv::Mat img(sz, CV_8UC3);
    const double t = static_cast<double>(idx);
    const double shift = 6.0 * std::sin(t * 0.30);
    const double bright = 12.0 * std::sin(t * 0.50);
    for (int y = 0; y < sz.height; ++y) {
        auto* row = img.ptr<cv::Vec3b>(y);
        for (int x = 0; x < sz.width; ++x) {
            const double v =
                128.0 + 80.0 * std::sin((x + shift) * 0.10) * std::cos(y * 0.08) + bright;
            row[x] = cv::Vec3b(cv::saturate_cast<uchar>(v), cv::saturate_cast<uchar>(v * 0.7 + 30.0),
                               cv::saturate_cast<uchar>(v * 0.5 + 60.0));
        }
    }
    return img;
}

FrameRef makeFrameRef(const cv::Mat& bgr, std::uint64_t seq) {
    auto f = std::make_shared<Frame>();
    f->seq = seq;
    f->width = bgr.cols;
    f->height = bgr.rows;
    f->format = PixelFormat::BGR8;
    f->space = MemSpace::Cpu;
    bgr.copyTo(f->cpu);
    return f;
}

cv::Mat toCpu(const FrameRef& f) {
    if (f->space == MemSpace::Cpu) return f->cpu;
    cv::Mat m;
    wgpuDownload(*WgpuContext::instance(), *f->wgpu, m);
    return m;
}

void configureFor(MagnificationMode mode, ProcessorConfig& cfg) {
    cfg.grayscale = false;
    auto& p = cfg.magnification;
    p.mode = mode;
    p.framerate = 30.0;
    if (mode == MagnificationMode::Laplace) {
        p.amplification = 20.0; p.coWavelength = 500.0; p.coLow = 0.20; p.coHigh = 0.40;
        p.chromAttenuation = 0.0; p.levels = 4;
    } else if (mode == MagnificationMode::Color) {
        p.amplification = 100.0; p.coWavelength = 0.0; p.coLow = 0.84; p.coHigh = 1.43;
        p.chromAttenuation = 0.0; p.levels = 3;
    } else {
        p.amplification = 50.0; p.coWavelength = 50.0; p.coLow = 1.0; p.coHigh = 5.0;
        p.chromAttenuation = 0.0; p.levels = 4;
    }
}

const char* modeName(MagnificationMode m) {
    switch (m) {
    case MagnificationMode::Laplace: return "laplace";
    case MagnificationMode::Color: return "color";
    case MagnificationMode::Phase: return "phase";
    case MagnificationMode::None: return "none";
    }
    return "?";
}

double minPsnrWebGpu(MagnificationMode mode, bool gray, cv::Size sz, int nframes) {
    ProcessorConfig cfg;
    configureFor(mode, cfg);
    if (!gray && mode == MagnificationMode::Laplace) cfg.magnification.chromAttenuation = 0.3;
    const char* label = gray ? "gray webgpu" : "color webgpu";

    MagnificationProcessor cpu;
    WgpuUploadStage up;
    WgpuMagnificationProcessor wgpu;
    WgpuDownloadStage down;

    double worst = 1e9;
    for (int i = 0; i < nframes; ++i) {
        cv::Mat img = makeFrame(i, sz);
        if (gray) cv::cvtColor(img, img, cv::COLOR_BGR2GRAY);

        auto mkRef = [&] {
            auto f = std::make_shared<Frame>();
            f->seq = static_cast<std::uint64_t>(i);
            f->width = img.cols;
            f->height = img.rows;
            f->format = gray ? PixelFormat::Gray8 : PixelFormat::BGR8;
            f->space = MemSpace::Cpu;
            img.copyTo(f->cpu);
            return FrameRef(f);
        };

        const FrameRef oc = cpu.process(mkRef(), cfg);
        const FrameRef og = down.process(wgpu.process(up.process(mkRef(), cfg), cfg), cfg);
        if (og->space != MemSpace::Cpu) {
            std::printf("  [%s] FAIL: chain did not land on the CPU at frame %d\n", label, i);
            return -1.0;
        }
        const cv::Mat mc = toCpu(oc);
        const cv::Mat& mg = og->cpu;
        if (mc.size() != mg.size() || mc.type() != mg.type()) {
            std::printf("  [%s] FAIL: output size/type mismatch at frame %d\n", label, i);
            return -1.0;
        }
        const double psnr = cv::PSNR(mc, mg);
        if (psnr < worst) worst = psnr;
    }
    return worst;
}

bool testLivePathNoDownload(cv::Size sz, int nframes) {
    ProcessorConfig cfg;
    configureFor(MagnificationMode::Laplace, cfg);

    auto gpuChain = insertSpaceBoundaries(buildProcessors(PipelineMode::Gpu), MemSpace::Gpu);
    auto cpuChain = insertSpaceBoundaries(buildProcessors(PipelineMode::Cpu), MemSpace::Cpu);

    double worst = 1e9;
    for (int i = 0; i < nframes; ++i) {
        const cv::Mat bgr = makeFrame(i, sz);
        FrameRef origC, origG;
        const FrameRef oc =
            runChainOnce(cpuChain, makeFrameRef(bgr, static_cast<std::uint64_t>(i)), cfg, origC);
        const FrameRef og =
            runChainOnce(gpuChain, makeFrameRef(bgr, static_cast<std::uint64_t>(i)), cfg, origG);
        if (og->space != MemSpace::Gpu || !og->wgpu || og->wgpu->empty()) {
            std::printf("  [live-path] FAIL: frame %d did not arrive as a WebGPU device frame\n", i);
            return false;
        }
        cv::Mat mg;
        if (!wgpuDownload(*WgpuContext::instance(), *og->wgpu, mg)) {
            std::printf("  [live-path] FAIL: present-time readback failed at frame %d\n", i);
            return false;
        }
        const cv::Mat mc = toCpu(oc);
        if (mc.size() != mg.size() || mc.type() != mg.type()) {
            std::printf("  [live-path] FAIL: output size/type mismatch at frame %d\n", i);
            return false;
        }
        worst = std::min(worst, cv::PSNR(mc, mg));
    }
    const bool pass = worst >= 45.0;
    std::printf("  live-path (no Download stage) %dx%d: min PSNR = %8.2f dB (floor 45) -> %s\n",
                sz.width, sz.height, worst, pass ? "ok" : "FAIL");
    return pass;
}

} // namespace

int main() {
    if (!hasUsableWebGpu() || !WgpuContext::instance()) {
        std::printf("*** SKIP: no usable WebGPU (Dawn) device -- CPU/GPU equivalence not run. ***\n");
        return 0;
    }

    const std::vector<cv::Size> sizes = {{192, 144}, {161, 121}};
    // Longer than the 64-frame colour window, so the GPU's full-window path runs too.
    const int nframes = 80;

    bool ok = true;
    for (const auto mode :
         {MagnificationMode::Laplace, MagnificationMode::Phase, MagnificationMode::Color}) {
        const double floor = mode == MagnificationMode::Laplace  ? 45.0
                             : mode == MagnificationMode::Phase ? 35.0
                                                                : 40.0;
        for (const bool gray : {true, false}) {
            for (const cv::Size sz : sizes) {
                const double psnr = minPsnrWebGpu(mode, gray, sz, nframes);
                const bool pass = psnr >= floor;
                std::printf("  %-6s %s %dx%d: min PSNR = %8.2f dB (floor %.0f) -> %s\n",
                            modeName(mode), gray ? "gray " : "color", sz.width, sz.height, psnr,
                            floor, pass ? "ok" : "FAIL");
                ok = ok && pass;
            }
        }
    }
    ok = testLivePathNoDownload({192, 144}, 40) && ok;

    std::printf("%s\n", ok ? "CPU/GPU magnification equivalence: all cases passed."
                           : "CPU/GPU magnification equivalence: FAILURES.");
    return ok ? 0 : 1;
}
