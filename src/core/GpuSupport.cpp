#include "core/GpuSupport.hpp"

#include "core/Log.hpp"
#include "processing/wgpu/WgpuContext.hpp"

#include <webgpu/webgpu_cpp.h>
#include <webgpu/webgpu_cpp_print.h>

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <string>
#include <string_view>
#include <utility>

namespace livim {
namespace {

constexpr char kSmokeShader[] = R"(
@group(0) @binding(0) var<storage, read_write> data: array<f32>;
@compute @workgroup_size(16)
fn main(@builtin(global_invocation_id) gid: vec3u) {
    if (gid.x < arrayLength(&data)) {
        data[gid.x] = data[gid.x] + data[gid.x];
    }
}
)";

constexpr std::uint64_t kWaitNs = 5'000'000'000;

bool probeFail(const char* stage, std::string_view message = {}) {
    LIVIM_LOG_WARNING("WebGPU probe failed at " << stage << (message.empty() ? "" : ": ") << message);
    return false;
}

bool probeWebGpu() {
    static constexpr auto kTimedWait = wgpu::InstanceFeatureName::TimedWaitAny;
    wgpu::InstanceDescriptor idesc = {};
    idesc.requiredFeatureCount = 1;
    idesc.requiredFeatures = &kTimedWait;
    wgpu::Instance instance = wgpu::CreateInstance(&idesc);
    if (!instance) return probeFail("instance creation");

    wgpu::Adapter adapter;
    std::string adapterErr;
    wgpu::RequestAdapterOptions opts = {};
    // Keep the adapter options in sync with WgpuContext::initialize().
    opts.powerPreference = wgpu::PowerPreference::HighPerformance;
    if (const char* fallback = std::getenv("LIVIM_WGPU_FORCE_FALLBACK"); fallback && fallback[0] == '1')
        opts.forceFallbackAdapter = true;
    auto adapterFuture = instance.RequestAdapter(
        &opts, wgpu::CallbackMode::WaitAnyOnly,
        [&adapter, &adapterErr](wgpu::RequestAdapterStatus status, wgpu::Adapter a, wgpu::StringView msg) {
            if (status == wgpu::RequestAdapterStatus::Success)
                adapter = std::move(a);
            else
                adapterErr = std::string_view(msg);
        });
    if (instance.WaitAny(adapterFuture, kWaitNs) != wgpu::WaitStatus::Success || !adapter)
        return probeFail("adapter request", adapterErr);

    wgpu::AdapterInfo info = {};
    if (adapter.GetInfo(&info) == wgpu::Status::Success)
        LIVIM_LOG_INFO("GPU " << std::string_view(info.device) << " (" << std::string_view(info.vendor) << ' '
                              << std::string_view(info.architecture) << "), driver "
                              << std::string_view(info.description) << ", " << info.backendType << ", "
                              << info.adapterType);

    std::string deviceErr;
    wgpu::DeviceDescriptor ddesc = {};
    ddesc.SetDeviceLostCallback(wgpu::CallbackMode::AllowSpontaneous,
                                [](const wgpu::Device&, wgpu::DeviceLostReason, wgpu::StringView) {});
    ddesc.SetUncapturedErrorCallback(
        [](const wgpu::Device&, wgpu::ErrorType, wgpu::StringView msg, std::string* err) {
            if (err->empty()) *err = std::string_view(msg);
        },
        &deviceErr);

    wgpu::Device device;
    auto deviceFuture = adapter.RequestDevice(
        &ddesc, wgpu::CallbackMode::WaitAnyOnly,
        [&device, &deviceErr](wgpu::RequestDeviceStatus status, wgpu::Device d, wgpu::StringView msg) {
            if (status == wgpu::RequestDeviceStatus::Success)
                device = std::move(d);
            else if (deviceErr.empty())
                deviceErr = std::string_view(msg);
        });
    if (instance.WaitAny(deviceFuture, kWaitNs) != wgpu::WaitStatus::Success || !device)
        return probeFail("device request", deviceErr);
    wgpu::Queue queue = device.GetQueue();

    constexpr std::uint32_t kCount = 16;
    constexpr std::uint64_t kBytes = kCount * sizeof(float);

    wgpu::BufferDescriptor storageDesc = {};
    storageDesc.size = kBytes;
    storageDesc.usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc;
    storageDesc.mappedAtCreation = true;
    wgpu::Buffer storage = device.CreateBuffer(&storageDesc);
    if (!storage) return probeFail("storage buffer creation", deviceErr);
    {
        auto* p = static_cast<float*>(storage.GetMappedRange());
        if (!p) return probeFail("storage buffer mapping", deviceErr);
        for (std::uint32_t i = 0; i < kCount; ++i) p[i] = 2.0f;
        storage.Unmap();
    }

    wgpu::BufferDescriptor readbackDesc = {};
    readbackDesc.size = kBytes;
    readbackDesc.usage = wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst;
    wgpu::Buffer readback = device.CreateBuffer(&readbackDesc);
    if (!readback) return probeFail("readback buffer creation", deviceErr);

    wgpu::ShaderSourceWGSL wgsl = {};
    wgsl.code = kSmokeShader;
    wgpu::ShaderModuleDescriptor smDesc = {};
    smDesc.nextInChain = &wgsl;
    wgpu::ShaderModule module = device.CreateShaderModule(&smDesc);
    if (!module) return probeFail("shader module creation", deviceErr);

    wgpu::ComputePipelineDescriptor cpDesc = {};
    cpDesc.compute.module = module;
    cpDesc.compute.entryPoint = "main";
    wgpu::ComputePipeline pipeline = device.CreateComputePipeline(&cpDesc);
    if (!pipeline) return probeFail("compute pipeline creation", deviceErr);

    wgpu::BindGroupEntry entry = {};
    entry.binding = 0;
    entry.buffer = storage;
    entry.size = kBytes;
    wgpu::BindGroupDescriptor bgDesc = {};
    bgDesc.layout = pipeline.GetBindGroupLayout(0);
    bgDesc.entryCount = 1;
    bgDesc.entries = &entry;
    wgpu::BindGroup bindGroup = device.CreateBindGroup(&bgDesc);
    if (!bindGroup) return probeFail("bind group creation", deviceErr);

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    {
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(1);
        pass.End();
    }
    encoder.CopyBufferToBuffer(storage, 0, readback, 0, kBytes);
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    bool mapped = false;
    std::string mapErr;
    auto mapFuture = readback.MapAsync(
        wgpu::MapMode::Read, 0, kBytes, wgpu::CallbackMode::WaitAnyOnly,
        [&mapped, &mapErr](wgpu::MapAsyncStatus status, wgpu::StringView msg) {
            mapped = (status == wgpu::MapAsyncStatus::Success);
            if (!mapped) mapErr = std::string_view(msg);
        });
    if (instance.WaitAny(mapFuture, kWaitNs) != wgpu::WaitStatus::Success || !mapped)
        return probeFail("readback mapping", !mapErr.empty() ? mapErr : deviceErr);

    const auto* out = static_cast<const float*>(readback.GetConstMappedRange());
    if (!out) return probeFail("mapped range access", deviceErr);
    bool valuesOk = true;
    for (std::uint32_t i = 0; valuesOk && i < kCount; ++i) valuesOk = (out[i] == 4.0f);
    readback.Unmap();
    if (!deviceErr.empty()) return probeFail("compute dispatch (uncaptured device error)", deviceErr);
    if (!valuesOk) return probeFail("result verification (wrong values read back)");
    return true;
}

} // namespace

bool hasUsableWebGpu() {
    static const bool usable = [] {
        try {
            return probeWebGpu();
        } catch (const std::exception& e) {
            return probeFail("an exception", e.what());
        } catch (...) {
            return probeFail("an unknown exception");
        }
    }();
    return usable;
}

const char* gpuUnavailableReason() {
    if (!hasUsableWebGpu()) return "no usable WebGPU (Dawn) device detected";
    if (WgpuContext::failed()) return "the device stopped working, restart LiViM to use it again";
    return nullptr;
}

} // namespace livim
