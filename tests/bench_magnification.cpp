#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iomanip>
#include <memory>
#include <string>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "core/Frame.hpp"
#include "core/GpuSupport.hpp"
#include "core/Log.hpp"
#include "processing/MagnificationProcessor.hpp"
#include "processing/wgpu/WgpuContext.hpp"
#include "processing/wgpu/WgpuMagnificationProcessor.hpp"
#include "processing/wgpu/WgpuOps.hpp"

using namespace livim;

namespace {
enum class Backend { Cpu, WebGpu };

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

FrameRef makeFrameRef(const cv::Mat& bgr, std::uint64_t seq, Backend backend) {
    auto f = std::make_shared<Frame>();
    f->seq = seq;
    f->width = bgr.cols;
    f->height = bgr.rows;
    f->format = PixelFormat::BGR8;
    if (backend == Backend::Cpu) {
        f->space = MemSpace::Cpu;
        bgr.copyTo(f->cpu);
    } else {
        f->space = MemSpace::Gpu;
        f->wgpu = std::make_shared<WgpuMat>();
        wgpuUpload(*WgpuContext::instance(), bgr, *f->wgpu);
    }
    return f;
}

cv::Mat toCpu(const FrameRef& f) {
    if (f->space == MemSpace::Cpu) return f->cpu;
    cv::Mat m;
    wgpuDownload(*WgpuContext::instance(), *f->wgpu, m);
    return m;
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

void configureFor(MagnificationMode mode, ProcessorConfig& cfg) {
    cfg.grayscale = false;
    auto& p = cfg.magnification;
    p.mode = mode;
    p.framerate = 30.0;
    if (mode == MagnificationMode::Laplace) {
        p.amplification = 20.0;
        p.coWavelength = 500.0;
        p.coLow = 0.20;
        p.coHigh = 0.40;
        p.chromAttenuation = 0.0;
        p.levels = 4;
    } else if (mode == MagnificationMode::Color) {
        p.amplification = 100.0;
        p.coWavelength = 0.0;
        p.coLow = 0.84;
        p.coHigh = 1.43;
        p.chromAttenuation = 0.0;
        p.levels = 3;
    } else {
        p.amplification = 50.0;
        p.coWavelength = 50.0;
        p.coLow = 1.0;
        p.coHigh = 5.0;
        p.chromAttenuation = 0.0;
        p.levels = 4;
    }
}

double benchmarkProcessor(IProcessor* proc, Backend backend, MagnificationMode mode, cv::Size sz,
                          int nframes) {
    ProcessorConfig cfg;
    configureFor(mode, cfg);

    auto drain = [backend] {
        if (backend == Backend::WebGpu) WgpuContext::instance()->drain();
    };

    // Color mode is only representative once its window is full.
    const int warm =
        (mode == MagnificationMode::Color ? optimalColorBufferSize(cfg.magnification.framerate) : 0) + 4;
    for (int i = 0; i < warm; ++i)
        proc->process(makeFrameRef(makeFrame(i, sz), static_cast<std::uint64_t>(i), backend), cfg);
    drain();

    // Before the timer starts.
    std::vector<FrameRef> inputs;
    inputs.reserve(static_cast<std::size_t>(nframes));
    for (int i = 0; i < nframes; ++i)
        inputs.push_back(
            makeFrameRef(makeFrame(warm + i, sz), static_cast<std::uint64_t>(warm + i), backend));

    using Clock = std::chrono::steady_clock;
    FrameRef last;
    const auto t0 = Clock::now();
    for (const FrameRef& frame : inputs) last = proc->process(frame, cfg);
    drain();
    const auto t1 = Clock::now();

    const cv::Mat outMat = toCpu(last);
    if (outMat.empty()) {
        std::fprintf(stderr, "ERROR: empty output\n");
        return -1.0;
    }
    double minv, maxv;
    cv::minMaxLoc(outMat, &minv, &maxv);
    if (std::isnan(minv) || std::isnan(maxv) || std::isinf(minv) || std::isinf(maxv)) {
        std::fprintf(stderr, "ERROR: non-finite output (min=%.2f, max=%.2f)\n", minv, maxv);
        return -1.0;
    }
    const double elapsed_sec = std::chrono::duration<double>(t1 - t0).count();
    if (elapsed_sec <= 0.0) return 0.0;
    return static_cast<double>(nframes) / elapsed_sec;
}

} // namespace

int main() {
    logTag.level = cv::utils::logging::LOG_LEVEL_INFO; // names the GPU
    const bool hasWgpu = hasUsableWebGpu() && WgpuContext::instance();
    std::printf("WebGPU available: %s\n\n", hasWgpu ? "yes" : "no (WebGPU column skipped)");

    const std::vector<MagnificationMode> modes = {
        MagnificationMode::Laplace,
        MagnificationMode::Color,
        MagnificationMode::Phase,
    };
    const std::vector<cv::Size> sizes = {{640, 360}, {1280, 720}};
    const int nframes = 60;

    std::printf("Mode      Size       CPU (fps)  WGPU (fps)    WGPUx\n");
    std::printf("---------------------------------------------------\n");

    bool allFinite = true;
    for (const auto mode : modes) {
        for (const cv::Size sz : sizes) {
            MagnificationProcessor cpuProc;
            const double cpuFps = benchmarkProcessor(&cpuProc, Backend::Cpu, mode, sz, nframes);
            if (cpuFps < 0.0) {
                std::fprintf(stderr, "CPU benchmark failed for %s %dx%d\n", modeName(mode), sz.width, sz.height);
                allFinite = false;
                continue;
            }

            double wgpuFps = -1.0;
            if (hasWgpu) {
                WgpuMagnificationProcessor wgpuProc;
                wgpuFps = benchmarkProcessor(&wgpuProc, Backend::WebGpu, mode, sz, nframes);
                if (wgpuFps < 0.0) {
                    std::fprintf(stderr, "WebGPU benchmark failed for %s %dx%d\n", modeName(mode),
                                 sz.width, sz.height);
                    allFinite = false;
                }
            }

            std::printf("%-8s  %4dx%-4d  %10.2f", modeName(mode), sz.width, sz.height, cpuFps);
            if (wgpuFps >= 0.0)
                std::printf("  %10.2f  %6.2fx\n", wgpuFps, (cpuFps > 0.01) ? (wgpuFps / cpuFps) : 0.0);
            else
                std::printf("  %10s  %6s\n", "--", "--");
        }
    }

    std::printf("\n");
    if (allFinite) {
        std::printf("All benchmarks completed with finite results.\n");
        return 0;
    } else {
        std::fprintf(stderr, "Some benchmarks encountered non-finite results.\n");
        return 1;
    }
}
