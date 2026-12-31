#pragma once

#include "core/Frame.hpp"

namespace livim {

// Laplace: Laplacian pyramid with IIR bandpass. Phase: Riesz pyramid with Butterworth bandpass. Color:
// Gaussian pyramid with ideal bandpass. The order must match the mode combo in MagnificationControls.
enum class MagnificationMode { Laplace, Phase, Color, None };

// In algorithm units, see MagnificationParamsUi.hpp. coLow and coHigh are IIR blend coefficients in
// [0,1] for Laplace and Hz for the other modes.
struct MagnificationParams {
    MagnificationMode mode = MagnificationMode::Laplace;
    double amplification    = 0.0;
    double coWavelength     = 0.0; // spatial
    double coLow            = 0.0;
    double coHigh           = 0.0;
    double chromAttenuation = 0.0; // Laplace only
    int    levels           = 4;
    double framerate        = 30.0;// rate the footage was recorded at
};

// Crop: the ROI becomes the whole picture. Process: the full picture stays, magnified only in the ROI.
enum class RoiMode { None, Crop, Process };

struct PreprocessParams {
    int     downscale = 1;    // 1, 2, 4 or 8
    RoiMode roiMode = RoiMode::None;
    float roiX = 0.0f;        // fractions of the source frame, [0,1]
    float roiY = 0.0f;
    float roiW = 1.0f;
    float roiH = 1.0f;

    friend bool operator==(const PreprocessParams& a, const PreprocessParams& b) {
        return a.downscale == b.downscale && a.roiMode == b.roiMode && a.roiX == b.roiX &&
               a.roiY == b.roiY && a.roiW == b.roiW && a.roiH == b.roiH;
    }
    friend bool operator!=(const PreprocessParams& a, const PreprocessParams& b) { return !(a == b); }
};

struct ProcessorConfig {
    bool grayscale = false;
    PreprocessParams preprocess;
    MagnificationParams magnification;
};

enum class PipelineMode { Cpu, Gpu };

class IProcessor {
public:
    virtual ~IProcessor() = default;

    virtual MemSpace inputSpace() const = 0;
    virtual MemSpace outputSpace() const = 0;

    // Must keep the frame order and metadata.
    virtual FrameRef process(const FrameRef& in, const ProcessorConfig& cfg) = 0;

    // Drops temporal state, so the next frame is treated as the first.
    virtual void reset() {}
};

} // namespace livim
