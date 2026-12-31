#pragma once

#include <utility>
#include <vector>

#include <opencv2/core.hpp>

#include "processing/magnification/ComplexMat.hpp"

// After the reference src/main/magnification/RieszPyramid.cpp. All images are CV_32FC1.
namespace livim {

// Keeps the even rows and columns. cv::resize with INTER_NEAREST picks the odd ones.
cv::Mat subsample(const cv::Mat& img);
// Zeroes everything but the even rows and columns.
cv::Mat injectZerosEven(const cv::Mat& img);

class RieszPyramidLevel {
public:
    cv::Mat itsLowpass;
    ComplexMat itsRiesz;
    cv::Mat itsAmplitude;
    cv::Mat itsAmplitudeBlurred;
    CompExpMat itsPhaseDiff;
    CompExpMat itsHighpassIIR;
    CompExpMat itsLowpassIIR;

    // `band` is a highpass band, or the lowpass residual for the last level.
    void build(const cv::Mat& band);

    // cos(itsPhaseDiff) holds motion across vertical edges, sin(itsPhaseDiff) across horizontal ones.
    void computePhaseDifferenceAndAmplitude(const RieszPyramidLevel& prior);

    // The amplified phase is limited to `threshold`.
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

    void amplify(double alpha, double threshold);

    // Copies the planes the next frame needs from its prior. Call before amplify(), which overwrites
    // itsLowpass.
    void copyPriorStateFrom(const RieszPyramid& src);

    std::vector<std::pair<int, int>> getSizes() const; // (height, width) per level

private:
    cv::Mat lowPassFilter;
    cv::Mat highPassFilter;
};

} // namespace livim
