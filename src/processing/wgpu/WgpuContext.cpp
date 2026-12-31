#include "processing/wgpu/WgpuContext.hpp"

#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "wgsl_embedded.hpp"

namespace livim {
namespace {

struct KernelSource {
    const char* name;
    const char* wgsl;
};
// Order must match the WgpuKernel enum.
constexpr KernelSource kKernels[] = {
    {"cvt_8u_to_f32", wgsl::cvt_8u_to_f32},
    {"cvt_bgr8_to_ycc", wgsl::cvt_bgr8_to_ycc},
    {"pack_f32_to_8u", wgsl::pack_f32_to_8u},
    {"add_pack_to_8u", wgsl::add_pack_to_8u},
    {"motion_finalize_ycc", wgsl::motion_finalize_ycc},
    {"pyrdown", wgsl::pyrdown},
    {"pyrup_sub", wgsl::pyrup_sub},
    {"pyrup_add", wgsl::pyrup_add},
    {"motion_iir_gain", wgsl::motion_iir_gain},
    {"cvt_bgr8_to_ycc_planar", wgsl::cvt_bgr8_to_ycc_planar},
    {"riesz_band_split", wgsl::riesz_band_split},
    {"riesz_transform", wgsl::riesz_transform},
    {"riesz_phase_diff", wgsl::riesz_phase_diff},
    {"gauss13_h", wgsl::gauss13_h},
    {"gauss13_v", wgsl::gauss13_v},
    {"riesz_biquad", wgsl::riesz_biquad},
    {"riesz_change_amp", wgsl::riesz_change_amp},
    {"riesz_amplify", wgsl::riesz_amplify},
    {"riesz_collapse_step", wgsl::riesz_collapse_step},
    {"riesz_finalize_ycc", wgsl::riesz_finalize_ycc},
    {"window_push", wgsl::window_push},
    {"window_sum", wgsl::window_sum},
    {"pyrup_plain", wgsl::pyrup_plain},
    {"resize_bilinear", wgsl::resize_bilinear},
};
static_assert(sizeof(kKernels) / sizeof(kKernels[0]) == static_cast<int>(WgpuKernel::kCount_),
              "kernel table out of sync with the WgpuKernel enum");

std::atomic<bool> g_failed{false};

} // namespace

WgpuContext* WgpuContext::instance() {
    static WgpuContext* ctx = []() -> WgpuContext* {
        auto* c = new WgpuContext();
        if (!c->initialize()) {
            g_failed = true;
            delete c;
            return nullptr;
        }
        return c;
    }();
    return ctx;
}

WgpuContext& WgpuContext::require() {
    WgpuContext* ctx = instance();
    if (!ctx) throw std::runtime_error("no GPU device");
    if (ctx->broken()) {
        const std::string error = ctx->lastError();
        throw std::runtime_error("GPU device error: " + error.substr(0, error.find('\n')));
    }
    return *ctx;
}

bool WgpuContext::failed() { return g_failed; }

void WgpuContext::markBroken(std::string_view message) {
    {
        std::lock_guard<std::mutex> lock(errMutex_);
        if (lastError_.empty()) lastError_.assign(message);
    }
    broken_ = true;
    g_failed = true;
}

bool WgpuContext::initialize() {
    static constexpr auto kTimedWait = wgpu::InstanceFeatureName::TimedWaitAny;
    wgpu::InstanceDescriptor idesc = {};
    idesc.requiredFeatureCount = 1;
    idesc.requiredFeatures = &kTimedWait;
    instance_ = wgpu::CreateInstance(&idesc);
    if (!instance_) return false;

    wgpu::RequestAdapterOptions opts = {};
    // The default adapter on hybrid laptops is often the integrated GPU. Keep in sync with the probe
    // in GpuSupport.cpp.
    opts.powerPreference = wgpu::PowerPreference::HighPerformance;
    if (const char* fb = std::getenv("LIVIM_WGPU_FORCE_FALLBACK"); fb && fb[0] == '1')
        opts.forceFallbackAdapter = true;
    auto adapterFuture = instance_.RequestAdapter(
        &opts, wgpu::CallbackMode::WaitAnyOnly,
        [this](wgpu::RequestAdapterStatus status, wgpu::Adapter a, wgpu::StringView) {
            if (status == wgpu::RequestAdapterStatus::Success) adapter_ = std::move(a);
        });
    if (!wait(adapterFuture) || !adapter_) return false;

    {
        wgpu::AdapterInfo info = {};
        if (adapter_.GetInfo(&info) == wgpu::Status::Success) {
            const std::string_view dev(info.device);
            std::fprintf(stderr, "livim: WebGPU adapter: %.*s (backend %d, type %d)\n",
                         static_cast<int>(dev.size()), dev.data(),
                         static_cast<int>(info.backendType), static_cast<int>(info.adapterType));
        }
    }

    wgpu::DeviceDescriptor ddesc = {};
    // Dawn does no locking without this, and two threads use the device.
    static constexpr auto kImplicitSync = wgpu::FeatureName::ImplicitDeviceSynchronization;
    ddesc.requiredFeatureCount = 1;
    ddesc.requiredFeatures = &kImplicitSync;
    // The defaults (128 MiB bindings, 256 MiB buffers) are too small for 4K frames.
    wgpu::Limits supported = {};
    wgpu::Limits required = {};
    if (adapter_.GetLimits(&supported) == wgpu::Status::Success) {
        required.maxBufferSize = supported.maxBufferSize;
        required.maxStorageBufferBindingSize = supported.maxStorageBufferBindingSize;
        ddesc.requiredLimits = &required;
    }
    ddesc.SetDeviceLostCallback(
        wgpu::CallbackMode::AllowSpontaneous,
        [](const wgpu::Device&, wgpu::DeviceLostReason reason, wgpu::StringView msg,
           WgpuContext* self) {
            if (reason == wgpu::DeviceLostReason::Destroyed) return;
            const std::string_view sv(msg);
            self->markBroken(sv);
            std::fprintf(stderr, "livim: WebGPU device lost: %.*s\n", static_cast<int>(sv.size()),
                         sv.data());
        },
        this);
    ddesc.SetUncapturedErrorCallback(
        [](const wgpu::Device&, wgpu::ErrorType, wgpu::StringView msg, WgpuContext* self) {
            const std::string_view sv(msg);
            self->markBroken(sv);
            std::fprintf(stderr, "livim: WebGPU device error: %.*s\n", static_cast<int>(sv.size()),
                         sv.data());
        },
        this);

    auto deviceFuture = adapter_.RequestDevice(
        &ddesc, wgpu::CallbackMode::WaitAnyOnly,
        [this](wgpu::RequestDeviceStatus status, wgpu::Device d, wgpu::StringView) {
            if (status == wgpu::RequestDeviceStatus::Success) device_ = std::move(d);
        });
    if (!wait(deviceFuture) || !device_) return false;
    queue_ = device_.GetQueue();
    return true;
}

wgpu::ComputePipeline WgpuContext::pipeline(WgpuKernel k) {
    const int key = static_cast<int>(k);
    std::lock_guard<std::mutex> lock(pipelineMutex_);
    if (auto it = pipelines_.find(key); it != pipelines_.end()) return it->second;

    const KernelSource& src = kKernels[key];
    wgpu::ShaderSourceWGSL wgslDesc = {};
    wgslDesc.code = src.wgsl;
    wgpu::ShaderModuleDescriptor smDesc = {};
    smDesc.nextInChain = &wgslDesc;
    smDesc.label = src.name;
    wgpu::ShaderModule module = device_.CreateShaderModule(&smDesc);

    wgpu::ComputePipelineDescriptor cpDesc = {};
    cpDesc.label = src.name;
    cpDesc.compute.module = module;
    cpDesc.compute.entryPoint = "main";
    wgpu::ComputePipeline p = device_.CreateComputePipeline(&cpDesc);
    pipelines_.emplace(key, p);
    return p;
}

WgpuMat WgpuContext::createMat(int rows, int cols, int channels, WgpuDepth depth) {
    WgpuMat m;
    m.rows = rows;
    m.cols = cols;
    m.channels = channels;
    m.depth = depth;
    wgpu::BufferDescriptor desc = {};
    desc.size = m.byteSize();
    desc.usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::CopyDst;
    m.buf = device_.CreateBuffer(&desc);
    return m;
}

bool WgpuContext::wait(const wgpu::Future& f, std::uint64_t timeoutNs) {
    return instance_.WaitAny(f, timeoutNs) == wgpu::WaitStatus::Success;
}

bool WgpuContext::drain() {
    auto f = queue_.OnSubmittedWorkDone(wgpu::CallbackMode::WaitAnyOnly,
                                        [](wgpu::QueueWorkDoneStatus, wgpu::StringView) {});
    return wait(f);
}

} // namespace livim
