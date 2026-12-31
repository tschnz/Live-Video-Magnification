#include <cmath>
#include <cstdio>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "processing/magnification/TemporalFilter.hpp"
#include "processing/magnification/ComplexMat.hpp"

using namespace livim;

namespace {
int g_checks = 0;
int g_failures = 0;

void check(const std::string& name, bool pass, const std::string& detail = "") {
    ++g_checks;
    if (!pass) {
        ++g_failures;
        std::printf("  %s: %s -> FAIL\n", name.c_str(), detail.c_str());
    } else {
        std::printf("  %s: %s -> ok\n", name.c_str(), detail.c_str());
    }
}

bool closeEnough(double a, double b, double tol = 1e-3) {
    return std::fabs(a - b) < tol;
}

void testIirFilterConstantInput() {
    const int rows = 10, cols = 10;
    cv::Mat src = cv::Mat(rows, cols, CV_32FC1, cv::Scalar(50.0f));
    cv::Mat lowpassHi = cv::Mat::zeros(rows, cols, CV_32FC1);
    cv::Mat lowpassLo = cv::Mat::zeros(rows, cols, CV_32FC1);
    cv::Mat dst;

    const double coLow = 0.2, coHigh = 0.8;
    for (int i = 0; i < 100; ++i) {
        iirFilter(src, dst, lowpassHi, lowpassLo, coLow, coHigh);
    }
    double maxAbsDst = 0.0;
    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < cols; ++x) {
            maxAbsDst = std::max(maxAbsDst, std::fabs(static_cast<double>(dst.at<float>(y, x))));
        }
    }
    check("iirFilter constant DC settles to ~0", maxAbsDst < 1e-2, "max|dst| = " + std::to_string(maxAbsDst));
}

void testIirFilterStepResponse() {
    const int rows = 3, cols = 3;
    cv::Mat src = cv::Mat(rows, cols, CV_32FC1, cv::Scalar(100.0f));
    cv::Mat lowpassHi = cv::Mat::zeros(rows, cols, CV_32FC1);
    cv::Mat lowpassLo = cv::Mat::zeros(rows, cols, CV_32FC1);
    cv::Mat dst;

    const double coLow = 0.1, coHigh = 0.5;
    iirFilter(src, dst, lowpassHi, lowpassLo, coLow, coHigh);
    const float hi1 = lowpassHi.at<float>(0, 0);
    const float lo1 = lowpassLo.at<float>(0, 0);

    iirFilter(src, dst, lowpassHi, lowpassLo, coLow, coHigh);
    const float hi2 = lowpassHi.at<float>(0, 0);
    const float lo2 = lowpassLo.at<float>(0, 0);

    iirFilter(src, dst, lowpassHi, lowpassLo, coLow, coHigh);
    const float dst3 = dst.at<float>(0, 0);

    bool step1 = hi1 > lo1;
    bool step2 = hi2 > lo2 && hi2 > lo1 && hi2 > hi1;
    bool step3 = dst3 > 0.0f;

    check("iirFilter step: frame 1 hi > lo", step1, "hi=" + std::to_string(hi1) + " lo=" + std::to_string(lo1));
    check("iirFilter step: frame 2 evolve", step2, "hi=" + std::to_string(hi2) + " lo=" + std::to_string(lo2));
    check("iirFilter step: frame 3 dst > 0", step3, "dst=" + std::to_string(dst3));
}

void testIirFilterInPlace() {
    const int rows = 2, cols = 2;
    cv::Mat src = cv::Mat(rows, cols, CV_32FC1, cv::Scalar(50.0f));
    cv::Mat lowpassHi = cv::Mat::zeros(rows, cols, CV_32FC1);
    cv::Mat lowpassLo = cv::Mat::zeros(rows, cols, CV_32FC1);
    cv::Mat dst;

    const double coLow = 0.2, coHigh = 0.8;

    const void* hiDataBefore = lowpassHi.data;
    const void* loDataBefore = lowpassLo.data;

    iirFilter(src, dst, lowpassHi, lowpassLo, coLow, coHigh);

    bool hiInPlace = (lowpassHi.data == hiDataBefore);
    bool loInPlace = (lowpassLo.data == loDataBefore);

    bool hiChanged = lowpassHi.at<float>(0, 0) != 0.0f;
    bool loChanged = lowpassLo.at<float>(0, 0) != 0.0f;

    check("iirFilter in-place: lowpassHi data ptr stable", hiInPlace, "ptr match");
    check("iirFilter in-place: lowpassLo data ptr stable", loInPlace, "ptr match");
    check("iirFilter in-place: lowpassHi values changed", hiChanged, "hi=" + std::to_string(lowpassHi.at<float>(0, 0)));
    check("iirFilter in-place: lowpassLo values changed", loChanged, "lo=" + std::to_string(lowpassLo.at<float>(0, 0)));
}

void testIirFilterCoLowFloor() {
    const int rows = 3, cols = 3;
    cv::Mat src = cv::Mat(rows, cols, CV_32FC1, cv::Scalar(100.0f));
    cv::Mat lowpassHi = cv::Mat::zeros(rows, cols, CV_32FC1);
    cv::Mat lowpassLo = cv::Mat::zeros(rows, cols, CV_32FC1);
    cv::Mat dst;

    const double coLow = 0.0, coHigh = 0.5;
    iirFilter(src, dst, lowpassHi, lowpassLo, coLow, coHigh);

    const float loVal = lowpassLo.at<float>(0, 0);
    const bool notZero = loVal > 0.5f;

    check("iirFilter coLow=0 floored: lowpassLo > 0", notZero, "lo=" + std::to_string(loVal));
}

void testOptimalColorBufferSize() {
    struct Case {
        double fps;
        int expected;
    };
    const std::vector<Case> cases = {
        {30.0, 64}, {29.97, 64}, {15.0, 32}, {8.0, 16}, {7.0, 16},
        {0.0, 16}, {60.0, 128}, {1000.0, 2048}
    };

    for (const auto& c : cases) {
        const int result = optimalColorBufferSize(c.fps);
        const bool powerOfTwo = (result & (result - 1)) == 0;
        const bool geqInput = result >= std::max(2 * static_cast<int>(c.fps), 16);
        const bool match = (result == c.expected);

        check("optimalColorBufferSize", match && powerOfTwo && geqInput,
              "fps=" + std::to_string(c.fps) + " -> " + std::to_string(result) +
              " (expect " + std::to_string(c.expected) + ", pow2=" + (powerOfTwo ? "y" : "n") + ")");
    }
}

void testButterworthOrder2() {
    std::vector<double> a, b;
    butterworth(2, 0.5, a, b);

    const bool aSizeOk = (a.size() == 3);
    const bool bSizeOk = (b.size() == 3);
    const bool a0IsOne = closeEnough(a[0], 1.0, 1e-6);
    const bool noNan = !std::isnan(a[1]) && !std::isnan(a[2]) && !std::isnan(b[0]) && !std::isnan(b[1]) && !std::isnan(b[2]);

    check("butterworth order-2 Wn=0.5: a.size()=3", aSizeOk, "size=" + std::to_string(a.size()));
    check("butterworth order-2 Wn=0.5: b.size()=3", bSizeOk, "size=" + std::to_string(b.size()));
    check("butterworth order-2 Wn=0.5: a[0]==1", a0IsOne, "a[0]=" + std::to_string(a[0]));
    check("butterworth order-2 Wn=0.5: no NaN", noNan, "all finite");
}

void testButterworthOrder2Wn01() {
    std::vector<double> a05, b05, a01, b01;
    butterworth(2, 0.5, a05, b05);
    butterworth(2, 0.1, a01, b01);

    const bool a0 = closeEnough(a01[0], 1.0, 1e-6);
    const bool size = (a01.size() == 3);
    const bool noNan = !std::isnan(a01[1]) && !std::isnan(a01[2]);

    check("butterworth order-2 Wn=0.1: a[0]==1", a0, "a[0]=" + std::to_string(a01[0]));
    check("butterworth order-2 Wn=0.1: size=3", size, "size=" + std::to_string(a01.size()));
    check("butterworth order-2 Wn=0.1: no NaN", noNan, "all finite");
}

void testButterworthDegenerateWn() {
    std::vector<double> a0, b0, a1, b1;

    butterworth(2, 0.0, a0, b0);
    const bool wn0Valid = (a0.size() == 3) && (b0.size() == 3);

    butterworth(2, 1.0, a1, b1);
    const bool wn1Valid = (a1.size() == 3) && (b1.size() == 3);

    check("butterworth degenerate Wn=0: valid", wn0Valid, "size(a)=" + std::to_string(a0.size()));
    check("butterworth degenerate Wn=1: valid", wn1Valid, "size(a)=" + std::to_string(a1.size()));
}

void testButterworthOrders() {
    struct Case {
        unsigned int order;
        std::size_t expectedSize;
    };
    const std::vector<Case> cases = {{1, 2}, {2, 3}, {3, 4}};

    for (const auto& c : cases) {
        std::vector<double> a, b;
        butterworth(c.order, 0.5, a, b);
        const bool aOk = (a.size() == c.expectedSize);
        const bool bOk = (b.size() == c.expectedSize);
        const bool a0Ok = (a.size() > 0) && closeEnough(a[0], 1.0, 1e-6);

        check("butterworth order " + std::to_string(c.order) + ": size=" + std::to_string(c.expectedSize),
              aOk && bOk && a0Ok,
              "a.size()=" + std::to_string(a.size()) + " b.size()=" + std::to_string(b.size()));
    }
}

void testIdealFilterSingleChannel() {
    const int rows = 2, cols = 16;
    cv::Mat src = cv::Mat(rows, cols, CV_32FC1, cv::Scalar(100.0f));
    cv::Mat dst;

    idealFilter(src, dst, 1.0, 2.0, 10.0);

    const bool sizeOk = (dst.rows == rows && dst.cols == cols);
    const bool typeOk = (dst.type() == CV_32FC1);

    double minVal, maxVal;
    cv::minMaxLoc(dst, &minVal, &maxVal);
    const bool inRange = (minVal >= -0.01 && maxVal <= 1.01);
    const bool finite = (maxVal < 1e10);

    check("idealFilter single-channel: size match", sizeOk, std::to_string(dst.rows) + "x" + std::to_string(dst.cols));
    check("idealFilter single-channel: type CV_32FC1", typeOk, "type=" + std::to_string(dst.type()));
    check("idealFilter single-channel: output in [0,1]", inRange, "min=" + std::to_string(minVal) + " max=" + std::to_string(maxVal));
    check("idealFilter single-channel: finite", finite, "max=" + std::to_string(maxVal));
}

void testIdealFilterMultiChannel() {
    const int rows = 2, cols = 16;
    cv::Mat src = cv::Mat(rows, cols, CV_32FC3);
    cv::randu(src, -50.0, 50.0);

    cv::Mat dst;
    idealFilter(src, dst, 1.0, 2.0, 10.0);

    const bool sizeOk = (dst.rows == rows && dst.cols == cols && dst.channels() == 3);
    double minVal, maxVal;
    cv::minMaxLoc(dst, &minVal, &maxVal);
    const bool inRange = (minVal >= -0.01 && maxVal <= 1.01);

    check("idealFilter multi-channel: size and channels", sizeOk,
          std::to_string(dst.rows) + "x" + std::to_string(dst.cols) + "x" + std::to_string(dst.channels()));
    check("idealFilter multi-channel: output normalized", inRange,
          "min=" + std::to_string(minVal) + " max=" + std::to_string(maxVal));
}

void testIdealFilterCoLowFloor() {
    const int rows = 2, cols = 16;
    cv::Mat src(rows, cols, CV_32FC1);
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < cols; ++x)
            src.at<float>(y, x) =
                100.0f + 40.0f * static_cast<float>(std::sin(2.0 * CV_PI * 2.0 * x / cols));
    cv::Mat dst;

    idealFilter(src, dst, 0.0, 2.0, 10.0);

    double minVal, maxVal;
    cv::minMaxLoc(dst, &minVal, &maxVal);
    const bool finite = (maxVal < 1e10);
    const bool nonZero = (maxVal > 0.0);

    check("idealFilter coLow=0 floored: finite output", finite, "max=" + std::to_string(maxVal));
    check("idealFilter coLow=0 floored: non-zero output", nonZero, "max=" + std::to_string(maxVal));
}

void testIdealFilterBadFramerate() {
    const int rows = 2, cols = 16;
    cv::Mat src = cv::Mat(rows, cols, CV_32FC1, cv::Scalar(100.0f));
    cv::Mat dst;

    idealFilter(src, dst, 1.0, 2.0, -10.0);

    double minVal, maxVal;
    cv::minMaxLoc(dst, &minVal, &maxVal);
    const bool finite = (minVal > -1e10 && maxVal < 1e10);

    check("idealFilter bad framerate: valid output", finite,
          "min=" + std::to_string(minVal) + " max=" + std::to_string(maxVal));
}

void testRieszTemporalFilterCtor() {
    const std::vector<std::pair<int, int>> lvlSizes = {{32, 32}, {16, 16}, {8, 8}};
    RieszTemporalFilter filt(2.0, 30.0, lvlSizes);

    const bool freqOk = closeEnough(filt.itsFrequency, 2.0, 1e-6);
    const bool fpsOk = closeEnough(filt.itsFramerate, 30.0, 1e-6);
    const bool aSize = (filt.itsA.size() == 3);
    const bool bSize = (filt.itsB.size() == 3);

    check("RieszTemporalFilter ctor: frequency=2.0", freqOk, "freq=" + std::to_string(filt.itsFrequency));
    check("RieszTemporalFilter ctor: framerate=30.0", fpsOk, "fps=" + std::to_string(filt.itsFramerate));
    check("RieszTemporalFilter ctor: itsA.size()=3", aSize, "size=" + std::to_string(filt.itsA.size()));
    check("RieszTemporalFilter ctor: itsB.size()=3", bSize, "size=" + std::to_string(filt.itsB.size()));
}

void testRieszTemporalFilterUpdateFrequency() {
    const std::vector<std::pair<int, int>> lvlSizes = {{32, 32}};
    RieszTemporalFilter filt(2.0, 30.0, lvlSizes);

    const std::vector<double> aOld = filt.itsA;
    filt.updateFrequency(5.0);

    const bool freqUpdated = closeEnough(filt.itsFrequency, 5.0, 1e-6);
    const bool coeffsRecalc = (filt.itsA != aOld);

    check("RieszTemporalFilter updateFrequency: freq updated", freqUpdated,
          "freq=" + std::to_string(filt.itsFrequency));
    check("RieszTemporalFilter updateFrequency: coeffs recalculated", coeffsRecalc, "itsA changed");
}

void testRieszTemporalFilterUpdateFramerate() {
    const std::vector<std::pair<int, int>> lvlSizes = {{32, 32}};
    RieszTemporalFilter filt(2.0, 30.0, lvlSizes);

    const std::vector<double> aOld = filt.itsA;
    filt.updateFramerate(60.0);

    const bool fpsUpdated = closeEnough(filt.itsFramerate, 60.0, 1e-6);
    const bool coeffsRecalc = (filt.itsA != aOld);

    check("RieszTemporalFilter updateFramerate: fps updated", fpsUpdated,
          "fps=" + std::to_string(filt.itsFramerate));
    check("RieszTemporalFilter updateFramerate: coeffs recalculated", coeffsRecalc, "itsA changed");
}

void testRieszTemporalFilterComputeCoefficients() {
    const std::vector<std::pair<int, int>> lvlSizes = {{32, 32}};
    RieszTemporalFilter filt(2.0, 30.0, lvlSizes);

    const bool a0IsOne = closeEnough(filt.itsA[0], 1.0, 1e-6);
    const bool size3 = (filt.itsA.size() == 3);
    const bool noNan = !std::isnan(filt.itsA[1]) && !std::isnan(filt.itsA[2]);

    check("RieszTemporalFilter computeCoefficients: a[0]==1", a0IsOne, "a[0]=" + std::to_string(filt.itsA[0]));
    check("RieszTemporalFilter computeCoefficients: a.size()=3", size3, "size=" + std::to_string(filt.itsA.size()));
    check("RieszTemporalFilter computeCoefficients: no NaN", noNan, "finite coeffs");
}

void testRieszTemporalFilterResetMat() {
    const std::vector<std::pair<int, int>> lvlSizes = {{32, 32}, {16, 16}};
    RieszTemporalFilter filt(2.0, 30.0, lvlSizes);

    std::pair<cv::Mat, cv::Mat> phaseDiff = {
        cv::Mat(32, 32, CV_32FC1, cv::Scalar(0.1f)),
        cv::Mat(32, 32, CV_32FC1, cv::Scalar(0.05f))
    };
    std::pair<cv::Mat, cv::Mat> result;
    filt.IIRTemporalFilter(result, phaseDiff, 0);

    filt.resetMat();

    std::pair<cv::Mat, cv::Mat> phaseDiff2 = {
        cv::Mat(32, 32, CV_32FC1, cv::Scalar(1.0f)),
        cv::Mat(32, 32, CV_32FC1, cv::Scalar(1.0f))
    };
    std::pair<cv::Mat, cv::Mat> result2;
    filt.IIRTemporalFilter(result2, phaseDiff2, 0);

    double minR, maxR;
    cv::minMaxLoc(cos(result2), &minR, &maxR);
    const bool finite = (maxR < 1e10);

    check("RieszTemporalFilter resetMat: output finite after reset", finite,
          "max=" + std::to_string(maxR));
}

void testRieszTemporalFilterIIRTemporalFilter() {
    const std::vector<std::pair<int, int>> lvlSizes = {{32, 32}};
    RieszTemporalFilter filt(2.0, 30.0, lvlSizes);

    std::pair<cv::Mat, cv::Mat> phaseDiff = {
        cv::Mat(32, 32, CV_32FC1, cv::Scalar(1.0f)),
        cv::Mat(32, 32, CV_32FC1, cv::Scalar(0.0f))
    };
    std::pair<cv::Mat, cv::Mat> result;

    filt.IIRTemporalFilter(result, phaseDiff, 0);

    double minC, maxC, minS, maxS;
    cv::minMaxLoc(cos(result), &minC, &maxC);
    cv::minMaxLoc(sin(result), &minS, &maxS);

    const bool cosFinite = (maxC < 1e10 && minC > -1e10);
    const bool sinFinite = (maxS < 1e10 && minS > -1e10);
    const bool resultSizeOk = (cos(result).rows == 32 && cos(result).cols == 32);

    check("RieszTemporalFilter IIRTemporalFilter: cos finite", cosFinite,
          "cos range [" + std::to_string(minC) + ", " + std::to_string(maxC) + "]");
    check("RieszTemporalFilter IIRTemporalFilter: sin finite", sinFinite,
          "sin range [" + std::to_string(minS) + ", " + std::to_string(maxS) + "]");
    check("RieszTemporalFilter IIRTemporalFilter: result size match", resultSizeOk, "32x32");
}

void testRieszTemporalFilterMultiLevel() {
    const std::vector<std::pair<int, int>> lvlSizes = {{64, 64}, {32, 32}};
    RieszTemporalFilter filt(2.0, 30.0, lvlSizes);

    std::pair<cv::Mat, cv::Mat> phaseDiff0 = {
        cv::Mat(64, 64, CV_32FC1, cv::Scalar(1.0f)),
        cv::Mat(64, 64, CV_32FC1, cv::Scalar(0.0f))
    };
    std::pair<cv::Mat, cv::Mat> result0;
    filt.IIRTemporalFilter(result0, phaseDiff0, 0);

    std::pair<cv::Mat, cv::Mat> phaseDiff1 = {
        cv::Mat(32, 32, CV_32FC1, cv::Scalar(0.5f)),
        cv::Mat(32, 32, CV_32FC1, cv::Scalar(0.5f))
    };
    std::pair<cv::Mat, cv::Mat> result1;
    filt.IIRTemporalFilter(result1, phaseDiff1, 1);

    double minC0, maxC0, minC1, maxC1;
    cv::minMaxLoc(cos(result0), &minC0, &maxC0);
    cv::minMaxLoc(cos(result1), &minC1, &maxC1);

    const bool lvl0Ok = (cos(result0).rows == 64 && cos(result0).cols == 64);
    const bool lvl1Ok = (cos(result1).rows == 32 && cos(result1).cols == 32);

    check("RieszTemporalFilter multi-level: lvl 0 size 64x64", lvl0Ok, "actual " +
          std::to_string(cos(result0).rows) + "x" + std::to_string(cos(result0).cols));
    check("RieszTemporalFilter multi-level: lvl 1 size 32x32", lvl1Ok,
          "actual " + std::to_string(cos(result1).rows) + "x" + std::to_string(cos(result1).cols));
}

void testIdealBandpassOperator() {
    const double coLow = 0.84, coHigh = 1.43, fps = 30.0;
    for (int w : {16, 64}) {
        const int npix = 200;
        cv::Mat window(npix, w, CV_32FC1);
        cv::RNG rng(1234 + static_cast<unsigned>(w));
        rng.fill(window, cv::RNG::UNIFORM, 0.f, 255.f);

        cv::Mat ref;
        idealBandpassLinear(window, ref, coLow, coHigh, fps);
        const cv::Mat op = buildIdealBandpassOperator(w, coLow, coHigh, fps);
        cv::Mat viaGemm;
        cv::gemm(window, op, 1.0, cv::noArray(), 0.0, viaGemm);

        cv::Mat diff, refAbs;
        cv::absdiff(viaGemm, ref, diff);
        refAbs = cv::abs(ref);
        double maxDiff = 0.0, refMax = 0.0;
        cv::minMaxLoc(diff, nullptr, &maxDiff);
        cv::minMaxLoc(refAbs, nullptr, &refMax);
        const double relErr = refMax > 1e-6 ? maxDiff / refMax : maxDiff;

        check("bandpass operator is w x w CV_32FC1 (w=" + std::to_string(w) + ")",
              op.rows == w && op.cols == w && op.type() == CV_32FC1, "shape");
        check("gemm(window, G) == idealBandpassLinear(window) (w=" + std::to_string(w) + ")",
              relErr < 1e-3, "rel max-abs diff = " + std::to_string(relErr));
        check("bandpass operator finite (w=" + std::to_string(w) + ")",
              cv::checkRange(op) && cv::checkRange(viaGemm), "no NaN/Inf");
    }
}

} // namespace

int main() {
    std::printf("Running temporal filter test suite...\n\n");

    testIirFilterConstantInput();
    testIirFilterStepResponse();
    testIirFilterInPlace();
    testIirFilterCoLowFloor();
    std::printf("\n");

    testOptimalColorBufferSize();
    std::printf("\n");

    testButterworthOrder2();
    testButterworthOrder2Wn01();
    testButterworthDegenerateWn();
    testButterworthOrders();
    std::printf("\n");

    testIdealFilterSingleChannel();
    testIdealFilterMultiChannel();
    testIdealFilterCoLowFloor();
    testIdealFilterBadFramerate();
    testIdealBandpassOperator();
    std::printf("\n");

    testRieszTemporalFilterCtor();
    testRieszTemporalFilterUpdateFrequency();
    testRieszTemporalFilterUpdateFramerate();
    testRieszTemporalFilterComputeCoefficients();
    testRieszTemporalFilterResetMat();
    testRieszTemporalFilterIIRTemporalFilter();
    testRieszTemporalFilterMultiLevel();
    std::printf("\n");

    std::printf("================================\n");
    std::printf("Total checks: %d\n", g_checks);
    std::printf("Failures: %d\n", g_failures);
    std::printf("================================\n");

    if (g_failures == 0) {
        std::printf("All temporal filter tests PASSED.\n");
        return 0;
    } else {
        std::printf("%d temporal filter test(s) FAILED.\n", g_failures);
        return 1;
    }
}
