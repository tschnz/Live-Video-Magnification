#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

#include <opencv2/core.hpp>

#include "core/GpuSupport.hpp"
#include "export/Exporter.hpp"
#include "export/IExportFrameSource.hpp"
#include "processing/MagnificationParamsUi.hpp"
#include "processing/wgpu/WgpuContext.hpp"

using namespace livim;
namespace fs = std::filesystem;

namespace {
int g_failures = 0;

void check(bool pass, const std::string& what) {
    std::printf("  %s -> %s\n", what.c_str(), pass ? "ok" : "FAIL");
    if (!pass) ++g_failures;
}

// A buffer usage that WebGPU forbids, reported like any other device error.
void breakDevice() {
    wgpu::BufferDescriptor desc = {};
    desc.size = 16;
    desc.usage = wgpu::BufferUsage::MapRead | wgpu::BufferUsage::Storage;
    WgpuContext::instance()->device().CreateBuffer(&desc);
}

class BreakingSource : public IExportFrameSource {
public:
    bool open() override { return true; }
    int frameCount() const override { return 40; }
    cv::Size size() const override { return {128, 96}; }
    bool next(cv::Mat& out) override {
        if (++delivered_ > 40) return false;
        if (delivered_ == 20) breakDevice();
        out = cv::Mat(size(), CV_8UC3, cv::Scalar::all(delivered_));
        return true;
    }
    void close() override {}

private:
    int delivered_ = 0;
};

} // namespace

int main() {
    if (gpuUnavailableReason()) {
        std::printf("skipped, no GPU\n");
        return 0;
    }

    const fs::path out = fs::temp_directory_path() / "livim_gpu_failure.avi";
    ExportRequest req;
    req.config.magnification = toParams(defaultsFor(MagnificationMode::Phase));
    req.pipeline = PipelineMode::Gpu;
    req.format = ExportFormat::AviMjpg;
    req.outputPath = out.string();

    Exporter exporter;
    exporter.start(std::make_unique<BreakingSource>(), req);
    exporter.join();
    const ExportProgress p = exporter.progress();
    std::printf("  %s\n", p.error.c_str());
    check(p.phase == ExportPhase::Error, "an export on a failing GPU reports an error");
    check(!fs::exists(out), "and leaves no file behind");
    check(gpuUnavailableReason() != nullptr, "the GPU is no longer offered");
    return g_failures == 0 ? 0 : 1;
}
