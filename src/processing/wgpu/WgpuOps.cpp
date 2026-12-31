#include "processing/wgpu/WgpuOps.hpp"

#include <algorithm>
#include <cassert>
#include <cstring>

namespace livim {
namespace {

constexpr std::uint32_t kMaxGroups = 65535;

template <class T> constexpr std::uint32_t u32(T v) { return static_cast<std::uint32_t>(v); }

} // namespace

WgpuRecorder::WgpuRecorder(WgpuContext& ctx) : ctx_(ctx) {
    encoder_ = ctx_.device().CreateCommandEncoder();
}

void WgpuRecorder::ensurePass() {
    if (!passOpen_) {
        pass_ = encoder_.BeginComputePass();
        passOpen_ = true;
    }
}

void WgpuRecorder::endPass() {
    if (passOpen_) {
        pass_.End();
        pass_ = nullptr;
        passOpen_ = false;
    }
}

wgpu::BindGroup WgpuRecorder::makeBindGroup(const wgpu::ComputePipeline& pipe,
                                            std::initializer_list<wgpu::Buffer> storage,
                                            const wgpu::Buffer& uniformBuf,
                                            std::uint64_t uniformOffset,
                                            std::uint64_t uniformSize) {
    wgpu::BindGroupEntry entries[8] = {};
    std::uint32_t n = 0;
    entries[n].binding = 0;
    entries[n].buffer = uniformBuf;
    entries[n].offset = uniformOffset;
    entries[n].size = uniformSize;
    ++n;
    for (const wgpu::Buffer& b : storage) {
        entries[n].binding = n;
        entries[n].buffer = b;
        ++n;
    }
    wgpu::BindGroupDescriptor desc = {};
    desc.layout = pipe.GetBindGroupLayout(0);
    desc.entryCount = n;
    desc.entries = entries;
    return ctx_.device().CreateBindGroup(&desc);
}

void WgpuRecorder::dispatch(WgpuKernel k, std::initializer_list<wgpu::Buffer> storage,
                            const void* params, std::uint32_t paramBytes, std::uint32_t groupsX,
                            std::uint32_t groupsY, std::uint32_t groupsZ) {
    assert(!submitted_);
    assert(paramBytes <= kSlotBytes);

    // Every dispatch needs its own slot: WriteBuffer runs before the submit, so a reused slot would
    // overwrite the params of earlier dispatches.
    const std::uint32_t bufIdx = nextSlot_ / kSlotsPerBuf;
    const std::uint32_t slotInBuf = nextSlot_ % kSlotsPerBuf;
    if (bufIdx >= uniformBufs_.size()) {
        wgpu::BufferDescriptor desc = {};
        desc.size = static_cast<std::uint64_t>(kSlotBytes) * kSlotsPerBuf;
        desc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
        uniformBufs_.push_back(ctx_.device().CreateBuffer(&desc));
    }
    const wgpu::Buffer& ubuf = uniformBufs_[bufIdx];
    const std::uint64_t uoffset = static_cast<std::uint64_t>(slotInBuf) * kSlotBytes;
    ctx_.queue().WriteBuffer(ubuf, uoffset, params, paramBytes);
    ++nextSlot_;

    wgpu::ComputePipeline pipe = ctx_.pipeline(k);
    wgpu::BindGroup bg = makeBindGroup(pipe, storage, ubuf, uoffset, paramBytes);
    ensurePass();
    pass_.SetPipeline(pipe);
    pass_.SetBindGroup(0, bg);
    pass_.DispatchWorkgroups(groupsX, groupsY, groupsZ);
}

void WgpuRecorder::dispatchElements(WgpuKernel k, std::initializer_list<wgpu::Buffer> storage,
                                    const void* params, std::uint32_t paramBytes,
                                    std::size_t elems) {
    const std::uint32_t groups = groups1d(elems);
    dispatch(k, storage, params, paramBytes, std::min(groups, kMaxGroups),
             (groups + kMaxGroups - 1) / kMaxGroups);
}

void WgpuRecorder::copy(const WgpuMat& src, WgpuMat& dst, std::uint64_t bytes) {
    assert(!submitted_);
    if (bytes == 0) bytes = src.byteSize();
    assert(bytes <= src.byteSize() && bytes <= dst.byteSize());
    endPass();
    encoder_.CopyBufferToBuffer(src.buf, 0, dst.buf, 0, bytes);
}

void WgpuRecorder::clear(WgpuMat& m) {
    assert(!submitted_);
    endPass();
    encoder_.ClearBuffer(m.buf, 0, m.byteSize());
}

void WgpuRecorder::submit() {
    assert(!submitted_);
    endPass();
    wgpu::CommandBuffer commands = encoder_.Finish();
    ctx_.queue().Submit(1, &commands);
    submitted_ = true;
}

namespace wgpu_ops {
namespace {

// Uniform structs must match the Params struct of their shaders, padding included.
struct CountScaleParams {
    std::uint32_t count;
    std::uint32_t pad0;
    float scale;
    float offset;
};
struct SizeParams {
    std::uint32_t srcW, srcH, dstW, dstH, ch, p0, p1, p2;
};
struct IirParams {
    std::uint32_t count, pad0;
    float coLow, coHigh, gain, pad1, pad2, pad3;
};
struct FinalizeYccParams {
    std::uint32_t count, pad0;
    float scale, offset, atten, pad1, pad2, pad3;
};

} // namespace

void cvt8uToF32(WgpuRecorder& r, const WgpuMat& src8u, WgpuMat& dst, float scale) {
    assert(src8u.depth == WgpuDepth::U8 && dst.depth == WgpuDepth::F32);
    assert(src8u.elemCount() == dst.elemCount());
    const CountScaleParams p{u32(dst.elemCount()), 0, scale, 0.0f};
    r.dispatchElements(WgpuKernel::Cvt8uToF32, {src8u.buf, dst.buf}, &p, sizeof(p),
                       dst.elemCount());
}

void cvtBgr8ToYcc(WgpuRecorder& r, const WgpuMat& src8u, WgpuMat& dst, float scale) {
    assert(src8u.depth == WgpuDepth::U8 && dst.depth == WgpuDepth::F32);
    assert(src8u.channels == 3 && dst.channels == 3);
    assert(src8u.elemCount() == dst.elemCount());
    const CountScaleParams p{u32(dst.elemCount()), 0, scale, 0.0f};
    r.dispatchElements(WgpuKernel::CvtBgr8ToYcc, {src8u.buf, dst.buf}, &p, sizeof(p),
                       dst.elemCount());
}

void packF32To8u(WgpuRecorder& r, const WgpuMat& src, WgpuMat& dst8u, float scale, float offset) {
    assert(src.depth == WgpuDepth::F32 && dst8u.depth == WgpuDepth::U8);
    assert(src.elemCount() == dst8u.elemCount());
    const CountScaleParams p{u32(src.elemCount()), 0, scale, offset};
    r.dispatchElements(WgpuKernel::PackF32To8u, {src.buf, dst8u.buf}, &p, sizeof(p),
                       (src.elemCount() + 3) / 4);
}

void addPackTo8u(WgpuRecorder& r, const WgpuMat& a, const WgpuMat& b, WgpuMat& dst8u, float scale,
                 float offset) {
    assert(a.elemCount() == b.elemCount() && a.elemCount() == dst8u.elemCount());
    assert(dst8u.depth == WgpuDepth::U8);
    const CountScaleParams p{u32(a.elemCount()), 0, scale, offset};
    r.dispatchElements(WgpuKernel::AddPackTo8u, {a.buf, b.buf, dst8u.buf}, &p, sizeof(p),
                       (a.elemCount() + 3) / 4);
}

void motionFinalizeYcc(WgpuRecorder& r, const WgpuMat& work, const WgpuMat& motion, WgpuMat& dst8u,
                       float atten, float scale, float offset) {
    assert(work.elemCount() == motion.elemCount() && work.elemCount() == dst8u.elemCount());
    assert(work.channels == 3 && dst8u.channels == 3 && dst8u.depth == WgpuDepth::U8);
    const FinalizeYccParams p{u32(work.elemCount()), 0, scale, offset, atten, 0.0f, 0.0f, 0.0f};
    r.dispatchElements(WgpuKernel::MotionFinalizeYcc, {work.buf, motion.buf, dst8u.buf}, &p,
                       sizeof(p), (work.elemCount() + 3) / 4);
}

void pyrDown(WgpuRecorder& r, const WgpuMat& src, WgpuMat& dst) {
    assert(dst.cols == (src.cols + 1) / 2 && dst.rows == (src.rows + 1) / 2);
    assert(src.channels == dst.channels);
    const SizeParams p{u32(src.cols), u32(src.rows), u32(dst.cols), u32(dst.rows),
                       u32(src.channels), 0, 0, 0};
    r.dispatch(WgpuKernel::PyrDown, {src.buf, dst.buf}, &p, sizeof(p),
               WgpuRecorder::groups2d(dst.cols), WgpuRecorder::groups2d(dst.rows));
}

void pyrUpSub(WgpuRecorder& r, const WgpuMat& down, const WgpuMat& cur, WgpuMat& band) {
    assert(cur.cols == band.cols && cur.rows == band.rows);
    assert(down.channels == cur.channels && cur.channels == band.channels);
    const SizeParams p{u32(down.cols), u32(down.rows), u32(band.cols), u32(band.rows),
                       u32(band.channels), 0, 0, 0};
    r.dispatch(WgpuKernel::PyrUpSub, {down.buf, cur.buf, band.buf}, &p, sizeof(p),
               WgpuRecorder::groups2d(band.cols), WgpuRecorder::groups2d(band.rows));
}

void pyrUpAdd(WgpuRecorder& r, const WgpuMat& src, const WgpuMat& band, WgpuMat& out) {
    assert(band.cols == out.cols && band.rows == out.rows);
    assert(src.channels == band.channels && band.channels == out.channels);
    const SizeParams p{u32(src.cols), u32(src.rows), u32(out.cols), u32(out.rows),
                       u32(out.channels), 0, 0, 0};
    r.dispatch(WgpuKernel::PyrUpAdd, {src.buf, band.buf, out.buf}, &p, sizeof(p),
               WgpuRecorder::groups2d(out.cols), WgpuRecorder::groups2d(out.rows));
}

void motionIirGain(WgpuRecorder& r, const WgpuMat& src, WgpuMat& hi, WgpuMat& lo, WgpuMat& motion,
                   float coLow, float coHigh, float gain) {
    assert(src.elemCount() == hi.elemCount() && src.elemCount() == lo.elemCount() &&
           src.elemCount() == motion.elemCount());
    const IirParams p{u32(src.elemCount()), 0, coLow, coHigh, gain, 0.0f, 0.0f, 0.0f};
    r.dispatchElements(WgpuKernel::MotionIirGain, {src.buf, hi.buf, lo.buf, motion.buf}, &p,
                       sizeof(p), src.elemCount());
}

namespace {

struct BandSplitParams {
    std::uint32_t srcW, srcH, subW, subH;
};
struct Size2Params {
    std::uint32_t w, h, p0, p1;
};
struct Gauss13Params {
    std::uint32_t w, h, planes, srcPlane, dstPlane, p0, p1, p2;
    float weights[16];
};
struct BiquadParams {
    std::uint32_t count, outPlane;
    float b0, b1, b2, a1, a2, p0;
};
struct AmplifyParams {
    std::uint32_t count, p0;
    float alpha, threshold;
};
struct CollapseParams {
    std::uint32_t outW, outH, smallW, smallH;
};

inline std::uint32_t area(cv::Size s) {
    return u32(s.width) * u32(s.height);
}

} // namespace

void cvtBgr8ToYccPlanar(WgpuRecorder& r, const WgpuMat& src8u, WgpuMat& y, WgpuMat& cr, WgpuMat& cb,
                        float scale) {
    assert(src8u.depth == WgpuDepth::U8 && src8u.channels == 3);
    assert(y.elemCount() * 3 == src8u.elemCount());
    const CountScaleParams p{u32(y.elemCount()), 0, scale, 0.0f};
    r.dispatchElements(WgpuKernel::CvtBgr8ToYccPlanar, {src8u.buf, y.buf, cr.buf, cb.buf}, &p,
                       sizeof(p), y.elemCount());
}

void rieszBandSplit(WgpuRecorder& r, const WgpuMat& octave, WgpuMat& slab, WgpuMat& sub,
                    cv::Size size) {
    const BandSplitParams p{u32(size.width), u32(size.height), u32((size.width + 1) / 2),
                            u32((size.height + 1) / 2)};
    r.dispatch(WgpuKernel::RieszBandSplit, {octave.buf, slab.buf, sub.buf}, &p, sizeof(p),
               WgpuRecorder::groups2d(size.width), WgpuRecorder::groups2d(size.height));
}

void rieszTransform(WgpuRecorder& r, WgpuMat& slab, cv::Size size) {
    const Size2Params p{u32(size.width), u32(size.height), 0, 0};
    r.dispatch(WgpuKernel::RieszTransform, {slab.buf}, &p, sizeof(p),
               WgpuRecorder::groups2d(size.width), WgpuRecorder::groups2d(size.height));
}

void rieszPhaseDiff(WgpuRecorder& r, const WgpuMat& cur, const WgpuMat& prior, WgpuMat& pd,
                    cv::Size size) {
    const Size2Params p{area(size), 0, 0, 0};
    r.dispatchElements(WgpuKernel::RieszPhaseDiff, {cur.buf, prior.buf, pd.buf}, &p, sizeof(p),
                       area(size));
}

void gauss13(WgpuRecorder& r, bool horizontal, const WgpuMat& src, WgpuMat& dst, cv::Size size,
             int planes, int srcPlane, int dstPlane, const float* w13) {
    Gauss13Params p{u32(size.width), u32(size.height), u32(planes), u32(srcPlane), u32(dstPlane), 0,
                    0, 0, {}};
    for (int i = 0; i < 13; ++i) p.weights[i] = w13[i];
    const std::uint32_t gx = WgpuRecorder::groups2d(size.width);
    const std::uint32_t gy = WgpuRecorder::groups2d(size.height);
    r.dispatch(horizontal ? WgpuKernel::Gauss13H : WgpuKernel::Gauss13V, {src.buf, dst.buf}, &p,
               sizeof(p), gx, gy, u32(planes));
}

void rieszBiquad(WgpuRecorder& r, const WgpuMat& pd, WgpuMat& state, WgpuMat& iir, cv::Size size,
                 int outPlane, const double* b, const double* a) {
    const BiquadParams p{area(size), u32(outPlane), static_cast<float>(b[0]),
                         static_cast<float>(b[1]), static_cast<float>(b[2]),
                         static_cast<float>(a[1]), static_cast<float>(a[2]), 0.0f};
    r.dispatchElements(WgpuKernel::RieszBiquad, {pd.buf, state.buf, iir.buf}, &p, sizeof(p),
                       area(size));
}

void rieszChangeAmp(WgpuRecorder& r, const WgpuMat& iir, const WgpuMat& pd, WgpuMat& tmp,
                    cv::Size size) {
    const Size2Params p{area(size), 0, 0, 0};
    r.dispatchElements(WgpuKernel::RieszChangeAmp, {iir.buf, pd.buf, tmp.buf}, &p, sizeof(p),
                       area(size));
}

void rieszAmplify(WgpuRecorder& r, const WgpuMat& chg, const WgpuMat& pd, const WgpuMat& old,
                  WgpuMat& cur, cv::Size size, float alpha, float threshold) {
    const AmplifyParams p{area(size), 0, alpha, threshold};
    r.dispatchElements(WgpuKernel::RieszAmplify, {chg.buf, pd.buf, old.buf, cur.buf}, &p, sizeof(p),
                       area(size));
}

void rieszCollapseStep(WgpuRecorder& r, const WgpuMat& small, const WgpuMat& octaveSlab,
                       WgpuMat& out, cv::Size smallSize, cv::Size outSize) {
    const CollapseParams p{u32(outSize.width), u32(outSize.height), u32(smallSize.width),
                           u32(smallSize.height)};
    r.dispatch(WgpuKernel::RieszCollapseStep, {small.buf, octaveSlab.buf, out.buf}, &p, sizeof(p),
               WgpuRecorder::groups2d(outSize.width), WgpuRecorder::groups2d(outSize.height));
}

void rieszFinalizeYcc(WgpuRecorder& r, const WgpuMat& magY, const WgpuMat& cr, const WgpuMat& cb,
                      WgpuMat& dst8u, float scale, float offset) {
    assert(dst8u.depth == WgpuDepth::U8 && dst8u.channels == 3);
    const CountScaleParams p{u32(dst8u.elemCount()), 0, scale, offset};
    r.dispatchElements(WgpuKernel::RieszFinalizeYcc, {magY.buf, cr.buf, cb.buf, dst8u.buf}, &p,
                       sizeof(p), (dst8u.elemCount() + 3) / 4);
}

namespace {

struct WindowParams {
    std::uint32_t plen, cap, colOrW, head;
};
struct NormGainParams {
    std::uint32_t plen, w;
    float amp, p0;
};

} // namespace

void windowPush(WgpuRecorder& r, const WgpuMat& src, WgpuMat& window, int plen, int cap, int col) {
    const WindowParams p{u32(plen), u32(cap), u32(col), 0};
    r.dispatchElements(WgpuKernel::WindowPush, {src.buf, window.buf}, &p, sizeof(p),
                       static_cast<std::size_t>(plen));
}

void windowGemm(WgpuRecorder& r, const WgpuMat& window, const WgpuMat& G, WgpuMat& filtered,
                int plen, int cap, int w, int head) {
    const WindowParams p{u32(plen), u32(cap), u32(w), u32(head)};
    const std::uint32_t rows = WgpuRecorder::groups2d(plen);
    r.dispatch(WgpuKernel::WindowGemm, {window.buf, G.buf, filtered.buf}, &p, sizeof(p),
               WgpuRecorder::groups2d(w), std::min(rows, kMaxGroups),
               (rows + kMaxGroups - 1) / kMaxGroups);
}

void minmax(WgpuRecorder& r, const WgpuMat& src, std::size_t count, WgpuMat& partial,
            WgpuMat& pair) {
    const std::uint32_t groups = WgpuRecorder::groups1d(count);
    assert(partial.elemCount() >= static_cast<std::size_t>(groups) * 2);
    const Size2Params p1{u32(count), 0, 0, 0};
    r.dispatchElements(WgpuKernel::MinmaxPartial, {src.buf, partial.buf}, &p1, sizeof(p1), count);
    const Size2Params p2{groups, 0, 0, 0};
    r.dispatch(WgpuKernel::MinmaxFinal, {partial.buf, pair.buf}, &p2, sizeof(p2), 1);
}

void normalizeGainCol(WgpuRecorder& r, const WgpuMat& filtered, const WgpuMat& pair,
                      WgpuMat& outCol, int plen, int w, float amp) {
    const NormGainParams p{u32(plen), u32(w), amp, 0.0f};
    r.dispatchElements(WgpuKernel::NormalizeGainCol, {filtered.buf, pair.buf, outCol.buf}, &p,
                       sizeof(p), static_cast<std::size_t>(plen));
}

void pyrUpPlain(WgpuRecorder& r, const WgpuMat& src, WgpuMat& dst) {
    assert(dst.cols == src.cols * 2 && dst.rows == src.rows * 2);
    assert(src.channels == dst.channels);
    const SizeParams p{u32(src.cols), u32(src.rows), u32(dst.cols), u32(dst.rows),
                       u32(dst.channels), 0, 0, 0};
    r.dispatch(WgpuKernel::PyrUpPlain, {src.buf, dst.buf}, &p, sizeof(p),
               WgpuRecorder::groups2d(dst.cols), WgpuRecorder::groups2d(dst.rows));
}

void resizeBilinear(WgpuRecorder& r, const WgpuMat& src, WgpuMat& dst) {
    assert(src.channels == dst.channels);
    const SizeParams p{u32(src.cols), u32(src.rows), u32(dst.cols), u32(dst.rows),
                       u32(dst.channels), 0, 0, 0};
    r.dispatch(WgpuKernel::ResizeBilinear, {src.buf, dst.buf}, &p, sizeof(p),
               WgpuRecorder::groups2d(dst.cols), WgpuRecorder::groups2d(dst.rows));
}

void addF32(WgpuRecorder& r, const WgpuMat& a, const WgpuMat& b, WgpuMat& out) {
    assert(a.elemCount() == b.elemCount() && a.elemCount() == out.elemCount());
    const Size2Params p{u32(a.elemCount()), 0, 0, 0};
    r.dispatchElements(WgpuKernel::AddF32, {a.buf, b.buf, out.buf}, &p, sizeof(p), a.elemCount());
}

void packNormalize8u(WgpuRecorder& r, const WgpuMat& src, const WgpuMat& pair, WgpuMat& dst8u) {
    assert(src.elemCount() == dst8u.elemCount() && dst8u.depth == WgpuDepth::U8);
    const Size2Params p{u32(src.elemCount()), 0, 0, 0};
    r.dispatchElements(WgpuKernel::PackNormalize8u, {src.buf, pair.buf, dst8u.buf}, &p, sizeof(p),
                       (src.elemCount() + 3) / 4);
}

} // namespace wgpu_ops

void wgpuUpload(WgpuContext& ctx, const cv::Mat& src, WgpuMat& dst) {
    CV_Assert(src.isContinuous());
    CV_Assert(src.depth() == CV_32F || src.depth() == CV_8U);
    const WgpuDepth depth = src.depth() == CV_32F ? WgpuDepth::F32 : WgpuDepth::U8;
    if (dst.empty() || dst.rows != src.rows || dst.cols != src.cols ||
        dst.channels != src.channels() || dst.depth != depth) {
        dst = ctx.createMat(src.rows, src.cols, src.channels(), depth);
    }
    const std::size_t payload = src.total() * src.elemSize();
    if (payload % 4 == 0) {
        ctx.queue().WriteBuffer(dst.buf, 0, src.data, payload);
    } else {
        // WriteBuffer sizes must be multiples of 4.
        const std::size_t body = payload & ~std::size_t(3);
        if (body) ctx.queue().WriteBuffer(dst.buf, 0, src.data, body);
        std::uint32_t tail = 0;
        std::memcpy(&tail, src.data + body, payload - body);
        ctx.queue().WriteBuffer(dst.buf, body, &tail, 4);
    }
}

bool wgpuDownload(WgpuContext& ctx, const WgpuMat& src, cv::Mat& dst) {
    const int cvType = src.depth == WgpuDepth::F32 ? CV_32FC(src.channels) : CV_8UC(src.channels);
    dst.create(src.rows, src.cols, cvType);
    CV_Assert(dst.isContinuous());

    wgpu::BufferDescriptor sdesc = {};
    sdesc.size = src.byteSize();
    sdesc.usage = wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst;
    wgpu::Buffer staging = ctx.device().CreateBuffer(&sdesc);
    if (!staging) return false;

    wgpu::CommandEncoder enc = ctx.device().CreateCommandEncoder();
    enc.CopyBufferToBuffer(src.buf, 0, staging, 0, src.byteSize());
    wgpu::CommandBuffer commands = enc.Finish();
    ctx.queue().Submit(1, &commands);

    bool mapped = false;
    auto f = staging.MapAsync(wgpu::MapMode::Read, 0, src.byteSize(),
                              wgpu::CallbackMode::WaitAnyOnly,
                              [&mapped](wgpu::MapAsyncStatus status, wgpu::StringView) {
                                  mapped = (status == wgpu::MapAsyncStatus::Success);
                              });
    if (!ctx.wait(f) || !mapped) return false;
    const void* p = staging.GetConstMappedRange();
    if (!p) return false;
    std::memcpy(dst.data, p, dst.total() * dst.elemSize());
    staging.Unmap();
    return !ctx.broken();
}

} // namespace livim
