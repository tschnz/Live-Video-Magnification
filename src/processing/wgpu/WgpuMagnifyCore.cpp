#include "processing/wgpu/WgpuMagnifyCore.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

#include "processing/magnification/MagnifyCore.hpp"
#include "processing/magnification/TemporalFilter.hpp"
#include "processing/wgpu/WgpuOps.hpp"

namespace livim::wgpu_magcore {
namespace {

inline int half(int dim) { return (dim + 1) / 2; }

} // namespace

bool magnifyMotionWgpu(WgpuContext& ctx, const WgpuMat& in8u, const MagnificationParams& p,
                       int levels, WgpuMotionState& st, WgpuMat& out8u) {
    const int ch = in8u.channels;
    const bool color = ch >= 3;
    WgpuRecorder rec(ctx);

    WgpuMat work = ctx.createMat(in8u.rows, in8u.cols, ch);
    if (color) wgpu_ops::cvtBgr8ToYcc(rec, in8u, work, 1.0f / 255.0f);
    else wgpu_ops::cvt8uToF32(rec, in8u, work, 1.0f / 255.0f);

    std::vector<WgpuMat> gauss(levels + 1);
    gauss[0] = work;
    for (int L = 0; L < levels; ++L) {
        gauss[L + 1] = ctx.createMat(half(gauss[L].rows), half(gauss[L].cols), ch);
        wgpu_ops::pyrDown(rec, gauss[L], gauss[L + 1]);
    }
    std::vector<WgpuMat> pyr(levels + 1);
    for (int L = 0; L < levels; ++L) {
        pyr[L] = ctx.createMat(gauss[L].rows, gauss[L].cols, ch);
        wgpu_ops::pyrUpSub(rec, gauss[L + 1], gauss[L], pyr[L]);
    }
    pyr[levels] = gauss[levels];

    if (st.empty()) {
        st.lowpassHi.resize(levels + 1);
        st.lowpassLo.resize(levels + 1);
        for (int L = 0; L <= levels; ++L) {
            st.lowpassHi[L] = ctx.createMat(pyr[L].rows, pyr[L].cols, ch);
            st.lowpassLo[L] = ctx.createMat(pyr[L].rows, pyr[L].cols, ch);
            rec.copy(pyr[L], st.lowpassHi[L]);
            rec.copy(pyr[L], st.lowpassLo[L]);
        }
        rec.submit();
        return false;
    }

    const cv::Size workSize(work.cols, work.rows);
    std::vector<WgpuMat> motion(levels + 1);
    for (int L = 0; L <= levels; ++L) {
        motion[L] = ctx.createMat(pyr[L].rows, pyr[L].cols, ch);
        const float gain = static_cast<float>(magcore::motionLevelGain(p, L, levels, workSize));
        wgpu_ops::motionIirGain(rec, pyr[L], st.lowpassHi[L], st.lowpassLo[L], motion[L],
                                static_cast<float>(effectiveLowBlend(p.coLow)),
                                static_cast<float>(p.coHigh), gain);
    }

    WgpuMat cur = motion[levels];
    for (int L = levels - 1; L >= 0; --L) {
        WgpuMat next = ctx.createMat(motion[L].rows, motion[L].cols, ch);
        wgpu_ops::pyrUpAdd(rec, cur, motion[L], next);
        cur = next;
    }

    out8u = ctx.createMat(in8u.rows, in8u.cols, ch, WgpuDepth::U8);
    if (color) {
        wgpu_ops::motionFinalizeYcc(rec, work, cur, out8u,
                                    static_cast<float>(p.chromAttenuation), 255.0f, 0.0f);
    } else {
        wgpu_ops::addPackTo8u(rec, work, cur, out8u, 255.0f, 0.0f);
    }

    rec.submit();
    return true;
}

namespace {

const float* gauss13Weights() {
    static const std::vector<float> w = [] {
        cv::Mat k = cv::getGaussianKernel(13, 3.0, CV_32F);
        return std::vector<float>(k.begin<float>(), k.end<float>());
    }();
    return w.data();
}

bool coeffsBad(const std::vector<double>& a, const std::vector<double>& b) {
    if (a.empty() || b.empty()) return true;
    for (double v : a)
        if (!std::isfinite(v)) return true;
    for (double v : b)
        if (!std::isfinite(v)) return true;
    return false;
}

void buildRieszPyramid(WgpuRecorder& rec, WgpuRieszState& st, std::vector<WgpuMat>& slabs) {
    const int last = st.levels - 1;
    for (int i = 0; i < last; ++i) {
        wgpu_ops::rieszBandSplit(rec, st.octave[i], slabs[i], st.octave[i + 1], st.sizes[i]);
        wgpu_ops::rieszTransform(rec, slabs[i], st.sizes[i]);
    }
    // The last level is the lowpass residual; its Riesz planes are never read.
    const std::uint64_t planeBytes =
        static_cast<std::uint64_t>(st.sizes[last].area()) * sizeof(float);
    rec.copy(st.octave[last], slabs[last], planeBytes);
}

} // namespace

bool magnifyRieszWgpu(WgpuContext& ctx, const WgpuMat& in8u, const MagnificationParams& p,
                      int levels, WgpuRieszState& st, WgpuMat& out8u) {
    const bool color = in8u.channels == 3;
    const cv::Size frameSize(in8u.cols, in8u.rows);
    const double fps = p.framerate > 0.0 ? p.framerate : 30.0;
    auto design = [&fps](double freq, std::vector<double>& a, std::vector<double>& b) {
        butterworth(2, freq / (fps / 2.0), a, b);
    };

    WgpuRecorder rec(ctx);

    const bool degenerate = st.seeded && (coeffsBad(st.loA, st.loB) || coeffsBad(st.hiA, st.hiB));
    if (!st.seeded || st.levels != levels || st.sizes.empty() || st.sizes[0] != frameSize ||
        degenerate) {
        st.reset();
        st.levels = levels;
        st.sizes.resize(levels);
        st.sizes[0] = frameSize;
        for (int i = 1; i < levels; ++i)
            st.sizes[i] = {half(st.sizes[i - 1].width), half(st.sizes[i - 1].height)};

        st.cur.resize(levels);
        st.old.resize(levels);
        st.pd.resize(levels);
        st.iir.resize(levels);
        st.loState.resize(levels);
        st.hiState.resize(levels);
        st.octave.resize(levels);
        st.tmp.resize(levels);
        st.tmpScratch.resize(levels);
        st.collapse.resize(levels);
        for (int i = 0; i < levels; ++i) {
            // WebGPU zeroes new buffers, so the filter state starts at 0.
            const int h = st.sizes[i].height, w = st.sizes[i].width;
            st.cur[i] = ctx.createMat(h * 3, w, 1);
            st.old[i] = ctx.createMat(h * 3, w, 1);
            st.octave[i] = ctx.createMat(h, w, 1);
            if (i < levels - 1) {
                st.pd[i] = ctx.createMat(h * 4, w, 1);
                st.iir[i] = ctx.createMat(h * 4, w, 1);
                st.loState[i] = ctx.createMat(h * 6, w, 1);
                st.hiState[i] = ctx.createMat(h * 6, w, 1);
                st.tmp[i] = ctx.createMat(h * 2, w, 1);
                st.tmpScratch[i] = ctx.createMat(h * 2, w, 1);
                st.collapse[i] = ctx.createMat(h, w, 1);
            }
        }
        if (color) {
            st.cr = ctx.createMat(frameSize.height, frameSize.width, 1);
            st.cb = ctx.createMat(frameSize.height, frameSize.width, 1);
        }
        st.loFreq = p.coLow;
        st.hiFreq = p.coHigh;
        st.fps = fps;
        design(st.loFreq, st.loA, st.loB);
        design(st.hiFreq, st.hiA, st.hiB);

        if (color) wgpu_ops::cvtBgr8ToYccPlanar(rec, in8u, st.octave[0], st.cr, st.cb, 1.0f / 255.0f);
        else wgpu_ops::cvt8uToF32(rec, in8u, st.octave[0], 1.0f / 255.0f);
        buildRieszPyramid(rec, st, st.cur);
        for (int i = 0; i < levels; ++i) rec.copy(st.cur[i], st.old[i]);
        rec.submit();
        st.seeded = true;
        return false;
    }

    if (color) wgpu_ops::cvtBgr8ToYccPlanar(rec, in8u, st.octave[0], st.cr, st.cb, 1.0f / 255.0f);
    else wgpu_ops::cvt8uToF32(rec, in8u, st.octave[0], 1.0f / 255.0f);

    bool changed = false;
    if (st.loFreq != p.coLow || st.fps != fps) {
        st.loFreq = p.coLow;
        design(st.loFreq, st.loA, st.loB);
        changed = true;
    }
    if (st.hiFreq != p.coHigh || st.fps != fps) {
        st.hiFreq = p.coHigh;
        design(st.hiFreq, st.hiA, st.hiB);
        changed = true;
    }
    if (changed) {
        st.fps = fps;
        for (int i = 0; i < levels - 1; ++i) {
            rec.clear(st.loState[i]);
            rec.clear(st.hiState[i]);
        }
        buildRieszPyramid(rec, st, st.old);
    }

    buildRieszPyramid(rec, st, st.cur);
    const float* w13 = gauss13Weights();
    for (int i = 0; i < levels - 1; ++i) {
        wgpu_ops::rieszPhaseDiff(rec, st.cur[i], st.old[i], st.pd[i], st.sizes[i]);
        wgpu_ops::gauss13(rec, true, st.pd[i], st.tmpScratch[i], st.sizes[i], 1, 2, 0, w13);
        wgpu_ops::gauss13(rec, false, st.tmpScratch[i], st.pd[i], st.sizes[i], 1, 0, 3, w13);
        wgpu_ops::rieszBiquad(rec, st.pd[i], st.loState[i], st.iir[i], st.sizes[i], 0,
                              st.loB.data(), st.loA.data());
        wgpu_ops::rieszBiquad(rec, st.pd[i], st.hiState[i], st.iir[i], st.sizes[i], 2,
                              st.hiB.data(), st.hiA.data());
    }

    // The pyramid just built is the next frame's prior. The stale one receives the amplified lowpass.
    std::swap(st.cur, st.old);
    const float threshold = static_cast<float>(p.coWavelength * (CV_PI / 100.0));
    for (int i = levels - 2; i >= 0; --i) {
        wgpu_ops::rieszChangeAmp(rec, st.iir[i], st.pd[i], st.tmp[i], st.sizes[i]);
        wgpu_ops::gauss13(rec, true, st.tmp[i], st.tmpScratch[i], st.sizes[i], 2, 0, 0, w13);
        wgpu_ops::gauss13(rec, false, st.tmpScratch[i], st.tmp[i], st.sizes[i], 2, 0, 0, w13);
        wgpu_ops::rieszAmplify(rec, st.tmp[i], st.pd[i], st.old[i], st.cur[i], st.sizes[i],
                               static_cast<float>(p.amplification), threshold);
    }

    WgpuMat magnified;
    if (levels == 1) {
        magnified = ctx.createMat(frameSize.height, frameSize.width, 1);
        rec.copy(st.old[0], magnified, magnified.byteSize());
    } else {
        WgpuMat result = st.old[levels - 1];
        cv::Size resultSize = st.sizes[levels - 1];
        for (int i = levels - 2; i >= 0; --i) {
            wgpu_ops::rieszCollapseStep(rec, result, st.cur[i], st.collapse[i], resultSize,
                                        st.sizes[i]);
            result = st.collapse[i];
            resultSize = st.sizes[i];
        }
        magnified = result;
    }

    out8u = ctx.createMat(in8u.rows, in8u.cols, color ? 3 : 1, WgpuDepth::U8);
    if (color) {
        wgpu_ops::rieszFinalizeYcc(rec, magnified, st.cr, st.cb, out8u, 255.0f, 0.0f);
    } else {
        wgpu_ops::packF32To8u(rec, magnified, out8u, 255.0f, 0.0f);
    }

    rec.submit();
    return true;
}

bool magnifyColorWgpu(WgpuContext& ctx, const WgpuMat& in8u, const MagnificationParams& p,
                      int levels, WgpuColorState& st, WgpuMat& out8u) {
    const int ch = in8u.channels;
    const cv::Size frameSize(in8u.cols, in8u.rows);
    const int cap = optimalColorBufferSize(p.framerate);

    if (!st.seeded || st.levels != levels || st.frameSize != frameSize || st.ch != ch ||
        st.framerate != p.framerate || st.cap != cap) {
        st.reset();
        st.levels = levels;
        st.ch = ch;
        st.frameSize = frameSize;
        st.framerate = p.framerate;
        st.cap = cap;
        st.coLow = p.coLow;
        st.coHigh = p.coHigh;

        st.gauss.resize(levels);
        cv::Size s = frameSize;
        for (int i = 0; i < levels; ++i) {
            s = {half(s.width), half(s.height)};
            st.gauss[i] = ctx.createMat(s.height, s.width, ch);
        }
        st.smallSize = s;
        st.plen = s.area() * ch;

        st.input = ctx.createMat(frameSize.height, frameSize.width, ch);
        st.window = ctx.createMat(st.plen, cap, 1);
        st.filtered = ctx.createMat(st.plen, cap, 1);
        st.filteredCol = ctx.createMat(s.height, s.width, ch);
        st.up.resize(levels);
        cv::Size u = s;
        for (int i = 0; i < levels; ++i) {
            u = {u.width * 2, u.height * 2};
            st.up[i] = ctx.createMat(u.height, u.width, ch);
        }
        st.resized = ctx.createMat(frameSize.height, frameSize.width, ch);
        st.sum = ctx.createMat(frameSize.height, frameSize.width, ch);
        const std::size_t maxCount =
            std::max(st.sum.elemCount(), static_cast<std::size_t>(st.plen) * cap);
        st.mmPartial = ctx.createMat(static_cast<int>(WgpuRecorder::groups1d(maxCount)) * 2, 1, 1);
        st.mmPair = ctx.createMat(2, 1, 1);
        st.gByWidth.assign(static_cast<std::size_t>(cap) + 1, WgpuMat{});
        st.seeded = true;
    }

    // The cached operators depend on the cutoffs.
    if (st.coLow != p.coLow || st.coHigh != p.coHigh) {
        st.coLow = p.coLow;
        st.coHigh = p.coHigh;
        st.gByWidth.assign(static_cast<std::size_t>(st.cap) + 1, WgpuMat{});
    }

    WgpuRecorder rec(ctx);

    wgpu_ops::cvt8uToF32(rec, in8u, st.input, 1.0f);

    const WgpuMat* src = &st.input;
    for (int i = 0; i < levels; ++i) {
        wgpu_ops::pyrDown(rec, *src, st.gauss[i]);
        src = &st.gauss[i];
    }

    int col;
    if (st.count < st.cap) {
        col = st.count++;
    } else {
        col = st.head;
        st.head = (st.head + 1) % st.cap;
    }
    wgpu_ops::windowPush(rec, st.gauss[levels - 1], st.window, st.plen, st.cap, col);

    if (st.count < 2) {
        rec.submit();
        return false;
    }

    const int w = st.count;
    WgpuMat& G = st.gByWidth[static_cast<std::size_t>(w)];
    if (G.empty()) {
        const cv::Mat op = buildIdealBandpassOperator(w, p.coLow, p.coHigh, p.framerate);
        wgpuUpload(ctx, op, G);
    }
    wgpu_ops::windowGemm(rec, st.window, G, st.filtered, st.plen, st.cap, w, st.head);
    wgpu_ops::minmax(rec, st.filtered, static_cast<std::size_t>(st.plen) * w, st.mmPartial,
                     st.mmPair);
    wgpu_ops::normalizeGainCol(rec, st.filtered, st.mmPair, st.filteredCol, st.plen, w,
                               static_cast<float>(p.amplification));

    const WgpuMat* cur = &st.filteredCol;
    for (int i = 0; i < levels; ++i) {
        wgpu_ops::pyrUpPlain(rec, *cur, st.up[i]);
        cur = &st.up[i];
    }
    wgpu_ops::resizeBilinear(rec, *cur, st.resized);

    wgpu_ops::addF32(rec, st.input, st.resized, st.sum);
    wgpu_ops::minmax(rec, st.sum, st.sum.elemCount(), st.mmPartial, st.mmPair);
    out8u = ctx.createMat(frameSize.height, frameSize.width, ch, WgpuDepth::U8);
    wgpu_ops::packNormalize8u(rec, st.sum, st.mmPair, out8u);

    rec.submit();
    return true;
}

} // namespace livim::wgpu_magcore
