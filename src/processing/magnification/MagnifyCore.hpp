#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "core/Frame.hpp"
#include "processing/IProcessor.hpp"
#include "processing/magnification/RieszPyramid.hpp"
#include "processing/magnification/SpatialFilter.hpp"
#include "processing/magnification/TemporalFilter.hpp"

// After the reference Magnificator (src/main/magnification/Magnificator.cpp). WgpuMagnifyCore runs the
// same steps on the GPU, and the tests compare the two.
// The magnify functions return false if there is no output yet: first frame after a reset, or warmup.
namespace livim::magcore {

// DEFAULT_LAP_MAG_EXAGGERATION in the reference.
inline constexpr double kExaggeration = 2.0;

// Capped by the spatial wavelength of level L. 0 below the cutoff, where the reference goes negative and
// reverses the motion, and 0 for the finest level (noise) and the residual.
inline double motionLevelGain(const MagnificationParams& p, int L, int levels, cv::Size size) {
    if (L == 0 || L == levels) return 0.0;
    const double delta = p.coWavelength / (8.0 * (1.0 + p.amplification));
    if (delta <= 0.0) return p.amplification;
    const double w = size.width, h = size.height;
    const double lambda0 = std::sqrt(w * w + h * h) / 3.0;
    const double lambda = lambda0 / std::pow(2.0, levels - L);
    const double currAlpha = (lambda / (delta * 8.0) - 1.0) * kExaggeration;
    return std::clamp(currAlpha, 0.0, p.amplification);
}

struct MotionState {
    std::vector<cv::Mat> lowpassHi; // one per level plus the residual
    std::vector<cv::Mat> lowpassLo;
    bool empty() const { return lowpassHi.empty(); }
    void reset() { lowpassHi.clear(); lowpassLo.clear(); }
};

struct ColorState {
    std::deque<cv::Mat> window; // smallest Gaussian level per frame, oldest first
    void reset() { window.clear(); }
};

struct RieszState {
    std::shared_ptr<RieszPyramid> cur, old;
    std::shared_ptr<RieszTemporalFilter> lo, hi;
    void reset() { cur.reset(); old.reset(); lo.reset(); hi.reset(); }
};

// Detects changes that invalidate the temporal state.
struct StructuralTracker {
    MagnificationMode mode = MagnificationMode::None;
    int levels = -1;
    int channels = -1;
    cv::Size size{0, 0};
    PreprocessParams preprocess{};
    double framerate = -1.0;
    std::uint32_t segment = 0;

    // True if the caller must reset its temporal state.
    bool update(const ProcessorConfig& cfg, int lv, int ch, cv::Size sz, std::uint32_t seg) {
        const MagnificationParams& p = cfg.magnification;
        // The window length and its frequency bins depend on the framerate.
        const bool colorFramerateChanged =
            p.mode == MagnificationMode::Color && p.framerate != framerate;
        const bool change = p.mode != mode || lv != levels || sz != size || ch != channels ||
                            seg != segment || cfg.preprocess != preprocess || colorFramerateChanged;
        if (change) {
            mode = p.mode;
            levels = lv;
            size = sz;
            channels = ch;
            preprocess = cfg.preprocess;
            framerate = p.framerate;
            segment = seg;
        }
        return change;
    }

    // The next processed frame counts as a change.
    void disable() {
        mode = MagnificationMode::None;
        levels = -1;
        channels = -1;
        size = cv::Size(0, 0);
    }

    void reset() {
        disable();
        preprocess = PreprocessParams{};
        framerate = -1.0;
    }
};

inline bool magnifyMotion(const cv::Mat& in8u, const MagnificationParams& p, int levels,
                          int channels, MotionState& st, cv::Mat& out8u, PixelFormat& outFmt) {
    const bool color = channels >= 3;

    cv::Mat work;
    if (color) {
        in8u.convertTo(work, CV_32FC3, 1.0 / 255.0);
        cv::cvtColor(work, work, cv::COLOR_BGR2YCrCb);
    } else {
        in8u.convertTo(work, CV_32FC1, 1.0 / 255.0);
    }

    std::vector<cv::Mat> pyr;
    buildLaplacePyr(work, levels, pyr);

    if (st.empty()) {
        st.lowpassHi.resize(levels + 1);
        st.lowpassLo.resize(levels + 1);
        for (int L = 0; L <= levels; ++L) {
            pyr[L].copyTo(st.lowpassHi[L]);
            pyr[L].copyTo(st.lowpassLo[L]);
        }
        return false;
    }

    const cv::Size workSize(work.cols, work.rows);
    std::vector<cv::Mat> motion(levels + 1);
    cv::parallel_for_(cv::Range(0, levels + 1), [&](const cv::Range& range) {
        for (int L = range.start; L < range.end; ++L) {
            iirFilter(pyr[L], motion[L], st.lowpassHi[L], st.lowpassLo[L], p.coLow, p.coHigh);
            motion[L].convertTo(motion[L], -1, motionLevelGain(p, L, levels, workSize));
        }
    });

    cv::Mat motionImg;
    collapseLaplacePyr(motion, levels, motionImg);

    if (color)
        cv::multiply(motionImg, cv::Scalar(1.0, p.chromAttenuation, p.chromAttenuation), motionImg);

    cv::Mat out32;
    cv::add(work, motionImg, out32);
    if (color) {
        cv::cvtColor(out32, out32, cv::COLOR_YCrCb2BGR);
        out32.convertTo(out8u, CV_8UC3, 255.0);
        outFmt = PixelFormat::BGR8;
    } else {
        out32.convertTo(out8u, CV_8UC1, 255.0);
        outFmt = PixelFormat::Gray8;
    }
    return true;
}

// Every step is linear per channel, so this works in BGR without a YCrCb round trip.
inline bool magnifyColor(const cv::Mat& in8u, const MagnificationParams& p, int levels,
                         int channels, ColorState& st, cv::Mat& out8u, PixelFormat& outFmt) {
    const bool color = channels >= 3;

    cv::Mat input;
    in8u.convertTo(input, color ? CV_32FC3 : CV_32FC1);

    std::vector<cv::Mat> pyr;
    buildGaussPyr(input, levels, pyr);
    const cv::Mat& smallest = pyr[levels - 1];

    st.window.push_back(smallest);
    const int maxFrames = colorWindowFrames(p.framerate, smallest.total() * smallest.channels());
    if (static_cast<int>(st.window.size()) > maxFrames) st.window.pop_front();

    const std::vector<float> weights = idealBandpassWeights(static_cast<int>(st.window.size()),
                                                            p.coLow, p.coHigh, p.framerate);
    cv::Mat band = cv::Mat::zeros(smallest.size(), smallest.type());
    for (std::size_t i = 0; i < weights.size(); ++i)
        cv::scaleAdd(st.window[i], weights[i] * p.amplification, band, band);

    cv::Mat colorImg, output;
    collapseGaussPyr(band, levels, input.size(), colorImg);
    cv::add(input, colorImg, output);
    output.convertTo(out8u, color ? CV_8UC3 : CV_8UC1);
    outFmt = color ? PixelFormat::BGR8 : PixelFormat::Gray8;
    return true;
}

// Magnifies luminance only.
inline bool magnifyRiesz(const cv::Mat& in8u, const MagnificationParams& p, int levels,
                         int channels, RieszState& st, cv::Mat& out8u, PixelFormat& outFmt) {
    const bool color = channels >= 3;

    cv::Mat input;
    std::vector<cv::Mat> ycc;
    if (color) {
        cv::Mat yccImg;
        in8u.convertTo(yccImg, CV_32FC3, 1.0 / 255.0);
        cv::cvtColor(yccImg, yccImg, cv::COLOR_BGR2YCrCb);
        cv::split(yccImg, ycc);
        input = ycc[0];
    } else {
        in8u.convertTo(input, CV_32FC1, 1.0 / 255.0);
    }

    const double fps = p.framerate > 0.0 ? p.framerate : 30.0;

    // A cutoff near Nyquist can overflow the Butterworth design.
    if (!st.cur || !st.lo->coefficientsFinite() || !st.hi->coefficientsFinite()) {
        st.cur = std::make_shared<RieszPyramid>();
        st.old = std::make_shared<RieszPyramid>();
        st.cur->init(input, levels);
        st.old->init(input, levels);
        const auto sizes = st.cur->getSizes();
        st.lo = std::make_shared<RieszTemporalFilter>(p.coLow, fps, sizes);
        st.hi = std::make_shared<RieszTemporalFilter>(p.coHigh, fps, sizes);
        return false;
    }

    bool changed = false;
    if (st.lo->itsFrequency != p.coLow || st.lo->itsFramerate != fps) {
        st.lo->itsFramerate = fps;
        st.lo->updateFrequency(p.coLow);
        st.lo->resetMat();
        st.hi->resetMat();
        changed = true;
    }
    if (st.hi->itsFrequency != p.coHigh || st.hi->itsFramerate != fps) {
        st.hi->itsFramerate = fps;
        st.hi->updateFrequency(p.coHigh);
        st.hi->resetMat();
        st.lo->resetMat();
        changed = true;
    }
    if (changed) st.old->buildPyramid(input);

    st.cur->buildPyramid(input);
    st.cur->computePhaseDifferenceAndAmplitude(*st.old);

    for (int lvl = 0; lvl < st.cur->numLevels - 1; ++lvl) {
        st.lo->IIRTemporalFilter(st.cur->pyrLevels[lvl].itsLowpassIIR,
                                 st.cur->pyrLevels[lvl].itsPhaseDiff, lvl);
        st.hi->IIRTemporalFilter(st.cur->pyrLevels[lvl].itsHighpassIIR,
                                 st.cur->pyrLevels[lvl].itsPhaseDiff, lvl);
    }

    // Before amplify(), which overwrites the current lowpass.
    st.old->copyPriorStateFrom(*st.cur);
    st.cur->amplify(p.amplification, p.coWavelength * (CV_PI / 100.0));
    cv::Mat magnified = st.cur->collapsePyramid();

    if (color) {
        ycc[0] = magnified;
        cv::Mat merged;
        cv::merge(ycc, merged);
        cv::cvtColor(merged, merged, cv::COLOR_YCrCb2BGR);
        merged.convertTo(out8u, CV_8UC3, 255.0);
        outFmt = PixelFormat::BGR8;
    } else {
        magnified.convertTo(out8u, CV_8UC1, 255.0);
        outFmt = PixelFormat::Gray8;
    }
    return true;
}

} // namespace livim::magcore
