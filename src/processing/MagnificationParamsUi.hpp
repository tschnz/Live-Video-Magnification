#pragma once

#include <algorithm>
#include <cmath>

#include "processing/IProcessor.hpp"

namespace livim {

// The only mapping between UI and algorithm units, so that exports match the preview.
struct MagUiValues {
    MagnificationMode mode = MagnificationMode::Laplace;
    int    amplification = 20;
    double wavelength = 50.0;
    double lowHz = 1.0;
    double highHz = 2.5;
    int    chroma = 0;
    int    levels = 4;
    double captureFps = 30.0;
};

// Cutoff of an exponential moving average: blend = 1 - exp(-2*pi*fc/fps).
inline constexpr double kTwoPi = 6.283185307179586;

inline double motionHzToBlend(double hz, double fps) {
    if (fps <= 0.0) fps = 30.0;
    if (hz <= 0.0) return 0.0;
    const double a = 1.0 - std::exp(-kTwoPi * hz / fps);
    return std::clamp(a, 0.0, 0.999999); // 1 - a must stay above 0
}

inline double motionBlendToHz(double blend, double fps) {
    if (fps <= 0.0) fps = 30.0;
    blend = std::clamp(blend, 0.0, 0.999999);
    if (blend <= 0.0) return 0.0;
    return -(fps / kTwoPi) * std::log(1.0 - blend);
}

inline MagUiValues defaultsFor(MagnificationMode mode) {
    MagUiValues v;
    v.mode = mode;
    switch (mode) {
    case MagnificationMode::Color:
        v.amplification = 50;
        v.lowHz = 0.84;
        v.highHz = 1.43;
        v.levels = 4;
        break;
    case MagnificationMode::Phase:
        v.amplification = 50;
        v.wavelength = 50.0;
        v.lowHz = 1.0;
        v.highHz = 5.0;
        v.levels = 5;
        break;
    case MagnificationMode::Laplace:
    case MagnificationMode::None:
        v.amplification = 20;
        v.wavelength = 50.0;
        v.lowHz = 1.0;
        v.highHz = 5.0;
        v.chroma = 0;
        v.levels = 4;
        break;
    }
    return v;
}

inline MagnificationParams toParams(const MagUiValues& v) {
    MagnificationParams p;
    p.mode = v.mode;
    p.amplification = v.amplification;
    p.levels = v.levels;
    p.framerate = v.captureFps;
    switch (v.mode) {
    case MagnificationMode::Color:
        p.coWavelength = 0.0;
        p.coLow = v.lowHz;
        p.coHigh = v.highHz;
        p.chromAttenuation = 0.0;
        break;
    case MagnificationMode::Laplace:
        p.coWavelength = v.wavelength * 10.0;
        p.coLow = motionHzToBlend(v.lowHz, v.captureFps);
        p.coHigh = motionHzToBlend(v.highHz, v.captureFps);
        p.chromAttenuation = v.chroma / 100.0;
        break;
    case MagnificationMode::Phase:
        p.coWavelength = 100.0 - v.wavelength; // inverted, so the slider works in the same direction as for Laplace
        p.coLow = v.lowHz;
        p.coHigh = v.highHz;
        p.chromAttenuation = 0.0;
        break;
    case MagnificationMode::None:
        break;
    }
    return p;
}

inline MagUiValues toUi(const MagnificationParams& p) {
    MagUiValues v;
    // None is not a UI choice.
    v.mode = p.mode == MagnificationMode::None ? MagnificationMode::Laplace : p.mode;
    v.amplification = static_cast<int>(std::lround(p.amplification));
    v.levels = p.levels;
    v.captureFps = p.framerate;
    switch (v.mode) {
    case MagnificationMode::Color:
        v.lowHz = p.coLow;
        v.highHz = p.coHigh;
        break;
    case MagnificationMode::Laplace:
        v.wavelength = p.coWavelength / 10.0;
        v.lowHz = motionBlendToHz(p.coLow, p.framerate);
        v.highHz = motionBlendToHz(p.coHigh, p.framerate);
        v.chroma = static_cast<int>(std::lround(p.chromAttenuation * 100.0));
        break;
    case MagnificationMode::Phase:
        v.wavelength = 100.0 - p.coWavelength;
        v.lowHz = p.coLow;
        v.highHz = p.coHigh;
        break;
    case MagnificationMode::None:
        break;
    }
    return v;
}

} // namespace livim
