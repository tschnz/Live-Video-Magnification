#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "processing/magnification/ComplexMat.hpp"
#include "processing/magnification/MagnifyCore.hpp"
#include "processing/magnification/RieszPyramid.hpp"
#include "processing/magnification/SpatialFilter.hpp"

using namespace livim;

namespace {
int g_checks = 0;
int g_failures = 0;

void check(bool cond, const char* name, const char* detail) {
    ++g_checks;
    if (cond) {
        std::printf("  %s: %s -> ok\n", name, detail);
    } else {
        std::printf("  %s: %s -> FAIL\n", name, detail);
        ++g_failures;
    }
}

void checkPsnr(const cv::Mat& a, const cv::Mat& b, double floor, const char* name,
               const char* detail) {
    const double psnr = cv::PSNR(a, b);
    char buf[100];
    std::snprintf(buf, sizeof(buf), "%s (PSNR=%.1f dB >= %.0f)", detail, psnr, floor);
    check(psnr >= floor, name, buf);
}

cv::Mat makeSyntheticFrame(int idx, cv::Size sz) {
    cv::Mat img(sz, CV_32FC1);
    const double t = static_cast<double>(idx);
    const double shift = 3.0 * std::sin(t * 0.30);
    const double bright = 5.0 * std::sin(t * 0.50);
    for (int y = 0; y < sz.height; ++y) {
        float* row = img.ptr<float>(y);
        for (int x = 0; x < sz.width; ++x) {
            const double v =
                0.5 + 0.3 * std::sin((x + shift) * 0.10) * std::cos(y * 0.08) + bright * 0.01;
            row[x] = static_cast<float>(std::min(1.0, std::max(0.0, v)));
        }
    }
    return img;
}

cv::Mat toUint8(const cv::Mat& f32) {
    cv::Mat u8;
    cv::Mat scaled = f32 * 255.0;
    scaled.convertTo(u8, CV_8UC1);
    return u8;
}

void testCalculateMaxLevels() {
    std::printf("\ncalculateMaxLevels:\n");

    check(calculateMaxLevels(cv::Size(5, 5)) == 0, "calculateMaxLevels", "5x5 -> 0");
    check(calculateMaxLevels(cv::Size(6, 6)) == 1, "calculateMaxLevels", "6x6 -> 1");
    check(calculateMaxLevels(cv::Size(10, 10)) == 1, "calculateMaxLevels", "10x10 -> 1");
    check(calculateMaxLevels(cv::Size(20, 20)) == 2, "calculateMaxLevels", "20x20 -> 2");
    check(calculateMaxLevels(cv::Size(100, 100)) == 5, "calculateMaxLevels", "100x100 -> 5");
    check(calculateMaxLevels(cv::Size(1, 1)) == 0, "calculateMaxLevels", "1x1 -> 0");

    check(calculateMaxLevels(cv::Size(65, 65)) == 4, "calculateMaxLevels", "65x65 -> 4");
}

void testGaussianPyramid() {
    std::printf("\nbuildGaussPyr / collapseGaussPyr:\n");

    const double psnrFloor = 20.0;

    {
        cv::Mat src = makeSyntheticFrame(0, cv::Size(64, 64));
        std::vector<cv::Mat> pyr;
        buildGaussPyr(src, 3, pyr);

        check(pyr.size() == 3, "buildGaussPyr", "64x64 @ 3 levels -> 3 matrices");
        check(pyr[0].size() == cv::Size(32, 32), "buildGaussPyr", "level 0: 32x32");
        check(pyr[1].size() == cv::Size(16, 16), "buildGaussPyr", "level 1: 16x16");
        check(pyr[2].size() == cv::Size(8, 8), "buildGaussPyr", "level 2: 8x8");

        cv::Mat collapsed;
        collapseGaussPyr(pyr[2], 3, src.size(), collapsed);
        checkPsnr(toUint8(src), toUint8(collapsed), psnrFloor, "collapseGaussPyr",
                  "64x64 collapse");
    }

    {
        cv::Mat src = makeSyntheticFrame(0, cv::Size(65, 65));
        std::vector<cv::Mat> pyr;
        buildGaussPyr(src, 3, pyr);

        check(pyr.size() == 3, "buildGaussPyr", "65x65 @ 3 levels -> 3 matrices");
        check(pyr[0].size() == cv::Size(33, 33), "buildGaussPyr", "level 0: 33x33 (odd)");
        check(pyr[1].size() == cv::Size(17, 17), "buildGaussPyr", "level 1: 17x17 (odd)");
        check(pyr[2].size() == cv::Size(9, 9), "buildGaussPyr", "level 2: 9x9 (odd)");
    }
}

void testLaplacianPyramid() {
    std::printf("\nbuildLaplacePyr / collapseLaplacePyr:\n");

    const double psnrFloor = 55.0;

    {
        cv::Mat src = makeSyntheticFrame(0, cv::Size(64, 64));
        std::vector<cv::Mat> pyr;
        buildLaplacePyr(src, 3, pyr);

        check(pyr.size() == 4, "buildLaplacePyr", "64x64 @ 3 levels -> 4 matrices (3 detail + residual)");
        check(pyr[0].size() == cv::Size(64, 64), "buildLaplacePyr", "detail 0: 64x64");
        check(pyr[1].size() == cv::Size(32, 32), "buildLaplacePyr", "detail 1: 32x32");
        check(pyr[2].size() == cv::Size(16, 16), "buildLaplacePyr", "detail 2: 16x16");
        check(pyr[3].size() == cv::Size(8, 8), "buildLaplacePyr", "residual: 8x8");

        cv::Mat collapsed;
        collapseLaplacePyr(pyr, 3, collapsed);
        checkPsnr(toUint8(src), toUint8(collapsed), psnrFloor, "collapseLaplacePyr",
                  "64x64 round-trip");
    }

    {
        cv::Mat src = makeSyntheticFrame(0, cv::Size(65, 65));
        std::vector<cv::Mat> pyr;
        buildLaplacePyr(src, 3, pyr);

        check(pyr.size() == 4, "buildLaplacePyr", "65x65 @ 3 levels -> 4 matrices");
        check(pyr[0].size() == cv::Size(65, 65), "buildLaplacePyr", "detail 0: 65x65 (odd)");
        check(pyr[1].size() == cv::Size(33, 33), "buildLaplacePyr", "detail 1: 33x33 (odd)");
        check(pyr[2].size() == cv::Size(17, 17), "buildLaplacePyr", "detail 2: 17x17 (odd)");
        check(pyr[3].size() == cv::Size(9, 9), "buildLaplacePyr", "residual: 9x9 (odd)");

        cv::Mat collapsed;
        collapseLaplacePyr(pyr, 3, collapsed);
        checkPsnr(toUint8(src), toUint8(collapsed), psnrFloor, "collapseLaplacePyr",
                  "65x65 odd-dimension round-trip");
    }
}

void testTemporalWindow() {
    std::printf("\nimg2tempMat / tempMat2img:\n");

    {
        cv::Mat frame = makeSyntheticFrame(0, cv::Size(8, 8));
        cv::Mat dst;
        img2tempMat(frame, dst, 2);

        check(dst.cols == 1, "img2tempMat", "first frame -> 1 column");
        check(dst.rows == 64, "img2tempMat", "first frame -> (H*W=64) rows");
    }

    {
        cv::Mat frame1 = makeSyntheticFrame(0, cv::Size(8, 8));
        cv::Mat frame2 = makeSyntheticFrame(1, cv::Size(8, 8));
        cv::Mat dst;
        img2tempMat(frame1, dst, 2);
        img2tempMat(frame2, dst, 2);

        check(dst.cols == 2, "img2tempMat", "second frame -> 2 columns");
    }

    {
        cv::Mat frame1 = makeSyntheticFrame(0, cv::Size(8, 8));
        cv::Mat frame2 = makeSyntheticFrame(1, cv::Size(8, 8));
        cv::Mat frame3 = makeSyntheticFrame(2, cv::Size(8, 8));
        cv::Mat dst;
        img2tempMat(frame1, dst, 2);
        img2tempMat(frame2, dst, 2);
        img2tempMat(frame3, dst, 2);

        check(dst.cols == 2, "img2tempMat", "third frame with maxImages=2 -> 2 columns (trimmed)");
    }

    {
        cv::Mat frame1 = makeSyntheticFrame(0, cv::Size(8, 8));
        cv::Mat frame2 = makeSyntheticFrame(1, cv::Size(8, 8));
        cv::Mat frame3 = makeSyntheticFrame(2, cv::Size(8, 8));
        cv::Mat dst;
        img2tempMat(frame1, dst, 0);
        img2tempMat(frame2, dst, 0);
        img2tempMat(frame3, dst, 0);

        check(dst.cols == 3, "img2tempMat", "maxImages=0 -> 3 columns (no trim)");
    }

    {
        cv::Mat frame1 = makeSyntheticFrame(0, cv::Size(8, 8));
        cv::Mat frame2 = makeSyntheticFrame(1, cv::Size(8, 8));
        cv::Mat frame3 = makeSyntheticFrame(2, cv::Size(8, 8));
        cv::Mat dst;
        img2tempMat(frame1, dst, 4);
        img2tempMat(frame2, dst, 4);
        img2tempMat(frame3, dst, 4);

        cv::Mat extracted;
        tempMat2img(dst, 1, cv::Size(8, 8), extracted);

        check(extracted.size() == cv::Size(8, 8), "tempMat2img", "column extraction -> 8x8");
        check(extracted.type() == CV_32FC1, "tempMat2img", "type preserved");
    }
}

void testSubsample() {
    std::printf("\nsubsample:\n");

    cv::Mat img = makeSyntheticFrame(0, cv::Size(9, 9));
    cv::Mat out = subsample(img);

    const int expectedRows = 9 / 2 + (9 % 2);
    const int expectedCols = 9 / 2 + (9 % 2);
    check(out.rows == expectedRows && out.cols == expectedCols, "subsample", "9x9 -> 5x5");

    bool valid = true;
    for (int y = 0; y < out.rows; ++y)
        for (int x = 0; x < out.cols; ++x)
            if (out.at<float>(y, x) != img.at<float>(2 * y, 2 * x)) valid = false;
    check(valid, "subsample", "out[y,x] == in[2y,2x] exact gather");
}

void testInjectZerosEven() {
    std::printf("\ninjectZerosEven:\n");

    cv::Mat img = makeSyntheticFrame(0, cv::Size(5, 5));
    cv::Mat out = injectZerosEven(img);

    check(out.size() == img.size(), "injectZerosEven", "5x5 -> 5x5 (same size)");

    bool valid = true;
    for (int y = 0; y < 5; ++y) {
        for (int x = 0; x < 5; ++x) {
            float expected = (y % 2 == 0 && x % 2 == 0) ? img.at<float>(y, x) : 0.0f;
            if (std::fabs(out.at<float>(y, x) - expected) > 1e-6f) valid = false;
        }
    }
    check(valid, "injectZerosEven", "even-even positions preserved, rest zeroed");
}

void testRieszPyramidLevel() {
    std::printf("\nRieszPyramidLevel (build, phase difference, amplitude):\n");

    {
        cv::Mat octave = makeSyntheticFrame(0, cv::Size(32, 32));
        RieszPyramidLevel level;
        level.build(octave);

        check(level.itsLowpass.size() == cv::Size(32, 32), "RieszPyramidLevel::build",
              "lowpass stored");
        check(!real(level.itsRiesz).empty(), "RieszPyramidLevel::build", "Riesz real non-empty");
        check(!imag(level.itsRiesz).empty(), "RieszPyramidLevel::build", "Riesz imag non-empty");
    }

    {
        cv::Mat octave1 = makeSyntheticFrame(0, cv::Size(32, 32));
        cv::Mat octave2 = makeSyntheticFrame(1, cv::Size(32, 32));

        RieszPyramidLevel level1, level2;
        level1.build(octave1);
        level2.build(octave2);
        level2.computePhaseDifferenceAndAmplitude(level1);

        check(!cos(level2.itsPhaseDiff).empty(), "RieszPyramidLevel::computePhaseDifferenceAndAmplitude",
              "phase diff cos non-empty");
        check(!sin(level2.itsPhaseDiff).empty(), "RieszPyramidLevel::computePhaseDifferenceAndAmplitude",
              "phase diff sin non-empty");
        check(!level2.itsAmplitude.empty(), "RieszPyramidLevel::computePhaseDifferenceAndAmplitude",
              "amplitude non-empty");
        check(!level2.itsAmplitudeBlurred.empty(),
              "RieszPyramidLevel::computePhaseDifferenceAndAmplitude", "amplitude blurred non-empty");
    }
}

void testRieszPyramid() {
    std::printf("\nRieszPyramid (init, buildPyramid, getSizes):\n");

    const double psnrFloor = 45.0;

    {
        cv::Mat frame = makeSyntheticFrame(0, cv::Size(64, 64));
        RieszPyramid pyr;
        pyr.init(frame, 4);

        check(pyr.numLevels == 4, "RieszPyramid::init", "numLevels = 4");
        check(pyr.pyrLevels.size() == 4, "RieszPyramid::init", "pyrLevels.size() = 4");
    }

    {
        cv::Mat frame = makeSyntheticFrame(0, cv::Size(64, 64));
        RieszPyramid pyr;
        pyr.init(frame, 3);

        const auto sizes = pyr.getSizes();
        check(sizes.size() == 3, "RieszPyramid::getSizes", "3 levels -> 3 size pairs");
        check(sizes[0].first > 0 && sizes[0].second > 0, "RieszPyramid::getSizes",
              "height and width positive");
    }

    {
        cv::Mat frame = makeSyntheticFrame(0, cv::Size(64, 64));
        RieszPyramid pyr;
        pyr.init(frame, 3);
        pyr.buildPyramid(frame);

        cv::Mat collapsed = pyr.collapsePyramid();

        check(collapsed.size() == frame.size(), "RieszPyramid::collapsePyramid", "output size matches input");
        checkPsnr(toUint8(frame), toUint8(collapsed), psnrFloor, "RieszPyramid::collapsePyramid",
                  "64x64 round-trip reconstruction");
    }

    {
        cv::Mat frame1 = makeSyntheticFrame(0, cv::Size(32, 32));
        cv::Mat frame2 = makeSyntheticFrame(1, cv::Size(32, 32));

        RieszPyramid pyr1, pyr2;
        pyr1.init(frame1, 2);
        pyr1.buildPyramid(frame1);

        pyr2.init(frame2, 2);
        pyr2.buildPyramid(frame2);

        pyr2.copyPriorStateFrom(pyr1);

        bool equal = true, separate = true;
        for (int i = 0; i < pyr2.numLevels - 1; ++i) {
            const RieszPyramidLevel& from = pyr1.pyrLevels[i];
            const RieszPyramidLevel& to = pyr2.pyrLevels[i];
            equal = equal && cv::norm(from.itsLowpass, to.itsLowpass, cv::NORM_INF) == 0.0 &&
                    cv::norm(real(from.itsRiesz), real(to.itsRiesz), cv::NORM_INF) == 0.0 &&
                    cv::norm(imag(from.itsRiesz), imag(to.itsRiesz), cv::NORM_INF) == 0.0;
            separate = separate && from.itsLowpass.data != to.itsLowpass.data;
        }
        check(equal, "RieszPyramid::copyPriorStateFrom", "lowpass and Riesz planes equal the source");
        check(separate, "RieszPyramid::copyPriorStateFrom", "planes do not share memory");
    }
}

cv::Mat grating(double shift, cv::Size size) {
    cv::Mat img(size, CV_32FC1);
    for (int y = 0; y < size.height; ++y)
        for (int x = 0; x < size.width; ++x)
            img.at<float>(y, x) = static_cast<float>(0.5 + 0.1 * std::sin((x - shift) * 0.8));
    return img;
}

void testSmallPhase() {
    std::printf("\nPhase of sub-pixel motion:\n");

    // acos() of a normalized product rounds phases below about 3e-4 to zero in float.
    const cv::Size size(64, 64);
    for (const double shift : {1e-1, 1e-2, 1e-3, 1e-4}) {
        RieszPyramid prior, cur;
        prior.init(grating(0.0, size), 3);
        cur.init(grating(shift, size), 3);
        cur.computePhaseDifferenceAndAmplitude(prior);

        const cv::Rect center(16, 16, 32, 32);
        const CompExpMat& pd = cur.pyrLevels[0].itsPhaseDiff;
        cv::Mat mag;
        cv::magnitude(cos(pd)(center), sin(pd)(center), mag);
        const double expected = 0.8 * shift;
        const double ratio = cv::mean(mag)[0] / expected;
        char detail[100];
        std::snprintf(detail, sizeof(detail), "%g px shift, measured/expected = %.3f", shift, ratio);
        check(ratio > 0.8 && ratio < 1.2, "phaseDifference", detail);
    }
}

void testFlatRegions() {
    std::printf("\nFlat regions:\n");

    // Zero amplitude everywhere makes every division in the phase path 0/0.
    const cv::Mat black = cv::Mat::zeros(64, 64, CV_32FC1);
    RieszPyramid prior, cur;
    prior.init(black, 3);
    cur.init(black, 3);
    cur.computePhaseDifferenceAndAmplitude(prior);
    for (auto& level : cur.pyrLevels) {
        if (cos(level.itsPhaseDiff).empty()) continue;
        cos(level.itsPhaseDiff).copyTo(cos(level.itsLowpassIIR));
        sin(level.itsPhaseDiff).copyTo(sin(level.itsLowpassIIR));
        cos(level.itsPhaseDiff).copyTo(cos(level.itsHighpassIIR));
        sin(level.itsPhaseDiff).copyTo(sin(level.itsHighpassIIR));
    }
    cur.amplify(50.0, 1.5);
    const cv::Mat out = cur.collapsePyramid();
    check(cv::checkRange(out) && cv::norm(out, cv::NORM_INF) == 0.0, "amplify",
          "black stays black, no NaN");
}

void testStaticAfterReset() {
    std::printf("\nStatic input after a reset:\n");

    // A prior pyramid without its Riesz planes looks like a large phase jump on the second frame.
    cv::Mat frame = toUint8(makeSyntheticFrame(0, cv::Size(96, 64)));
    MagnificationParams p;
    p.mode = MagnificationMode::Phase;
    p.amplification = 50.0;
    p.coWavelength = 50.0;
    p.coLow = 1.0;
    p.coHigh = 5.0;
    p.framerate = 30.0;

    magcore::RieszState state;
    double worst = 0.0;
    int processed = 0;
    for (int i = 0; i < 12; ++i) {
        cv::Mat out;
        PixelFormat fmt;
        if (!magcore::magnifyRiesz(frame, p, 3, 1, state, out, fmt)) continue;
        ++processed;
        worst = std::max(worst, cv::norm(frame, out, cv::NORM_INF));
    }
    char detail[100];
    std::snprintf(detail, sizeof(detail), "max deviation from the input = %g levels", worst);
    check(processed == 11 && worst <= 5.0, "magnifyRiesz", detail);
}

} // namespace

int main() {
    std::printf("Spatial Filter Pyramid Tests\n");

    testCalculateMaxLevels();
    testGaussianPyramid();
    testLaplacianPyramid();
    testTemporalWindow();
    testSubsample();
    testInjectZerosEven();
    testRieszPyramidLevel();
    testRieszPyramid();
    testSmallPhase();
    testFlatRegions();
    testStaticAfterReset();

    std::printf("\n");
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    if (g_failures == 0) {
        std::printf("All spatial filter pyramid tests passed.\n");
        return 0;
    }
    std::fprintf(stderr, "FAILED: %d spatial filter pyramid test(s) failed.\n", g_failures);
    return 1;
}
