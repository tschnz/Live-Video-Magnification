#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <vector>

#include <opencv2/core.hpp>

#include "processing/wgpu/WgpuContext.hpp"
#include "processing/wgpu/WgpuMat.hpp"

namespace livim {

// Records one frame of compute dispatches and submits them together.
class WgpuRecorder {
public:
    explicit WgpuRecorder(WgpuContext& ctx);

    void dispatch(WgpuKernel k, std::initializer_list<wgpu::Buffer> storage, const void* params,
                  std::uint32_t paramBytes, std::uint32_t groupsX, std::uint32_t groupsY = 1,
                  std::uint32_t groupsZ = 1);

    // One invocation per element, for the kernels that index with num_workgroups. Counts above
    // WebGPU's 65535 groups per dimension wrap into Y.
    void dispatchElements(WgpuKernel k, std::initializer_list<wgpu::Buffer> storage,
                          const void* params, std::uint32_t paramBytes, std::size_t elems);

    // Copies the first `bytes` bytes, 0 = all.
    void copy(const WgpuMat& src, WgpuMat& dst, std::uint64_t bytes = 0);

    void clear(WgpuMat& m);

    void submit();

    // Workgroup counts for the kernels' @workgroup_size of 256 and 16x16.
    static std::uint32_t groups1d(std::size_t elems) {
        return static_cast<std::uint32_t>((elems + 255) / 256);
    }
    static std::uint32_t groups2d(int dim) { return static_cast<std::uint32_t>((dim + 15) / 16); }

    WgpuContext& ctx() { return ctx_; }

private:
    void ensurePass();
    void endPass();
    wgpu::BindGroup makeBindGroup(const wgpu::ComputePipeline& pipe,
                                  std::initializer_list<wgpu::Buffer> storage,
                                  const wgpu::Buffer& uniformBuf, std::uint64_t uniformOffset,
                                  std::uint64_t uniformSize);

    WgpuContext& ctx_;
    wgpu::CommandEncoder encoder_;
    wgpu::ComputePassEncoder pass_;
    bool passOpen_ = false;
    bool submitted_ = false;

    static constexpr std::uint32_t kSlotBytes = 256;
    static constexpr std::uint32_t kSlotsPerBuf = 64;
    std::vector<wgpu::Buffer> uniformBufs_;
    std::uint32_t nextSlot_ = 0;
};

// Each wrapper mirrors the shader of the same name.
//
// Riesz state is kept in single-channel slabs of stacked h x w planes:
//   level   [lowpass, rieszX, rieszY]
//   phase   [cos, sin, amplitude, blurred amplitude]
//   iir     [low cos, low sin, high cos, high sin]
//   filter  [phase cos, phase sin, reg0 cos, reg0 sin, reg1 cos, reg1 sin], one per cutoff
namespace wgpu_ops {

void cvt8uToF32(WgpuRecorder& r, const WgpuMat& src8u, WgpuMat& dst, float scale);

void cvtBgr8ToYcc(WgpuRecorder& r, const WgpuMat& src8u, WgpuMat& dst, float scale);

void packF32To8u(WgpuRecorder& r, const WgpuMat& src, WgpuMat& dst8u, float scale, float offset);

void addPackTo8u(WgpuRecorder& r, const WgpuMat& a, const WgpuMat& b, WgpuMat& dst8u, float scale,
                 float offset);

void motionFinalizeYcc(WgpuRecorder& r, const WgpuMat& work, const WgpuMat& motion, WgpuMat& dst8u,
                       float atten, float scale, float offset);

void pyrDown(WgpuRecorder& r, const WgpuMat& src, WgpuMat& dst);

void pyrUpSub(WgpuRecorder& r, const WgpuMat& down, const WgpuMat& cur, WgpuMat& band);

void pyrUpAdd(WgpuRecorder& r, const WgpuMat& src, const WgpuMat& band, WgpuMat& out);

void motionIirGain(WgpuRecorder& r, const WgpuMat& src, WgpuMat& hi, WgpuMat& lo, WgpuMat& motion,
                   float coLow, float coHigh, float gain);

void cvtBgr8ToYccPlanar(WgpuRecorder& r, const WgpuMat& src8u, WgpuMat& y, WgpuMat& cr, WgpuMat& cb,
                        float scale);

void rieszBandSplit(WgpuRecorder& r, const WgpuMat& octave, WgpuMat& slab, WgpuMat& sub,
                    cv::Size size);

void rieszTransform(WgpuRecorder& r, WgpuMat& slab, cv::Size size);

void rieszPhaseDiff(WgpuRecorder& r, const WgpuMat& cur, const WgpuMat& prior, WgpuMat& pd,
                    cv::Size size);

void gauss13(WgpuRecorder& r, bool horizontal, const WgpuMat& src, WgpuMat& dst, cv::Size size,
             int planes, int srcPlane, int dstPlane, const float* w13);

void rieszBiquad(WgpuRecorder& r, const WgpuMat& pd, WgpuMat& state, WgpuMat& iir, cv::Size size,
                 int outPlane, const double* b, const double* a);

void rieszChangeAmp(WgpuRecorder& r, const WgpuMat& iir, const WgpuMat& pd, WgpuMat& tmp,
                    cv::Size size);

void rieszAmplify(WgpuRecorder& r, const WgpuMat& chg, const WgpuMat& pd, const WgpuMat& old,
                  WgpuMat& cur, cv::Size size, float alpha, float threshold);

void rieszCollapseStep(WgpuRecorder& r, const WgpuMat& small, const WgpuMat& octaveSlab,
                       WgpuMat& out, cv::Size smallSize, cv::Size outSize);

void rieszFinalizeYcc(WgpuRecorder& r, const WgpuMat& magY, const WgpuMat& cr, const WgpuMat& cb,
                      WgpuMat& dst8u, float scale, float offset);

void windowPush(WgpuRecorder& r, const WgpuMat& src, WgpuMat& window, int plen, int cap, int col);

void windowGemm(WgpuRecorder& r, const WgpuMat& window, const WgpuMat& G, WgpuMat& filtered,
                int plen, int cap, int w, int head);

void minmax(WgpuRecorder& r, const WgpuMat& src, std::size_t count, WgpuMat& partial,
            WgpuMat& pair);

void normalizeGainCol(WgpuRecorder& r, const WgpuMat& filtered, const WgpuMat& pair,
                      WgpuMat& outCol, int plen, int w, float amp);

void pyrUpPlain(WgpuRecorder& r, const WgpuMat& src, WgpuMat& dst);

void resizeBilinear(WgpuRecorder& r, const WgpuMat& src, WgpuMat& dst);

void addF32(WgpuRecorder& r, const WgpuMat& a, const WgpuMat& b, WgpuMat& out);

void packNormalize8u(WgpuRecorder& r, const WgpuMat& src, const WgpuMat& pair, WgpuMat& dst8u);

} // namespace wgpu_ops

// `src` must be continuous.
void wgpuUpload(WgpuContext& ctx, const cv::Mat& src, WgpuMat& dst);

// Blocks until the data is back. False on a device error or timeout.
bool wgpuDownload(WgpuContext& ctx, const WgpuMat& src, cv::Mat& dst);

} // namespace livim
