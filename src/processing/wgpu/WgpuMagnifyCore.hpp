#pragma once

#include <vector>

#include "processing/IProcessor.hpp"
#include "processing/wgpu/WgpuContext.hpp"
#include "processing/wgpu/WgpuMat.hpp"

// GPU versions of MagnifyCore.hpp: same steps, state and return values, with state in GPU buffers.
// in8u is U8 with 1 or 3 channels; out8u is always a new buffer.
namespace livim::wgpu_magcore {

struct WgpuMotionState {
    std::vector<WgpuMat> lowpassHi;
    std::vector<WgpuMat> lowpassLo;
    bool empty() const { return lowpassHi.empty(); }
    void reset() {
        lowpassHi.clear();
        lowpassLo.clear();
    }
};

bool magnifyMotionWgpu(WgpuContext& ctx, const WgpuMat& in8u, const MagnificationParams& p,
                       int levels, WgpuMotionState& st, WgpuMat& out8u);

struct WgpuRieszState {
    int levels = 0;
    bool seeded = false;
    std::vector<cv::Size> sizes;

    // Plane layouts are listed in WgpuOps.hpp.
    std::vector<WgpuMat> cur, old, pd, iir, loState, hiState;
    std::vector<WgpuMat> octave;
    std::vector<WgpuMat> tmp, tmpScratch;
    std::vector<WgpuMat> collapse;
    WgpuMat cr, cb;

    double loFreq = 0.0, hiFreq = 0.0, fps = 0.0;
    std::vector<double> loA, loB, hiA, hiB;

    bool empty() const { return !seeded; }
    void reset() { *this = WgpuRieszState{}; }
};

bool magnifyRieszWgpu(WgpuContext& ctx, const WgpuMat& in8u, const MagnificationParams& p,
                      int levels, WgpuRieszState& st, WgpuMat& out8u);

struct WgpuColorState {
    bool seeded = false;
    int levels = 0, ch = 0;
    cv::Size frameSize, smallSize;
    double framerate = 0.0, coLow = 0.0, coHigh = 0.0;
    // The window is a plen x cap ring: rows are pixels, columns are frames, head is the oldest.
    int cap = 0, count = 0, head = 0, plen = 0;

    WgpuMat input;
    std::vector<WgpuMat> gauss;
    WgpuMat window, filtered, filteredCol;
    std::vector<WgpuMat> up;
    WgpuMat resized, sum;
    WgpuMat mmPartial, mmPair;
    // Bandpass operator per window width, built on demand while the window fills.
    std::vector<WgpuMat> gByWidth;

    bool empty() const { return !seeded; }
    void reset() { *this = WgpuColorState{}; }
};

bool magnifyColorWgpu(WgpuContext& ctx, const WgpuMat& in8u, const MagnificationParams& p,
                      int levels, WgpuColorState& st, WgpuMat& out8u);

} // namespace livim::wgpu_magcore
