#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "core/GpuSupport.hpp"
#include "processing/magnification/RieszPyramid.hpp"
#include "processing/magnification/SpatialFilter.hpp"
#include "processing/magnification/TemporalFilter.hpp"
#include "processing/wgpu/WgpuContext.hpp"
#include "processing/wgpu/WgpuOps.hpp"

using namespace livim;

namespace {
int g_checks = 0;
bool g_ok = true;

void check(bool pass, const char* name, const char* detail) {
    ++g_checks;
    std::printf("  %s: %s -> %s\n", name, detail, pass ? "ok" : "FAIL");
    if (!pass) g_ok = false;
}

double maxAbsDiff(const cv::Mat& a, const cv::Mat& b) {
    if (a.size() != b.size() || a.type() != b.type()) return 1e30;
    cv::Mat diff;
    cv::absdiff(a.reshape(1), b.reshape(1), diff);
    double mx = 0.0;
    cv::minMaxLoc(diff, nullptr, &mx);
    return mx;
}

cv::Mat randomF32(int rows, int cols, int ch, cv::RNG& rng, float lo = 0.0f, float hi = 1.0f) {
    cv::Mat m(rows, cols, CV_32FC(ch));
    rng.fill(m, cv::RNG::UNIFORM, lo, hi);
    return m;
}

template <class RecordFn>
cv::Mat runOp(WgpuContext& ctx, RecordFn&& record) {
    WgpuRecorder rec(ctx);
    WgpuMat out = record(rec);
    rec.submit();
    cv::Mat host;
    if (!wgpuDownload(ctx, out, host)) return cv::Mat();
    return host;
}

void testPyrDown(WgpuContext& ctx, const cv::Mat& src, const char* label) {
    cv::Mat ref;
    cv::pyrDown(src, ref);

    WgpuMat gsrc;
    wgpuUpload(ctx, src, gsrc);
    cv::Mat got = runOp(ctx, [&](WgpuRecorder& r) {
        WgpuMat dst = ctx.createMat((src.rows + 1) / 2, (src.cols + 1) / 2, src.channels());
        wgpu_ops::pyrDown(r, gsrc, dst);
        return dst;
    });
    const double d = maxAbsDiff(ref, got);
    char detail[128];
    std::snprintf(detail, sizeof(detail), "%s maxAbsDiff=%.3g", label, d);
    check(d < 1e-5, "pyrDown", detail);
}

void testPyrUpSub(WgpuContext& ctx, const cv::Mat& cur, const char* label) {
    cv::Mat down, up, ref;
    cv::pyrDown(cur, down);
    cv::pyrUp(down, up, cur.size());
    cv::subtract(cur, up, ref);

    WgpuMat gdown, gcur;
    wgpuUpload(ctx, down, gdown);
    wgpuUpload(ctx, cur, gcur);
    cv::Mat got = runOp(ctx, [&](WgpuRecorder& r) {
        WgpuMat band = ctx.createMat(cur.rows, cur.cols, cur.channels());
        wgpu_ops::pyrUpSub(r, gdown, gcur, band);
        return band;
    });
    const double d = maxAbsDiff(ref, got);
    char detail[128];
    std::snprintf(detail, sizeof(detail), "%s maxAbsDiff=%.3g", label, d);
    check(d < 1e-5, "pyrUpSub", detail);
}

void testPyrUpAdd(WgpuContext& ctx, const cv::Mat& small, const cv::Mat& band, const char* label) {
    cv::Mat up, ref;
    cv::pyrUp(small, up, band.size());
    cv::add(up, band, ref);

    WgpuMat gsmall, gband;
    wgpuUpload(ctx, small, gsmall);
    wgpuUpload(ctx, band, gband);
    cv::Mat got = runOp(ctx, [&](WgpuRecorder& r) {
        WgpuMat out = ctx.createMat(band.rows, band.cols, band.channels());
        wgpu_ops::pyrUpAdd(r, gsmall, gband, out);
        return out;
    });
    const double d = maxAbsDiff(ref, got);
    char detail[128];
    std::snprintf(detail, sizeof(detail), "%s maxAbsDiff=%.3g", label, d);
    check(d < 1e-5, "pyrUpAdd", detail);
}

void testMotionIirGain(WgpuContext& ctx, cv::RNG& rng) {
    const int rows = 37, cols = 53;
    cv::Mat hiRef = randomF32(rows, cols, 1, rng);
    cv::Mat loRef = hiRef.clone();
    const double coLow = 0.20, coHigh = 0.40, gain = 13.5;

    WgpuMat ghi, glo;
    wgpuUpload(ctx, hiRef, ghi);
    wgpuUpload(ctx, loRef, glo);

    cv::Mat motionRef, gotMotion;
    for (int frame = 0; frame < 4; ++frame) {
        cv::Mat src = randomF32(rows, cols, 1, rng);
        iirFilter(src, motionRef, hiRef, loRef, coLow, coHigh);
        motionRef.convertTo(motionRef, -1, gain);

        WgpuMat gsrc;
        wgpuUpload(ctx, src, gsrc);
        gotMotion = runOp(ctx, [&](WgpuRecorder& r) {
            WgpuMat motion = ctx.createMat(rows, cols, 1);
            wgpu_ops::motionIirGain(r, gsrc, ghi, glo, motion, static_cast<float>(coLow),
                                    static_cast<float>(coHigh), static_cast<float>(gain));
            return motion;
        });
    }
    check(maxAbsDiff(motionRef, gotMotion) < 1e-4, "motionIirGain",
          "4-frame IIR chain matches iirFilter+gain");

    cv::Mat gotHi, gotLo;
    check(wgpuDownload(ctx, ghi, gotHi) && maxAbsDiff(hiRef, gotHi) < 1e-4, "motionIirGain",
          "lowpassHi state matches after 4 frames");
    check(wgpuDownload(ctx, glo, gotLo) && maxAbsDiff(loRef, gotLo) < 1e-4, "motionIirGain",
          "lowpassLo state matches after 4 frames");
}

void testCvtAndPack(WgpuContext& ctx, cv::RNG& rng) {
    const int rows = 41, cols = 31;
    cv::Mat src8(rows, cols, CV_8UC1);
    rng.fill(src8, cv::RNG::UNIFORM, 0, 256);

    WgpuMat g8;
    wgpuUpload(ctx, src8, g8);
    cv::Mat gotF = runOp(ctx, [&](WgpuRecorder& r) {
        WgpuMat f = ctx.createMat(rows, cols, 1);
        wgpu_ops::cvt8uToF32(r, g8, f, 1.0f / 255.0f);
        return f;
    });
    cv::Mat refF;
    src8.convertTo(refF, CV_32FC1, 1.0 / 255.0);
    check(maxAbsDiff(refF, gotF) < 1e-7, "cvt8uToF32", "matches convertTo(1/255) exactly");

    cv::Mat srcF = randomF32(rows, cols, 1, rng, -0.2f, 1.2f);
    cv::Mat ref8;
    srcF.convertTo(ref8, CV_8UC1, 255.0);
    WgpuMat gf;
    wgpuUpload(ctx, srcF, gf);
    cv::Mat got8 = runOp(ctx, [&](WgpuRecorder& r) {
        WgpuMat d8 = ctx.createMat(rows, cols, 1, WgpuDepth::U8);
        wgpu_ops::packF32To8u(r, gf, d8, 255.0f, 0.0f);
        return d8;
    });
    cv::Mat diff;
    cv::absdiff(ref8, got8, diff);
    double mx = 0.0;
    cv::minMaxLoc(diff, nullptr, &mx);
    check(mx <= 1.0, "packF32To8u", "matches convertTo(CV_8U,255) within 1 LSB");

    cv::Mat a = randomF32(rows, cols, 1, rng), b = randomF32(rows, cols, 1, rng, -0.5f, 0.5f);
    cv::Mat sum, refAP;
    cv::add(a, b, sum);
    sum.convertTo(refAP, CV_8UC1, 255.0);
    WgpuMat ga, gb;
    wgpuUpload(ctx, a, ga);
    wgpuUpload(ctx, b, gb);
    cv::Mat gotAP = runOp(ctx, [&](WgpuRecorder& r) {
        WgpuMat d8 = ctx.createMat(rows, cols, 1, WgpuDepth::U8);
        wgpu_ops::addPackTo8u(r, ga, gb, d8, 255.0f, 0.0f);
        return d8;
    });
    cv::absdiff(refAP, gotAP, diff);
    cv::minMaxLoc(diff, nullptr, &mx);
    check(mx <= 1.0, "addPackTo8u", "matches add+convertTo within 1 LSB");
}

void testYccKernels(WgpuContext& ctx, cv::RNG& rng) {
    const int rows = 29, cols = 43;
    cv::Mat bgr(rows, cols, CV_8UC3);
    rng.fill(bgr, cv::RNG::UNIFORM, 0, 256);

    cv::Mat refYcc;
    bgr.convertTo(refYcc, CV_32FC3, 1.0 / 255.0);
    cv::cvtColor(refYcc, refYcc, cv::COLOR_BGR2YCrCb);

    WgpuMat g8;
    wgpuUpload(ctx, bgr, g8);
    cv::Mat gotYcc = runOp(ctx, [&](WgpuRecorder& r) {
        WgpuMat ycc = ctx.createMat(rows, cols, 3);
        wgpu_ops::cvtBgr8ToYcc(r, g8, ycc, 1.0f / 255.0f);
        return ycc;
    });
    char detail[128];
    std::snprintf(detail, sizeof(detail), "matches convertTo+BGR2YCrCb (maxAbsDiff=%.3g)",
                  maxAbsDiff(refYcc, gotYcc));
    check(maxAbsDiff(refYcc, gotYcc) < 1e-5, "cvtBgr8ToYcc", detail);

    const double atten = 0.35;
    cv::Mat work = randomF32(rows, cols, 3, rng, -0.1f, 1.1f);
    cv::Mat motion = randomF32(rows, cols, 3, rng, -0.4f, 0.4f);

    cv::Mat m;
    cv::multiply(motion, cv::Scalar(1.0, atten, atten), m);
    cv::Mat sum, ref8;
    cv::add(work, m, sum);
    cv::cvtColor(sum, sum, cv::COLOR_YCrCb2BGR);
    sum.convertTo(ref8, CV_8UC3, 255.0);

    WgpuMat gwork, gmotion;
    wgpuUpload(ctx, work, gwork);
    wgpuUpload(ctx, motion, gmotion);
    cv::Mat got8 = runOp(ctx, [&](WgpuRecorder& r) {
        WgpuMat d8 = ctx.createMat(rows, cols, 3, WgpuDepth::U8);
        wgpu_ops::motionFinalizeYcc(r, gwork, gmotion, d8, static_cast<float>(atten), 255.0f, 0.0f);
        return d8;
    });
    cv::Mat diff;
    cv::absdiff(ref8.reshape(1), got8.reshape(1), diff);
    double mx = 0.0;
    cv::minMaxLoc(diff, nullptr, &mx);
    std::snprintf(detail, sizeof(detail), "matches atten+add+YCrCb2BGR+pack within 1 LSB (max=%g)", mx);
    check(mx <= 1.0, "motionFinalizeYcc", detail);
}

WgpuMat uploadSlab(WgpuContext& ctx, const std::vector<cv::Mat>& planes) {
    cv::Mat tall;
    cv::vconcat(planes, tall);
    WgpuMat slab;
    wgpuUpload(ctx, tall, slab);
    return slab;
}

cv::Mat downloadPlane(WgpuContext& ctx, const WgpuMat& slab, int planes, int p) {
    cv::Mat tall;
    if (!wgpuDownload(ctx, slab, tall)) return cv::Mat();
    const int h = tall.rows / planes;
    return tall.rowRange(p * h, (p + 1) * h).clone();
}

const float* gauss13W() {
    static const std::vector<float> w = [] {
        cv::Mat k = cv::getGaussianKernel(13, 3.0, CV_32F);
        return std::vector<float>(k.begin<float>(), k.end<float>());
    }();
    return w.data();
}

void testRieszBuild(WgpuContext& ctx, cv::RNG& rng) {
    const int levels = 3;
    cv::Mat frame = randomF32(48, 64, 1, rng);
    RieszPyramid rp;
    rp.init(frame, levels);
    rp.buildPyramid(frame);

    std::vector<cv::Size> sizes(levels);
    sizes[0] = frame.size();
    for (int i = 1; i < levels; ++i)
        sizes[i] = {(sizes[i - 1].width + 1) / 2, (sizes[i - 1].height + 1) / 2};

    std::vector<WgpuMat> slabs(levels), oct(levels);
    WgpuRecorder rec(ctx);
    wgpuUpload(ctx, frame, oct[0]);
    for (int i = 0; i < levels; ++i) {
        slabs[i] = ctx.createMat(sizes[i].height * 3, sizes[i].width, 1);
        if (i + 1 < levels) oct[i + 1] = ctx.createMat(sizes[i + 1].height, sizes[i + 1].width, 1);
    }
    for (int i = 0; i < levels - 1; ++i) {
        wgpu_ops::rieszBandSplit(rec, oct[i], slabs[i], oct[i + 1], sizes[i]);
        wgpu_ops::rieszTransform(rec, slabs[i], sizes[i]);
    }
    rec.copy(oct[levels - 1], slabs[levels - 1],
             static_cast<std::uint64_t>(sizes[levels - 1].area()) * 4);
    rec.submit();

    double worst = 0.0;
    for (int i = 0; i < levels; ++i) {
        worst = std::max(worst, maxAbsDiff(rp.pyrLevels[i].itsLowpass, downloadPlane(ctx, slabs[i], 3, 0)));
        if (i < levels - 1) {
            worst = std::max(worst, maxAbsDiff(real(rp.pyrLevels[i].itsRiesz), downloadPlane(ctx, slabs[i], 3, 1)));
            worst = std::max(worst, maxAbsDiff(imag(rp.pyrLevels[i].itsRiesz), downloadPlane(ctx, slabs[i], 3, 2)));
        }
    }
    char detail[128];
    std::snprintf(detail, sizeof(detail), "3-level build matches RieszPyramid (maxAbsDiff=%.3g)", worst);
    check(worst < 1e-5, "rieszBuild", detail);
}

void testRieszPhaseDiff(WgpuContext& ctx, cv::RNG& rng) {
    const int rows = 37, cols = 53;
    RieszPyramidLevel cur, prior;
    cur.itsLowpass = randomF32(rows, cols, 1, rng);
    real(cur.itsRiesz) = randomF32(rows, cols, 1, rng, -0.5f, 0.5f);
    imag(cur.itsRiesz) = randomF32(rows, cols, 1, rng, -0.5f, 0.5f);
    prior.itsLowpass = randomF32(rows, cols, 1, rng);
    real(prior.itsRiesz) = randomF32(rows, cols, 1, rng, -0.5f, 0.5f);
    imag(prior.itsRiesz) = randomF32(rows, cols, 1, rng, -0.5f, 0.5f);

    RieszPyramidLevel ref = cur;
    ref.computePhaseDifferenceAndAmplitude(prior);

    WgpuMat gcur = uploadSlab(ctx, {cur.itsLowpass, real(cur.itsRiesz), imag(cur.itsRiesz)});
    WgpuMat gprior = uploadSlab(ctx, {prior.itsLowpass, real(prior.itsRiesz), imag(prior.itsRiesz)});
    WgpuMat pd = ctx.createMat(rows * 4, cols, 1);
    WgpuMat scratch = ctx.createMat(rows * 2, cols, 1);
    WgpuRecorder rec(ctx);
    wgpu_ops::rieszPhaseDiff(rec, gcur, gprior, pd, {cols, rows});
    wgpu_ops::gauss13(rec, true, pd, scratch, {cols, rows}, 1, 2, 0, gauss13W());
    wgpu_ops::gauss13(rec, false, scratch, pd, {cols, rows}, 1, 0, 3, gauss13W());
    rec.submit();

    const double dC = maxAbsDiff(cos(ref.itsPhaseDiff), downloadPlane(ctx, pd, 4, 0));
    const double dS = maxAbsDiff(sin(ref.itsPhaseDiff), downloadPlane(ctx, pd, 4, 1));
    const double dA = maxAbsDiff(ref.itsAmplitude, downloadPlane(ctx, pd, 4, 2));
    const double dB = maxAbsDiff(ref.itsAmplitudeBlurred, downloadPlane(ctx, pd, 4, 3));
    char detail[160];
    std::snprintf(detail, sizeof(detail), "pd=(%.3g, %.3g) amp=%.3g blurred=%.3g", dC, dS, dA, dB);
    check(dC < 1e-3 && dS < 1e-3 && dA < 1e-5 && dB < 1e-5, "rieszPhaseDiff", detail);
}

void testRieszBiquad(WgpuContext& ctx, cv::RNG& rng) {
    const int rows = 31, cols = 27;
    RieszTemporalFilter filt(1.2, 30.0, {{rows, cols}});

    WgpuMat pd = ctx.createMat(rows * 4, cols, 1);
    WgpuMat state = ctx.createMat(rows * 6, cols, 1);
    WgpuMat iir = ctx.createMat(rows * 4, cols, 1);

    CompExpMat refOut;
    cv::Mat gotC, gotS;
    for (int frame = 0; frame < 4; ++frame) {
        CompExpMat pdiff{randomF32(rows, cols, 1, rng, -0.3f, 0.3f),
                         randomF32(rows, cols, 1, rng, -0.3f, 0.3f)};
        filt.IIRTemporalFilter(refOut, pdiff, 0);

        cv::Mat zero = cv::Mat::zeros(rows, cols, CV_32FC1);
        WgpuMat pdIn = uploadSlab(ctx, {cos(pdiff), sin(pdiff), zero, zero});
        WgpuRecorder rec(ctx);
        rec.copy(pdIn, pd);
        wgpu_ops::rieszBiquad(rec, pd, state, iir, {cols, rows}, 0, filt.itsB.data(),
                              filt.itsA.data());
        rec.submit();
        gotC = downloadPlane(ctx, iir, 4, 0);
        gotS = downloadPlane(ctx, iir, 4, 1);
    }
    const double dC = maxAbsDiff(cos(refOut), gotC);
    const double dS = maxAbsDiff(sin(refOut), gotS);
    char detail[128];
    std::snprintf(detail, sizeof(detail), "4-frame chain matches IIRTemporalFilter (%.3g, %.3g)", dC, dS);
    check(dC < 1e-4 && dS < 1e-4, "rieszBiquad", detail);
}

void testRieszAmplify(WgpuContext& ctx, cv::RNG& rng) {
    const int rows = 41, cols = 33;
    const double alpha = 25.0, threshold = 1.2;
    RieszPyramidLevel lvl;
    lvl.itsLowpass = randomF32(rows, cols, 1, rng);
    real(lvl.itsRiesz) = randomF32(rows, cols, 1, rng, -0.5f, 0.5f);
    imag(lvl.itsRiesz) = randomF32(rows, cols, 1, rng, -0.5f, 0.5f);
    lvl.itsAmplitude = randomF32(rows, cols, 1, rng, 0.0f, 1.0f);
    lvl.itsAmplitudeBlurred = randomF32(rows, cols, 1, rng, 0.001f, 1.0f);
    cos(lvl.itsHighpassIIR) = randomF32(rows, cols, 1, rng, -0.4f, 0.4f);
    sin(lvl.itsHighpassIIR) = randomF32(rows, cols, 1, rng, -0.4f, 0.4f);
    cos(lvl.itsLowpassIIR) = randomF32(rows, cols, 1, rng, -0.4f, 0.4f);
    sin(lvl.itsLowpassIIR) = randomF32(rows, cols, 1, rng, -0.4f, 0.4f);

    cv::Mat zero = cv::Mat::zeros(rows, cols, CV_32FC1);
    WgpuMat iir = uploadSlab(
        ctx, {cos(lvl.itsLowpassIIR), sin(lvl.itsLowpassIIR), cos(lvl.itsHighpassIIR), sin(lvl.itsHighpassIIR)});
    WgpuMat pd = uploadSlab(ctx, {zero, zero, lvl.itsAmplitude, lvl.itsAmplitudeBlurred});
    WgpuMat old = uploadSlab(ctx, {lvl.itsLowpass, real(lvl.itsRiesz), imag(lvl.itsRiesz)});
    WgpuMat cur = ctx.createMat(rows * 3, cols, 1);
    WgpuMat tmp = ctx.createMat(rows * 2, cols, 1);
    WgpuMat scratch = ctx.createMat(rows * 2, cols, 1);

    RieszPyramidLevel ref = lvl; // shallow copy, and amplify() writes in place
    ref.itsLowpass = lvl.itsLowpass.clone();
    cos(ref.itsHighpassIIR) = cos(lvl.itsHighpassIIR).clone();
    sin(ref.itsHighpassIIR) = sin(lvl.itsHighpassIIR).clone();
    cos(ref.itsLowpassIIR) = cos(lvl.itsLowpassIIR).clone();
    sin(ref.itsLowpassIIR) = sin(lvl.itsLowpassIIR).clone();
    ref.amplify(alpha, threshold);

    WgpuRecorder rec(ctx);
    wgpu_ops::rieszChangeAmp(rec, iir, pd, tmp, {cols, rows});
    wgpu_ops::gauss13(rec, true, tmp, scratch, {cols, rows}, 2, 0, 0, gauss13W());
    wgpu_ops::gauss13(rec, false, scratch, tmp, {cols, rows}, 2, 0, 0, gauss13W());
    wgpu_ops::rieszAmplify(rec, tmp, pd, old, cur, {cols, rows}, static_cast<float>(alpha),
                           static_cast<float>(threshold));
    rec.submit();

    const double d = maxAbsDiff(ref.itsLowpass, downloadPlane(ctx, cur, 3, 0));
    char detail[128];
    std::snprintf(detail, sizeof(detail), "amplified lowpass matches amplify() (maxAbsDiff=%.3g)", d);
    check(d < 1e-4, "rieszAmplify", detail);
}

void testRieszCollapse(WgpuContext& ctx, cv::RNG& rng) {
    const int levels = 3;
    cv::Mat frame = randomF32(45, 61, 1, rng);
    RieszPyramid rp;
    rp.init(frame, levels);
    std::vector<cv::Mat> lows(levels);
    std::vector<cv::Size> sizes(levels);
    for (int i = 0; i < levels; ++i) {
        sizes[i] = rp.pyrLevels[i].itsLowpass.size();
        lows[i] = randomF32(sizes[i].height, sizes[i].width, 1, rng, -0.5f, 1.5f);
        lows[i].copyTo(rp.pyrLevels[i].itsLowpass);
    }
    cv::Mat ref = rp.collapsePyramid();

    WgpuRecorder rec(ctx);
    std::vector<WgpuMat> slabs(levels), outs(levels);
    for (int i = 0; i < levels; ++i) {
        cv::Mat zero = cv::Mat::zeros(sizes[i], CV_32FC1);
        slabs[i] = uploadSlab(ctx, {lows[i], zero, zero});
        outs[i] = ctx.createMat(sizes[i].height, sizes[i].width, 1);
    }
    WgpuMat result = slabs[levels - 1];
    cv::Size rs = sizes[levels - 1];
    for (int i = levels - 2; i >= 0; --i) {
        wgpu_ops::rieszCollapseStep(rec, result, slabs[i], outs[i], rs, sizes[i]);
        result = outs[i];
        rs = sizes[i];
    }
    rec.submit();
    cv::Mat got;
    wgpuDownload(ctx, result, got);
    const double d = maxAbsDiff(ref, got);
    char detail[128];
    std::snprintf(detail, sizeof(detail), "3-level collapse matches collapsePyramid (maxAbsDiff=%.3g)", d);
    check(d < 1e-5, "rieszCollapse", detail);
}

void testRieszCvtAndFinalize(WgpuContext& ctx, cv::RNG& rng) {
    const int rows = 29, cols = 43;
    cv::Mat bgr(rows, cols, CV_8UC3);
    rng.fill(bgr, cv::RNG::UNIFORM, 0, 256);

    cv::Mat ycc;
    bgr.convertTo(ycc, CV_32FC3, 1.0 / 255.0);
    cv::cvtColor(ycc, ycc, cv::COLOR_BGR2YCrCb);
    std::vector<cv::Mat> refPlanes;
    cv::split(ycc, refPlanes);

    WgpuMat g8;
    wgpuUpload(ctx, bgr, g8);
    WgpuMat y = ctx.createMat(rows, cols, 1), cr = ctx.createMat(rows, cols, 1),
            cb = ctx.createMat(rows, cols, 1);
    {
        WgpuRecorder rec(ctx);
        wgpu_ops::cvtBgr8ToYccPlanar(rec, g8, y, cr, cb, 1.0f / 255.0f);
        rec.submit();
    }
    cv::Mat gy, gcr, gcb;
    wgpuDownload(ctx, y, gy);
    wgpuDownload(ctx, cr, gcr);
    wgpuDownload(ctx, cb, gcb);
    const double dP = std::max({maxAbsDiff(refPlanes[0], gy), maxAbsDiff(refPlanes[1], gcr),
                                maxAbsDiff(refPlanes[2], gcb)});
    char detail[128];
    std::snprintf(detail, sizeof(detail), "planar YCC matches convertTo+cvtColor+split (%.3g)", dP);
    check(dP < 1e-5, "cvtBgr8ToYccPlanar", detail);

    cv::Mat magY = randomF32(rows, cols, 1, rng, -0.1f, 1.1f);
    std::vector<cv::Mat> merged = {magY, refPlanes[1], refPlanes[2]};
    cv::Mat m3, ref8;
    cv::merge(merged, m3);
    cv::cvtColor(m3, m3, cv::COLOR_YCrCb2BGR);
    m3.convertTo(ref8, CV_8UC3, 255.0, 1.0 / 255.0);

    WgpuMat gmag;
    wgpuUpload(ctx, magY, gmag);
    WgpuMat out8 = ctx.createMat(rows, cols, 3, WgpuDepth::U8);
    {
        WgpuRecorder rec(ctx);
        wgpu_ops::rieszFinalizeYcc(rec, gmag, cr, cb, out8, 255.0f, 1.0f / 255.0f);
        rec.submit();
    }
    cv::Mat got8;
    wgpuDownload(ctx, out8, got8);
    cv::Mat diff;
    cv::absdiff(ref8.reshape(1), got8.reshape(1), diff);
    double mx = 0.0;
    cv::minMaxLoc(diff, nullptr, &mx);
    std::snprintf(detail, sizeof(detail), "matches merge+YCrCb2BGR+pack within 1 LSB (max=%g)", mx);
    check(mx <= 1.0, "rieszFinalizeYcc", detail);
}

void testColorBandpass(WgpuContext& ctx, cv::RNG& rng) {
    const int rows = 12, cols = 9, ch = 3;
    const double fps = 8.0; // a 16-frame window
    const int cap = optimalColorBufferSize(fps);
    const double coLow = 0.5, coHigh = 2.0, amp = 3.0;
    const int plen = rows * cols * ch;

    WgpuMat window = ctx.createMat(plen, cap, 1);
    WgpuMat filtered = ctx.createMat(plen, cap, 1);
    WgpuMat outCol = ctx.createMat(rows, cols, ch);
    WgpuMat partial = ctx.createMat(static_cast<int>(WgpuRecorder::groups1d(
                                        static_cast<std::size_t>(plen) * cap)) * 2, 1, 1);
    WgpuMat pair = ctx.createMat(2, 1, 1);
    std::vector<WgpuMat> gByWidth(cap + 1);

    cv::Mat cpuWindow;
    int count = 0, head = 0;
    double worst = 0.0;
    for (int frame = 0; frame < cap + 6; ++frame) {
        cv::Mat smallest = randomF32(rows, cols, ch, rng, 0.0f, 255.0f);
        img2tempMat(smallest, cpuWindow, cap);

        int col;
        if (count < cap) col = count++;
        else { col = head; head = (head + 1) % cap; }
        WgpuMat gsm;
        wgpuUpload(ctx, smallest, gsm);
        WgpuRecorder rec(ctx);
        wgpu_ops::windowPush(rec, gsm, window, plen, cap, col);
        if (count < 2) { rec.submit(); continue; }

        const int w = count;
        if (gByWidth[w].empty()) {
            const cv::Mat op = buildIdealBandpassOperator(w, coLow, coHigh, fps);
            wgpuUpload(ctx, op, gByWidth[w]);
        }
        wgpu_ops::windowGemm(rec, window, gByWidth[w], filtered, plen, cap, w, head);
        wgpu_ops::minmax(rec, filtered, static_cast<std::size_t>(plen) * w, partial, pair);
        wgpu_ops::normalizeGainCol(rec, filtered, pair, outCol, plen, w, static_cast<float>(amp));
        rec.submit();

        cv::Mat refFilt, refCol;
        idealFilter(cpuWindow, refFilt, coLow, coHigh, fps);
        refFilt.convertTo(refFilt, -1, amp);
        tempMat2img(refFilt, refFilt.cols - 1, {cols, rows}, refCol);
        cv::Mat got;
        wgpuDownload(ctx, outCol, got);
        worst = std::max(worst, maxAbsDiff(refCol, got.reshape(ch)));
    }
    char detail[128];
    std::snprintf(detail, sizeof(detail),
                  "ring+gemm+normalize matches idealFilter chain over %d frames (maxAbsDiff=%.3g)",
                  cap + 6, worst);
    check(worst < 1e-4, "colorBandpass", detail);
}

void testPyrUpPlainAndResize(WgpuContext& ctx, cv::RNG& rng) {
    for (int chn : {1, 3}) {
        cv::Mat src = randomF32(27, 33, chn, rng);
        cv::Mat ref;
        cv::pyrUp(src, ref);
        WgpuMat gsrc;
        wgpuUpload(ctx, src, gsrc);
        cv::Mat got = runOp(ctx, [&](WgpuRecorder& r) {
            WgpuMat dst = ctx.createMat(src.rows * 2, src.cols * 2, chn);
            wgpu_ops::pyrUpPlain(r, gsrc, dst);
            return dst;
        });
        char detail[96];
        std::snprintf(detail, sizeof(detail), "c%d matches cv::pyrUp (maxAbsDiff=%.3g)", chn,
                      maxAbsDiff(ref, got));
        check(maxAbsDiff(ref, got) < 1e-5, "pyrUpPlain", detail);
    }

    for (const cv::Size dstSz : {cv::Size{75, 59}, cv::Size{29, 37}}) {
        cv::Mat src = randomF32(37, 29, 3, rng);
        cv::Mat ref;
        cv::resize(src, ref, dstSz, 0, 0, cv::INTER_LINEAR);
        WgpuMat gsrc;
        wgpuUpload(ctx, src, gsrc);
        cv::Mat got = runOp(ctx, [&](WgpuRecorder& r) {
            WgpuMat dst = ctx.createMat(dstSz.height, dstSz.width, 3);
            wgpu_ops::resizeBilinear(r, gsrc, dst);
            return dst;
        });
        char detail[96];
        std::snprintf(detail, sizeof(detail), "%dx%d matches INTER_LINEAR (maxAbsDiff=%.3g)",
                      dstSz.width, dstSz.height, maxAbsDiff(ref, got));
        check(maxAbsDiff(ref, got) < 1e-4, "resizeBilinear", detail);
    }
}

void testAddPackNormalize(WgpuContext& ctx, cv::RNG& rng) {
    const int rows = 43, cols = 37;
    cv::Mat a = randomF32(rows, cols, 3, rng, 0.0f, 255.0f);
    cv::Mat b = randomF32(rows, cols, 3, rng, -80.0f, 80.0f);
    cv::Mat sum, ref8;
    cv::add(a, b, sum);
    double mn = 0.0, mx = 0.0;
    cv::minMaxLoc(sum.reshape(1), &mn, &mx);
    const double range = mx - mn;
    const double scale = range > 1e-6 ? 255.0 / range : 1.0;
    const double offset = range > 1e-6 ? -mn * 255.0 / range : 0.0;
    sum.convertTo(ref8, CV_8UC3, scale, offset);

    WgpuMat ga, gb, gsum = ctx.createMat(rows, cols, 3);
    wgpuUpload(ctx, a, ga);
    wgpuUpload(ctx, b, gb);
    WgpuMat partial = ctx.createMat(static_cast<int>(WgpuRecorder::groups1d(gsum.elemCount())) * 2, 1, 1);
    WgpuMat pair = ctx.createMat(2, 1, 1);
    WgpuMat out8 = ctx.createMat(rows, cols, 3, WgpuDepth::U8);
    WgpuRecorder rec(ctx);
    wgpu_ops::addF32(rec, ga, gb, gsum);
    wgpu_ops::minmax(rec, gsum, gsum.elemCount(), partial, pair);
    wgpu_ops::packNormalize8u(rec, gsum, pair, out8);
    rec.submit();
    cv::Mat got8;
    wgpuDownload(ctx, out8, got8);
    cv::Mat diff;
    cv::absdiff(ref8.reshape(1), got8.reshape(1), diff);
    double dmx = 0.0;
    cv::minMaxLoc(diff, nullptr, &dmx);
    char detail[128];
    std::snprintf(detail, sizeof(detail), "matches add+minMaxLoc+convertTo within 1 LSB (max=%g)", dmx);
    check(dmx <= 1.0, "packNormalize8u", detail);
}

// WebGPU allows 65535 workgroups per dimension, which is 16.8M elements in one row of groups. A 4K
// colour frame has 24.9M.
void testLargeDispatch(WgpuContext& ctx) {
    const int rows = 2160, cols = 3840;
    cv::Mat a(rows, cols, CV_32FC3), b(rows, cols, CV_32FC3, cv::Scalar::all(1.0));
    cv::randu(a, 0.0, 100.0);
    a.at<cv::Vec3f>(rows - 1, cols - 1)[2] = 500.0f;

    WgpuMat ga, gb;
    wgpuUpload(ctx, a, ga);
    wgpuUpload(ctx, b, gb);
    WgpuMat sum = ctx.createMat(rows, cols, 3);
    WgpuMat partial =
        ctx.createMat(static_cast<int>(WgpuRecorder::groups1d(sum.elemCount())) * 2, 1, 1);
    WgpuMat pair = ctx.createMat(2, 1, 1);
    WgpuRecorder rec(ctx);
    wgpu_ops::addF32(rec, ga, gb, sum);
    wgpu_ops::minmax(rec, sum, sum.elemCount(), partial, pair);
    rec.submit();

    cv::Mat gotSum, gotPair;
    const bool read = wgpuDownload(ctx, sum, gotSum) && wgpuDownload(ctx, pair, gotPair);
    check(read && maxAbsDiff(a + b, gotSum) < 1e-4, "largeDispatch", "4K colour add");
    check(read && gotPair.reshape(1).at<float>(1) == 501.0f, "largeDispatch",
          "4K colour maximum in the last element");
}

void testRoundTrip(WgpuContext& ctx, cv::RNG& rng) {
    cv::Mat f = randomF32(23, 17, 3, rng);
    WgpuMat g;
    wgpuUpload(ctx, f, g);
    cv::Mat back;
    check(wgpuDownload(ctx, g, back) && maxAbsDiff(f, back) == 0.0, "transfer",
          "f32 3ch upload/download round-trip is exact");

    cv::Mat b(9, 5, CV_8UC1); // 45 bytes, not a multiple of 4
    rng.fill(b, cv::RNG::UNIFORM, 0, 256);
    WgpuMat g8;
    wgpuUpload(ctx, b, g8);
    cv::Mat back8;
    bool same = wgpuDownload(ctx, g8, back8);
    same = same && cv::countNonZero(b != back8) == 0;
    check(same, "transfer", "u8 odd-tail upload/download round-trip is exact");
}

// Processing submits while the GUI reads back. Without ImplicitDeviceSynchronization this crashes
// inside Dawn.
void testConcurrentSubmitAndReadback(WgpuContext& ctx) {
    constexpr int kFrames = 600;
    cv::Mat srcA(72, 96, CV_32FC1, cv::Scalar(0.25f));
    cv::Mat srcB(72, 96, CV_32FC1, cv::Scalar(0.5f));
    cv::Mat ref;
    cv::add(srcA, srcB, ref);

    WgpuMat gA, gB, out;
    wgpuUpload(ctx, srcA, gA);
    wgpuUpload(ctx, srcB, gB);
    out = ctx.createMat(srcA.rows, srcA.cols, 1);

    std::atomic<bool> stop{false};
    std::atomic<bool> readbackOk{true};
    std::atomic<int> readbacks{0};

    std::thread present([&] {
        cv::Mat host;
        while (!stop.load(std::memory_order_relaxed)) {
            if (!wgpuDownload(ctx, gB, host) || maxAbsDiff(host, srcB) != 0.0) {
                readbackOk = false;
                return;
            }
            ++readbacks;
        }
    });

    for (int i = 0; i < kFrames; ++i) {
        WgpuRecorder rec(ctx);
        wgpu_ops::addF32(rec, gA, gB, out);
        rec.submit();
    }
    cv::Mat last;
    const bool finalOk = wgpuDownload(ctx, out, last);
    stop = true;
    present.join();

    char detail[128];
    std::snprintf(detail, sizeof(detail),
                  "%d frames vs %d concurrent readbacks, no crash/corruption", kFrames,
                  readbacks.load());
    check(finalOk && readbackOk && !ctx.broken() && maxAbsDiff(last, ref) == 0.0,
          "concurrentSubmitAndReadback", detail);
}

} // namespace

int main() {
    if (!hasUsableWebGpu() || !WgpuContext::instance()) {
        std::printf("*** SKIP: no usable WebGPU (Dawn) device -- GPU op checks not run. ***\n");
        return 0;
    }
    WgpuContext& ctx = *WgpuContext::instance();
    cv::RNG rng(0xC0FFEE);

    const cv::Size sizes[] = {{64, 48}, {33, 27}, {7, 5}, {320, 180}};
    for (const cv::Size& s : sizes) {
        char label[64];
        for (int ch : {1, 3}) {
            std::snprintf(label, sizeof(label), "%dx%d c%d", s.width, s.height, ch);
            cv::Mat img = randomF32(s.height, s.width, ch, rng);
            testPyrDown(ctx, img, label);
            testPyrUpSub(ctx, img, label);
            cv::Mat small = randomF32((s.height + 1) / 2, (s.width + 1) / 2, ch, rng);
            cv::Mat band = randomF32(s.height, s.width, ch, rng, -0.5f, 0.5f);
            testPyrUpAdd(ctx, small, band, label);
        }
    }
    testMotionIirGain(ctx, rng);
    testCvtAndPack(ctx, rng);
    testYccKernels(ctx, rng);
    testRieszBuild(ctx, rng);
    testRieszPhaseDiff(ctx, rng);
    testRieszBiquad(ctx, rng);
    testRieszAmplify(ctx, rng);
    testRieszCollapse(ctx, rng);
    testRieszCvtAndFinalize(ctx, rng);
    testColorBandpass(ctx, rng);
    testPyrUpPlainAndResize(ctx, rng);
    testAddPackNormalize(ctx, rng);
    testRoundTrip(ctx, rng);
    testLargeDispatch(ctx);
    testConcurrentSubmitAndReadback(ctx);

    if (ctx.broken()) {
        std::printf("  *** WebGPU device reported errors during the run: %s\n",
                    ctx.lastError().c_str());
        g_ok = false;
    }
    std::printf("%d checks, %s\n", g_checks, g_ok ? "all ok" : "FAILURES");
    return g_ok ? 0 : 1;
}
