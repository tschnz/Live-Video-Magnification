#pragma once

#include <utility>
#include <vector>

#include <opencv2/core.hpp>

#include "processing/magnification/ComplexMat.hpp"

// Riesz pyramid for phase-based motion magnification (reference implementation,
// src/main/magnification/RieszPyramid.cpp). Single-channel CV_32FC1.
namespace livim {

// Keeps every even row and column. Not cv::resize: INTER_NEAREST picks the odd samples.
cv::Mat subsample(const cv::Mat& img);
// Keeps the even rows and columns in place and zeroes the other 3/4.
cv::Mat injectZerosEven(const cv::Mat& img);

class RieszPyramidLevel {
public:
    // Pyramid building.
    cv::Mat itsLowpass;
    ComplexMat itsRiesz;
    cv::Mat itsAmplitude;
    cv::Mat itsAmplitudeBlurred;
    // Magnification.
    CompExpMat itsPhaseDiff;
    CompExpMat itsHighpassIIR;
    CompExpMat itsLowpassIIR;

    // `octave` is a Laplace pyramid level; this applies the x and y kernels.
    void build(const cv::Mat& octave);

    // Movements separated by edges: cos (itsPhaseDiff.first) are vertical edges, sin
    // (itsPhaseDiff.second) are horizontal ones.
    void computePhaseDifferenceAndAmplitude(const RieszPyramidLevel& prior);

    // Multiplies this level's phase difference by alpha, up to a ceiling threshold.
    void amplify(double alpha, double threshold);

private:
    // Bandpassed phase, weighted by amplitude and blurred.
    CompExpMat weightedPhaseChange() const;
};

class RieszPyramid {
public:
    RieszPyramid();
    RieszPyramid(const RieszPyramid&) = delete;
    RieszPyramid& operator=(const RieszPyramid&) = delete;

    int numLevels = 0;
    std::vector<RieszPyramidLevel> pyrLevels;

    void init(const cv::Mat& frame, int levels);
    void buildPyramid(const cv::Mat& frame);
    cv::Mat collapsePyramid() const;
    void computePhaseDifferenceAndAmplitude(const RieszPyramid& prior);

    // Amplify motion by alpha up to threshold using filtered phase data.
    void amplify(double alpha, double threshold);

    // Copies the lowpass and Riesz planes, all the next frame reads from its prior. Call before
    // amplify(), which overwrites itsLowpass.
    void copyPriorStateFrom(const RieszPyramid& src);

    std::vector<std::pair<int, int>> getSizes() const; // (height, width) per level

private:
    // 9x9 filters for pyramid construction, applied before phase unwrapping.
    cv::Mat lowPassFilter;
    cv::Mat highPassFilter;
};

} // namespace livim
