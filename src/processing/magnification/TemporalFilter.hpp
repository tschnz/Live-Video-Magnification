#pragma once

#include <cstddef>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

#include "processing/magnification/ComplexMat.hpp"

// Temporal filters for Eulerian video magnification (reference implementation,
// src/main/magnification/TemporalFilter.cpp).
namespace livim {

// A zero low blend would freeze the slow lowpass on its first frame.
inline double effectiveLowBlend(double coLow) { return coLow == 0.0 ? 0.01 : coLow; }

// First-order IIR temporal bandpass (motion): difference of two exponential lowpasses. coLow/coHigh
// are blend coefficients in [0,1] (NOT Hz), coLow < coHigh; the lowpass state buffers are carried
// frame-to-frame by the caller and updated in place. dst = lowpassHi - lowpassLo.
void iirFilter(const cv::Mat& src, cv::Mat& dst, cv::Mat& lowpassHi, cv::Mat& lowpassLo,
               double coLow, double coHigh);

// Weights for the frames of a window, oldest first, whose weighted sum is the ideally bandpassed value
// of the newest frame. coLow/coHigh are Hz. The window is mirrored at its ends (DCT bins): with the
// periodic window of a DFT, a frequency halfway between two bins cancels at the newest frame.
std::vector<float> idealBandpassWeights(int frames, double coLow, double coHigh, double framerate);

// Colour temporal window length: next power of two of max(2*fps, 16), roughly two seconds.
int optimalColorBufferSize(double framerate);

// Common GPUs cannot bind a storage buffer of 2 GiB or more.
inline constexpr std::size_t kMaxColorWindowBytes = (std::size_t{1} << 31) - 4;

// optimalColorBufferSize(), shortened if the window would exceed kMaxColorWindowBytes.
int colorWindowFrames(double framerate, std::size_t valuesPerFrame);

// Design an order-N digital Butterworth low-pass (denominator out_a, numerator out_b).
// Wn is the cutoff normalized to Nyquist (0..1).
void butterworth(unsigned int N, double Wn, std::vector<double>& out_a, std::vector<double>& out_b);

// Per-level order-2 Butterworth IIR (Direct Form II) on the Riesz quaternionic phase. One instance
// per cutoff; the low/high difference is the temporal bandpass. State is kept per pyramid level.
class RieszTemporalFilter {
public:
    RieszTemporalFilter(double frq, double fps, const std::vector<std::pair<int, int>>& lvlSizes);
    RieszTemporalFilter(const RieszTemporalFilter&) = delete;
    RieszTemporalFilter& operator=(const RieszTemporalFilter&) = delete;

    double itsFrequency;
    double itsFramerate;
    std::vector<double> itsA;
    std::vector<double> itsB;

    void updateFramerate(double framerate);
    void updateFrequency(double f);
    void computeCoefficients();
    bool coefficientsFinite() const;
    void IIRTemporalFilter(CompExpMat& result, const CompExpMat& phaseDiff, int lvl);
    void resetMat();

private:
    std::size_t numPyrLvls;
    std::vector<CompExpMat> itsRegister0;
    std::vector<CompExpMat> itsRegister1;
    std::vector<CompExpMat> itsPhase;
};

} // namespace livim
