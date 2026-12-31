#pragma once

#include <cstddef>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

#include "processing/magnification/ComplexMat.hpp"

// After the reference src/main/magnification/TemporalFilter.cpp.
namespace livim {

// A zero low blend would freeze the slow lowpass on its first frame.
inline double effectiveLowBlend(double coLow) { return coLow == 0.0 ? 0.01 : coLow; }

// dst = lowpassHi - lowpassLo, two exponential lowpasses that are updated in place. coLow < coHigh are
// blend coefficients in [0,1], not Hz.
void iirFilter(const cv::Mat& src, cv::Mat& dst, cv::Mat& lowpassHi, cv::Mat& lowpassLo,
               double coLow, double coHigh);

// The weighted sum of a window, oldest frame first, is the bandpassed value of its newest frame.
// coLow and coHigh are Hz. The window is mirrored at its ends (DCT bins), because with a periodic DFT
// window a frequency halfway between two bins cancels at the newest frame.
std::vector<float> idealBandpassWeights(int frames, double coLow, double coHigh, double framerate);

// About two seconds, rounded up to a power of two.
int optimalColorBufferSize(double framerate);

// Common GPUs cannot bind a storage buffer of 2 GiB or more.
inline constexpr std::size_t kMaxColorWindowBytes = (std::size_t{1} << 31) - 4;

// optimalColorBufferSize(), limited by kMaxColorWindowBytes.
int colorWindowFrames(double framerate, std::size_t valuesPerFrame);

// Low-pass with denominator out_a and numerator out_b. The cutoff Wn is relative to Nyquist, 0..1.
void butterworth(unsigned int N, double Wn, std::vector<double>& out_a, std::vector<double>& out_b);

// Order-2 Butterworth low-pass on the Riesz phase, one instance per cutoff. The difference of two is the
// bandpass.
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
