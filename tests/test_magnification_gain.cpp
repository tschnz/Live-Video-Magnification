#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <tuple>
#include <vector>

#include <opencv2/core.hpp>

#include "core/Frame.hpp"
#include "core/GpuSupport.hpp"
#include "processing/ChainBuilder.hpp"
#include "processing/MagnificationParamsUi.hpp"
#include "processing/magnification/MagnifyCore.hpp"

// Synthetic scenes with a known motion or colour change, magnified through the export chain.

using namespace livim;

namespace {

constexpr double kFps = 30.0;
constexpr double kPeriodPx = 24.0;
const cv::Size kSize{192, 144};

int g_failures = 0;

void check(bool pass, const char* engine, const char* what, const char* detail) {
    std::printf("  [%s] %s: %s -> %s\n", engine, what, detail, pass ? "ok" : "FAIL");
    if (!pass) ++g_failures;
}

cv::Mat grating(double shiftPx) {
    cv::Mat img(kSize, CV_8UC3);
    cv::RNG dither(7);
    for (int y = 0; y < img.rows; ++y)
        for (int x = 0; x < img.cols; ++x) {
            const double v = 128.0 + 60.0 * std::sin(2.0 * CV_PI * (x - shiftPx) / kPeriodPx);
            // Dither, so motion below one grey level survives the 8-bit rounding.
            img.at<cv::Vec3b>(y, x) =
                cv::Vec3b::all(cv::saturate_cast<uchar>(std::floor(v + dither.uniform(0.0, 1.0))));
        }
    return img;
}

cv::Mat flat(double level) {
    cv::Mat img(kSize, CV_8UC3);
    cv::RNG dither(7);
    for (int y = 0; y < img.rows; ++y)
        for (int x = 0; x < img.cols; ++x)
            img.at<cv::Vec3b>(y, x) =
                cv::Vec3b::all(cv::saturate_cast<uchar>(std::floor(level + dither.uniform(0.0, 1.0))));
    return img;
}

// Position of the grating, from the phase of its spatial frequency.
double gratingShift(const cv::Mat& img) {
    double re = 0.0, im = 0.0;
    for (int y = 40; y < img.rows - 40; ++y)
        for (int x = 48; x < 48 + 4 * static_cast<int>(kPeriodPx); ++x) {
            const double a = 2.0 * CV_PI * x / kPeriodPx;
            const double v = img.at<cv::Vec3b>(y, x)[1];
            re += v * std::sin(a);
            im += v * std::cos(a);
        }
    return -std::atan2(im, re) * kPeriodPx / (2.0 * CV_PI);
}

double centreLevel(const cv::Mat& img) {
    return cv::mean(img(cv::Rect(48, 40, 96, 64)))[1];
}

class Engine {
public:
    Engine(PipelineMode pipeline, MagUiValues ui)
        : chain_(insertSpaceBoundaries(buildProcessors(pipeline), MemSpace::Cpu)) {
        ui.captureFps = kFps;
        cfg_.magnification = toParams(ui);
    }

    cv::Mat process(const cv::Mat& bgr) {
        auto f = std::make_shared<Frame>();
        f->seq = seq_++;
        f->width = bgr.cols;
        f->height = bgr.rows;
        f->cpu = bgr;
        FrameRef original;
        return runChainOnce(chain_, f, cfg_, original)->cpu;
    }

private:
    std::vector<std::unique_ptr<IProcessor>> chain_;
    ProcessorConfig cfg_;
    std::uint64_t seq_ = 0;
};

// Least-squares gain of `out` against `in` over whole periods, with any phase lag.
struct Gain {
    double magnitude, lagDeg;
};
Gain gainAt(const std::vector<double>& in, const std::vector<double>& out, double hz) {
    auto fit = [hz](const std::vector<double>& v) {
        cv::Vec2d s(0.0, 0.0);
        for (std::size_t i = 0; i < v.size(); ++i) {
            const double a = 2.0 * CV_PI * hz * static_cast<double>(i) / kFps;
            s += cv::Vec2d(v[i] * std::cos(a), v[i] * std::sin(a));
        }
        return s;
    };
    const cv::Vec2d a = fit(in), b = fit(out);
    double lag = (std::atan2(b[1], b[0]) - std::atan2(a[1], a[0])) * 180.0 / CV_PI;
    lag = std::remainder(lag, 360.0);
    return {cv::norm(b) / cv::norm(a), lag};
}

void testStaticScene(PipelineMode pipeline, const char* engine) {
    for (const auto& [mode, name, tolerance] :
         {std::tuple{MagnificationMode::Laplace, "static scene, laplace", 1.0},
          std::tuple{MagnificationMode::Phase, "static scene, phase", 4.0},
          std::tuple{MagnificationMode::Color, "static scene, color", 1.0}}) {
        Engine magnify(pipeline, defaultsFor(mode));
        const cv::Mat scene = grating(0.0);
        double worst = 0.0;
        for (int i = 0; i < 70; ++i)
            worst = std::max(worst, cv::norm(magnify.process(scene), scene, cv::NORM_INF));
        char detail[64];
        std::snprintf(detail, sizeof(detail), "largest change %.0f levels", worst);
        check(worst <= tolerance, engine, name, detail);
    }
}

void testMotionGain(PipelineMode pipeline, const char* engine) {
    MagUiValues phase = defaultsFor(MagnificationMode::Phase);
    phase.amplification = 20;
    MagUiValues laplace = defaultsFor(MagnificationMode::Laplace);
    laplace.amplification = 10;
    laplace.wavelength = 0.0;
    for (const auto& [ui, name, minGain, maxGain] :
         {std::tuple{phase, "motion gain, phase x20", 15.0, 25.0},
          std::tuple{laplace, "motion gain, laplace x10", 4.0, 14.0}}) {
        Engine magnify(pipeline, ui);
        const double hz = 2.0;
        std::vector<double> in, out;
        for (int i = 0; i < 120; ++i) {
            const cv::Mat frame = grating(0.05 * std::sin(2.0 * CV_PI * hz * i / kFps));
            const cv::Mat result = magnify.process(frame);
            if (i < 60) continue;
            in.push_back(gratingShift(frame));
            out.push_back(gratingShift(result));
        }
        const Gain g = gainAt(in, out, hz);
        char detail[96];
        std::snprintf(detail, sizeof(detail), "%.1f, lag %.0f deg", g.magnitude, g.lagDeg);
        check(g.magnitude > minGain && g.magnitude < maxGain && std::fabs(g.lagDeg) < 60.0, engine, name,
              detail);
    }
}

// The reference amplifies levels below the cutoff wavelength by a negative factor.
void testNoReversedMotion(const char* engine) {
    double lowest = 1e9;
    for (double wavelength : {0.0, 100.0, 500.0, 1000.0})
        for (int levels = 2; levels <= 7; ++levels)
            for (int level = 0; level <= levels; ++level) {
                MagnificationParams p;
                p.amplification = 20.0;
                p.coWavelength = wavelength;
                lowest = std::min(lowest, magcore::motionLevelGain(p, level, levels, {640, 360}));
            }
    char detail[64];
    std::snprintf(detail, sizeof(detail), "lowest level gain %.2f", lowest);
    check(lowest >= 0.0, engine, "laplace never reverses motion", detail);
}

void testColorGain(PipelineMode pipeline, const char* engine) {
    MagUiValues ui = defaultsFor(MagnificationMode::Color);
    ui.amplification = 50;
    // 60, 70 and 80 beats per minute; 70 lies between two bins of the window's DFT.
    for (const int bpm : {60, 70, 80}) {
        const double hz = bpm / 60.0;
        Engine magnify(pipeline, ui);
        std::vector<double> in, out;
        for (int i = 0; i < 80 + 180; ++i) {
            const cv::Mat frame = flat(100.0 + 0.5 * std::sin(2.0 * CV_PI * hz * i / kFps));
            const cv::Mat result = magnify.process(frame);
            if (i < 80) continue;
            in.push_back(centreLevel(frame));
            out.push_back(centreLevel(result));
        }
        const Gain g = gainAt(in, out, hz);
        char name[48], detail[96];
        std::snprintf(name, sizeof(name), "color gain x50, %d bpm", bpm);
        std::snprintf(detail, sizeof(detail), "%.1f, lag %.0f deg", g.magnitude, g.lagDeg);
        check(g.magnitude > 45.0 && g.magnitude < 65.0 && std::fabs(g.lagDeg) < 40.0, engine, name, detail);
    }
}

void runAll(PipelineMode pipeline, const char* engine) {
    testStaticScene(pipeline, engine);
    testMotionGain(pipeline, engine);
    testColorGain(pipeline, engine);
}

} // namespace

int main() {
    testNoReversedMotion("both");
    runAll(PipelineMode::Cpu, "cpu");
    if (hasUsableWebGpu()) runAll(PipelineMode::Gpu, "gpu");
    else std::printf("  no usable WebGPU device, GPU engine not tested\n");
    std::printf("%s\n", g_failures == 0 ? "magnification gain: all checks passed." : "magnification gain: FAILURES.");
    return g_failures == 0 ? 0 : 1;
}
