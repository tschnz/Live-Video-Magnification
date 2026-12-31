#include "processing/magnification/RieszPyramid.hpp"

#include <algorithm>
#include <cmath>

#include <opencv2/imgproc.hpp>

namespace livim {
namespace {

// Blurred amplitude below this counts as flat and its phase fades to 0. In luminance [0,1].
constexpr float kAmplitudeKnee = 1e-3f;

cv::Mat filterReflect(const cv::Mat& src, const cv::Mat& kernel) {
    cv::Mat dst;
    cv::filter2D(src, dst, CV_32FC1, kernel, cv::Point(-1, -1), 0, cv::BORDER_REFLECT_101);
    return dst;
}

} // namespace

cv::Mat subsample(const cv::Mat& img) {
    CV_Assert(img.type() == CV_32FC1);
    cv::Mat out((img.rows + 1) / 2, (img.cols + 1) / 2, CV_32FC1);
    for (int y = 0; y < out.rows; ++y) {
        const float* src = img.ptr<float>(2 * y);
        float* dst = out.ptr<float>(y);
        for (int x = 0; x < out.cols; ++x) dst[x] = src[2 * x];
    }
    return out;
}

cv::Mat injectZerosEven(const cv::Mat& img) {
    CV_Assert(img.type() == CV_32FC1);
    cv::Mat out = cv::Mat::zeros(img.size(), CV_32FC1);
    for (int y = 0; y < img.rows; y += 2) {
        const float* src = img.ptr<float>(y);
        float* dst = out.ptr<float>(y);
        for (int x = 0; x < img.cols; x += 2) dst[x] = src[x];
    }
    return out;
}

void RieszPyramidLevel::build(const cv::Mat& octave) {
    // Riesz band filter; also defined elsewhere as [-0.5, 0, 0.5] or
    // [[-0.12,0,0.12],[-0.34,0,0.34],[-0.12,0,0.12]].
    static const cv::Mat realK = (cv::Mat_<float>(1, 5) << -0.2f, -0.48f, 0.f, 0.48f, 0.2f);
    static const cv::Mat imagK = realK.t();
    itsLowpass = octave;
    real(itsRiesz) = filterReflect(itsLowpass, realK);
    imag(itsRiesz) = filterReflect(itsLowpass, imagK);
}

// See https://people.csail.mit.edu/nwadhwa/riesz-pyramid/pseudocode.pdf
void RieszPyramidLevel::computePhaseDifferenceAndAmplitude(const RieszPyramidLevel& prior) {
    const cv::Size size = itsLowpass.size();
    cos(itsPhaseDiff).create(size, CV_32FC1);
    sin(itsPhaseDiff).create(size, CV_32FC1);
    itsAmplitude.create(size, CV_32FC1);

    cv::parallel_for_(cv::Range(0, itsLowpass.rows), [&](const cv::Range& rows) {
        for (int y = rows.start; y < rows.end; ++y) {
            const float* lp = itsLowpass.ptr<float>(y);
            const float* rx = itsRiesz.first.ptr<float>(y);
            const float* ry = itsRiesz.second.ptr<float>(y);
            const float* priorLp = prior.itsLowpass.ptr<float>(y);
            const float* priorRx = prior.itsRiesz.first.ptr<float>(y);
            const float* priorRy = prior.itsRiesz.second.ptr<float>(y);
            float* phaseX = itsPhaseDiff.first.ptr<float>(y);
            float* phaseY = itsPhaseDiff.second.ptr<float>(y);
            float* amplitude = itsAmplitude.ptr<float>(y);
            for (int x = 0; x < itsLowpass.cols; ++x) {
                const float qReal = lp[x] * priorLp[x] + rx[x] * priorRx[x] + ry[x] * priorRy[x];
                const float qX = rx[x] * priorLp[x] - priorRx[x] * lp[x];
                const float qY = ry[x] * priorLp[x] - priorRy[x] * lp[x];
                const float qXYsquared = qX * qX + qY * qY;
                const float qXY = std::sqrt(qXYsquared);
                // qXY scales with the motion, so an epsilon here would suppress small motion. acos
                // would too: in float it cannot resolve angles below 3.5e-4 rad.
                const float phasePerXY = qXY > 0.f ? std::atan2(qXY, qReal) / qXY : 0.f;
                phaseX[x] = qX * phasePerXY;
                phaseY[x] = qY * phasePerXY;
                amplitude[x] = std::sqrt(std::sqrt(qReal * qReal + qXYsquared));
            }
        }
    });
    cv::GaussianBlur(itsAmplitude, itsAmplitudeBlurred, cv::Size(13, 13), 3.0);
}

CompExpMat RieszPyramidLevel::weightedPhaseChange() const {
    static const cv::Mat kernel = cv::getGaussianKernel(13, 3.0, CV_32FC1);
    CompExpMat change;
    cv::subtract(cos(itsHighpassIIR), cos(itsLowpassIIR), cos(change));
    cv::subtract(sin(itsHighpassIIR), sin(itsLowpassIIR), sin(change));
    for (cv::Mat* m : {&cos(change), &sin(change)}) {
        cv::multiply(*m, itsAmplitude, *m);
        cv::sepFilter2D(*m, *m, -1, kernel, kernel, cv::Point(-1, -1), 0, cv::BORDER_REFLECT_101);
    }
    return change;
}

void RieszPyramidLevel::amplify(double alpha, double threshold) {
    const CompExpMat change = weightedPhaseChange();
    const float gain = static_cast<float>(alpha);
    const float maxPhase = static_cast<float>(threshold);

    cv::parallel_for_(cv::Range(0, itsLowpass.rows), [&](const cv::Range& rows) {
        for (int y = rows.start; y < rows.end; ++y) {
            const float* changeX = change.first.ptr<float>(y);
            const float* changeY = change.second.ptr<float>(y);
            const float* blurred = itsAmplitudeBlurred.ptr<float>(y);
            const float* rx = itsRiesz.first.ptr<float>(y);
            const float* ry = itsRiesz.second.ptr<float>(y);
            float* lp = itsLowpass.ptr<float>(y);
            for (int x = 0; x < itsLowpass.cols; ++x) {
                const float perAmplitude =
                    blurred[x] / (blurred[x] * blurred[x] + kAmplitudeKnee * kAmplitudeKnee);
                const float phaseX = changeX[x] * perAmplitude;
                const float phaseY = changeY[x] * perAmplitude;
                const float phase = std::sqrt(phaseX * phaseX + phaseY * phaseY);
                const float amplified = std::min(phase * gain, maxPhase);
                const float sinPerPhase = phase > 0.f ? std::sin(amplified) / phase : 0.f;
                lp[x] = lp[x] * std::cos(amplified) -
                        (rx[x] * phaseX + ry[x] * phaseY) * sinPerPhase;
            }
        }
    });
}

RieszPyramid::RieszPyramid() {
    lowPassFilter =
        (cv::Mat_<float>(9, 9) << -0.0001, -0.0007, -0.0023, -0.0046, -0.0057, -0.0046, -0.0023,
         -0.0007, -0.0001, -0.0007, -0.0030, -0.0047, -0.0025, -0.0003, -0.0025, -0.0047, -0.0030,
         -0.0007, -0.0023, -0.0047, 0.0054, 0.0272, 0.0387, 0.0272, 0.0054, -0.0047, -0.0023,
         -0.0046, -0.0025, 0.0272, 0.0706, 0.0910, 0.0706, 0.0272, -0.0025, -0.0046, -0.0057,
         -0.0003, 0.0387, 0.0910, 0.1138, 0.0910, 0.0387, -0.0003, -0.0057, -0.0046, -0.0025,
         0.0272, 0.0706, 0.0910, 0.0706, 0.0272, -0.0025, -0.0046, -0.0023, -0.0047, 0.0054,
         0.0272, 0.0387, 0.0272, 0.0054, -0.0047, -0.0023, -0.0007, -0.0030, -0.0047, -0.0025,
         -0.0003, -0.0025, -0.0047, -0.0030, -0.0007, -0.0001, -0.0007, -0.0023, -0.0046, -0.0057,
         -0.0046, -0.0023, -0.0007, -0.0001);

    highPassFilter =
        (cv::Mat_<float>(9, 9) << 0.0000, 0.0003, 0.0011, 0.0022, 0.0027, 0.0022, 0.0011, 0.0003,
         0.0000, 0.0003, 0.0020, 0.0059, 0.0103, 0.0123, 0.0103, 0.0059, 0.0020, 0.0003, 0.0011,
         0.0059, 0.0151, 0.0249, 0.0292, 0.0249, 0.0151, 0.0059, 0.0011, 0.0022, 0.0103, 0.0249,
         0.0402, 0.0469, 0.0402, 0.0249, 0.0103, 0.0022, 0.0027, 0.0123, 0.0292, 0.0469, -0.9455,
         0.0469, 0.0292, 0.0123, 0.0027, 0.0022, 0.0103, 0.0249, 0.0402, 0.0469, 0.0402, 0.0249,
         0.0103, 0.0022, 0.0011, 0.0059, 0.0151, 0.0249, 0.0292, 0.0249, 0.0151, 0.0059, 0.0011,
         0.0003, 0.0020, 0.0059, 0.0103, 0.0123, 0.0103, 0.0059, 0.0020, 0.0003, 0.0000, 0.0003,
         0.0011, 0.0022, 0.0027, 0.0022, 0.0011, 0.0003, 0.0000);
}

void RieszPyramid::init(const cv::Mat& frame, int levels) {
    numLevels = levels;
    pyrLevels.resize(levels);
    buildPyramid(frame);
}

void RieszPyramid::buildPyramid(const cv::Mat& frame) {
    if (numLevels < 1) return;
    cv::Mat octave = frame;
    for (int i = 0; i < numLevels - 1; ++i) {
        // The highpass band undergoes the Riesz transform, the lowpass band feeds the next level.
        pyrLevels[i].build(filterReflect(octave, highPassFilter));
        octave = subsample(filterReflect(octave, 2.0 * lowPassFilter));
    }
    pyrLevels.back().build(octave);
}

void RieszPyramid::computePhaseDifferenceAndAmplitude(const RieszPyramid& prior) {
    for (int i = 0; i < numLevels - 1; ++i)
        pyrLevels[i].computePhaseDifferenceAndAmplitude(prior.pyrLevels[i]);
}

void RieszPyramid::amplify(double alpha, double threshold) {
    for (int i = 0; i < numLevels - 1; ++i) pyrLevels[i].amplify(alpha, threshold);
}

void RieszPyramid::copyPriorStateFrom(const RieszPyramid& src) {
    const int n = std::min(numLevels, src.numLevels);
    for (int i = 0; i < n; ++i) {
        const RieszPyramidLevel& from = src.pyrLevels[i];
        RieszPyramidLevel& to = pyrLevels[i];
        from.itsLowpass.copyTo(to.itsLowpass);
        real(from.itsRiesz).copyTo(real(to.itsRiesz));
        imag(from.itsRiesz).copyTo(imag(to.itsRiesz));
    }
}

cv::Mat RieszPyramid::collapsePyramid() const {
    cv::Mat result = pyrLevels.back().itsLowpass;
    for (int i = numLevels - 2; i >= 0; --i) {
        const cv::Mat& octave = pyrLevels[i].itsLowpass;
        // Upsample without interpolation (zeros in 3 of every 4 pixels), then lowpass with
        // 2.0*lpFilter to make up for the energy lost during upsampling.
        cv::Mat up;
        cv::resize(result, up, octave.size(), 0, 0, cv::INTER_NEAREST);
        cv::Mat sum;
        cv::add(filterReflect(injectZerosEven(up), 2.0 * lowPassFilter),
                filterReflect(octave, highPassFilter), sum);
        result = sum;
    }
    return result;
}

std::vector<std::pair<int, int>> RieszPyramid::getSizes() const {
    std::vector<std::pair<int, int>> sizes;
    for (const RieszPyramidLevel& level : pyrLevels)
        sizes.emplace_back(level.itsLowpass.rows, level.itsLowpass.cols);
    return sizes;
}

} // namespace livim
