#pragma once

#include <sstream>
#include <string>

#include "processing/MagnificationParamsUi.hpp"

namespace livim {

// The settings as arguments of the headless export, so a logged problem can be reproduced with them.
inline std::string configArgs(const ProcessorConfig& cfg) {
    std::ostringstream s;
    const MagUiValues v = toUi(cfg.magnification);
    switch (cfg.magnification.mode) {
    case MagnificationMode::Laplace: s << "--mode laplace"; break;
    case MagnificationMode::Phase: s << "--mode phase"; break;
    case MagnificationMode::Color: s << "--mode color"; break;
    case MagnificationMode::None: s << "(magnification off)"; break;
    }
    if (cfg.magnification.mode != MagnificationMode::None) {
        s << " --amplification " << v.amplification << " --wavelength " << v.wavelength << " --low "
          << v.lowHz << " --high " << v.highHz << " --chroma " << v.chroma << " --levels " << v.levels
          << " --capture-fps " << v.captureFps;
    }
    const PreprocessParams& p = cfg.preprocess;
    if (cfg.grayscale) s << " --grayscale";
    if (p.downscale != 1) s << " --downscale " << p.downscale;
    if (p.roiMode != RoiMode::None)
        s << " --roi " << p.roiX << ',' << p.roiY << ',' << p.roiW << ',' << p.roiH;
    if (p.roiMode == RoiMode::Process) s << " --roi-mode process";
    return s.str();
}

} // namespace livim
