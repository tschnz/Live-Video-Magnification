#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>

#include <webgpu/webgpu_cpp.h>

#include "processing/wgpu/WgpuMat.hpp"

namespace livim {

// One entry per shaders/*.wgsl; the order must match kKernels in WgpuContext.cpp.
enum class WgpuKernel {
    Cvt8uToF32,
    CvtBgr8ToYcc,
    PackF32To8u,
    AddPackTo8u,
    MotionFinalizeYcc,
    PyrDown,
    PyrUpSub,
    PyrUpAdd,
    MotionIirGain,
    CvtBgr8ToYccPlanar,
    RieszBandSplit,
    RieszTransform,
    RieszPhaseDiff,
    Gauss13H,
    Gauss13V,
    RieszBiquad,
    RieszChangeAmp,
    RieszAmplify,
    RieszCollapseStep,
    RieszFinalizeYcc,
    WindowPush,
    WindowGemm,
    MinmaxPartial,
    MinmaxFinal,
    NormalizeGainCol,
    PyrUpPlain,
    ResizeBilinear,
    AddF32,
    PackNormalize8u,
    kCount_,
};

// The device shared by the processing thread and the GUI thread.
class WgpuContext {
public:
    // Brought up on first use; nullptr when WebGPU is unusable.
    static WgpuContext* instance();

    wgpu::Instance& inst() { return instance_; }
    wgpu::Device& device() { return device_; }
    wgpu::Queue& queue() { return queue_; }

    wgpu::ComputePipeline pipeline(WgpuKernel k);

    WgpuMat createMat(int rows, int cols, int channels, WgpuDepth depth = WgpuDepth::F32);

    bool wait(const wgpu::Future& f, std::uint64_t timeoutNs = kDefaultWaitNs);

    // Blocks until all submitted work has completed.
    bool drain();

    // Set on device loss or an uncaptured error; frames then pass through unprocessed.
    bool broken() const { return broken_; }
    std::string lastError() const {
        std::lock_guard<std::mutex> lock(errMutex_);
        return lastError_;
    }

    static constexpr std::uint64_t kDefaultWaitNs = 5'000'000'000;

private:
    WgpuContext() = default;
    bool initialize();

    wgpu::Instance instance_;
    wgpu::Adapter adapter_;
    wgpu::Device device_;
    wgpu::Queue queue_;

    std::mutex pipelineMutex_;
    std::unordered_map<int, wgpu::ComputePipeline> pipelines_;

    std::atomic<bool> broken_{false};
    mutable std::mutex errMutex_;
    std::string lastError_;
};

} // namespace livim
