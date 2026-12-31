#pragma once

#include <string>

#include "processing/IProcessor.hpp"

namespace livim {

enum class SplitMode { None, LeftRight, TopBottom };

enum class ExportFormat { Mp4H264, AviMjpg, MkvFfv1 };

// The capture rate is config.magnification.framerate.
struct ExportRequest {
    ProcessorConfig config;
    PipelineMode    pipeline = PipelineMode::Cpu;
    double          fileFps = 0.0;     // output rate; 0 = same as the capture rate
    SplitMode       split = SplitMode::None;
    bool            textOverlay = false; // split modes only
    ExportFormat    format = ExportFormat::Mp4H264;
    std::string     outputPath;
    int             startFrame = 0;    // files only
    int             endFrame = -1;     // files only; exclusive, -1 = to the end
};

enum class ExportPhase { Idle, Processing, Finalizing, Done, Aborted, Error };

struct ExportProgress {
    ExportPhase phase = ExportPhase::Idle;
    int         framesDone = 0;
    int         framesTotal = -1; // -1 = unknown
    std::string error;
    std::string codecUsed;        // fourcc actually opened, may be a fallback
    std::string outputPath;       // file actually written, may differ after a fallback
};

// Without the leading dot.
inline const char* extensionFor(ExportFormat f) {
    switch (f) {
    case ExportFormat::Mp4H264: return "mp4";
    case ExportFormat::AviMjpg: return "avi";
    case ExportFormat::MkvFfv1: return "mkv";
    }
    return "mp4";
}

} // namespace livim
