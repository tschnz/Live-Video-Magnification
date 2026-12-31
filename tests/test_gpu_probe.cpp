#include <cstdio>

#include "core/GpuSupport.hpp"

using namespace livim;

namespace {
int g_checks = 0;
bool g_ok = true;

void check(bool pass, const char* name, const char* detail) {
    ++g_checks;
    std::printf("  %s: %s -> %s\n", name, detail, pass ? "ok" : "FAIL");
    if (!pass) g_ok = false;
}

} // namespace

int main() {
    std::printf("GPU probe results (hardware-dependent, reported not asserted):\n");
    const bool webgpu = hasUsableWebGpu();
    const char* reason = gpuUnavailableReason();
    std::printf("  hasUsableWebGpu()      = %s\n", webgpu ? "true" : "false");
    std::printf("  gpuUnavailableReason() = %s\n", reason ? reason : "(nullptr -- GPU offered)");
    if (!webgpu) {
        std::printf("  *** NOTE: no usable GPU on this machine -- consistency checks only. ***\n");
    }

    check(hasUsableWebGpu() == webgpu, "probe cache", "hasUsableWebGpu stable across calls");

    check((reason == nullptr) == webgpu, "gate consistency",
          "gpuUnavailableReason() matches the WebGPU probe");
    const char* reason2 = gpuUnavailableReason();
    check((reason2 == nullptr) == (reason == nullptr), "gate cache",
          "gpuUnavailableReason stable across calls");

    std::printf("%d checks, %s\n", g_checks, g_ok ? "all ok" : "FAILURES");
    return g_ok ? 0 : 1;
}
