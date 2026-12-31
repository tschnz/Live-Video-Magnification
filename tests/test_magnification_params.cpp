#include <cmath>
#include <cstdio>
#include <string>

#include "processing/ConfigArgs.hpp"
#include "processing/MagnificationParamsUi.hpp"

namespace {
int g_failures = 0;

void checkClose(double a, double b, const std::string& what) {
    if (std::fabs(a - b) > 1e-9) {
        std::fprintf(stderr, "FAIL: %s: %.12g != %.12g\n", what.c_str(), a, b);
        ++g_failures;
    }
}

void checkEq(long long a, long long b, const std::string& what) {
    if (a != b) {
        std::fprintf(stderr, "FAIL: %s: %lld != %lld\n", what.c_str(), a, b);
        ++g_failures;
    }
}

void testRoundTrip(livim::MagnificationMode mode, const char* label) {
    livim::MagUiValues ui = livim::defaultsFor(mode);
    ui.captureFps = 59.94;
    const livim::MagUiValues back = livim::toUi(livim::toParams(ui));
    checkEq(static_cast<long long>(back.mode), static_cast<long long>(ui.mode),
            std::string(label) + " mode");
    checkEq(back.amplification, ui.amplification, std::string(label) + " amplification");
    checkEq(back.levels, ui.levels, std::string(label) + " levels");
    checkEq(back.chroma, ui.chroma, std::string(label) + " chroma");
    checkClose(back.wavelength, ui.wavelength, std::string(label) + " wavelength");
    checkClose(back.lowHz, ui.lowHz, std::string(label) + " low");
    checkClose(back.highHz, ui.highHz, std::string(label) + " high");
    checkClose(back.captureFps, ui.captureFps, std::string(label) + " captureFps");
}

} // namespace

int main() {
    using namespace livim;

    testRoundTrip(MagnificationMode::Laplace, "laplace");
    testRoundTrip(MagnificationMode::Phase, "phase");
    testRoundTrip(MagnificationMode::Color, "color");

    {
        long long mismatches = 0;
        for (int chroma = 0; chroma <= 100; ++chroma) {
            MagUiValues ui = defaultsFor(MagnificationMode::Laplace);
            ui.chroma = chroma;
            mismatches += toUi(toParams(ui)).chroma != chroma;
        }
        checkEq(mismatches, 0, "every chroma percentage round-trips");
    }

    {
        const double pairs[][2] = {{0.5, 30.0}, {1.0, 30.0}, {2.5, 30.0}, {1.43, 59.94}, {7.0, 240.0}};
        for (const auto& pr : pairs) {
            const double hz = pr[0], fps = pr[1];
            const double blend = motionHzToBlend(hz, fps);
            checkClose(motionBlendToHz(blend, fps), hz, "motion Hz<->blend round-trip");
            checkClose(blend, 1.0 - std::exp(-6.283185307179586 * hz / fps),
                       "motion Hz->blend formula");
        }
        checkClose(motionHzToBlend(15.0, 30.0), 1.0 - std::exp(-3.14159265358979323846),
                   "motion blend at Nyquist");
        checkClose(motionHzToBlend(0.0, 30.0), 0.0, "motion 0 Hz -> 0 blend");
    }

    {
        MagUiValues m = defaultsFor(MagnificationMode::Laplace);
        m.captureFps = 30.0;
        m.wavelength = 50.0;
        m.lowHz = 1.0;
        m.highHz = 2.5;
        m.chroma = 30;
        const MagnificationParams p = toParams(m);
        checkClose(p.coWavelength, 500.0, "laplace coWavelength (=%*10)");
        checkClose(p.coLow, motionHzToBlend(1.0, 30.0), "laplace coLow (Hz->blend)");
        checkClose(p.coHigh, motionHzToBlend(2.5, 30.0), "laplace coHigh (Hz->blend)");
        checkClose(p.chromAttenuation, 0.30, "laplace chroma (=%/100)");
    }
    {
        MagUiValues r = defaultsFor(MagnificationMode::Phase);
        r.wavelength = 50.0;
        r.lowHz = 1.0;
        r.highHz = 5.0;
        const MagnificationParams p = toParams(r);
        checkClose(p.coWavelength, 50.0, "phase coWavelength (=100-ui)");
        checkClose(p.coLow, 1.0, "phase coLow (Hz)");
        checkClose(p.coHigh, 5.0, "phase coHigh (Hz)");
    }
    {
        MagUiValues c = defaultsFor(MagnificationMode::Color);
        const MagnificationParams p = toParams(c);
        checkClose(p.coLow, c.lowHz, "color coLow (Hz verbatim)");
        checkClose(p.coHigh, c.highHz, "color coHigh (Hz verbatim)");
    }

    {
        MagnificationParams p;
        p.mode = MagnificationMode::None;
        checkEq(static_cast<long long>(toUi(p).mode),
                static_cast<long long>(MagnificationMode::Laplace), "None -> Laplace in UI");
    }

    {
        ProcessorConfig cfg;
        cfg.magnification = toParams(defaultsFor(MagnificationMode::Laplace));
        cfg.preprocess.downscale = 2;
        cfg.preprocess.roiMode = RoiMode::Process;
        cfg.preprocess.roiW = 0.5f;
        const std::string want = "--mode laplace --amplification 20 --wavelength 50 --low 1 --high 5 --chroma 0 "
                                 "--levels 4 --capture-fps 30 --downscale 2 --roi 0,0,0.5,1 --roi-mode process";
        const std::string got = configArgs(cfg);
        if (got != want) {
            std::fprintf(stderr, "FAIL: configArgs: %s\n", got.c_str());
            ++g_failures;
        }
    }

    if (g_failures == 0) {
        std::printf("All magnification-param mapping tests passed.\n");
        return 0;
    }
    std::fprintf(stderr, "%d magnification-param mapping test(s) failed.\n", g_failures);
    return 1;
}
