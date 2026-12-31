#pragma once

// Files are judged by speed, cameras by the share of dropped frames.
namespace livim::statushealth {

enum class Health { Idle, Ok, Warn, Bad };

inline constexpr double kFileSpeedOk = 0.95;    // achieved / target
inline constexpr double kFileSpeedWarn = 0.80;
inline constexpr double kCameraDropWarn = 0.02;
inline constexpr double kCameraDropBad = 0.15;

struct Inputs {
    bool   live = false;         // a source is open and delivers frames
    bool   camera = false;
    double fps = 0.0;
    double targetFps = 0.0;      // files only; 0 = unknown
    double dropFraction = 0.0;
};

inline Health dropHealth(double frac) {
    if (frac < kCameraDropWarn) return Health::Ok;
    if (frac < kCameraDropBad) return Health::Warn;
    return Health::Bad;
}

inline Health speed(const Inputs& in) {
    if (!in.live) return Health::Idle;
    if (in.camera) return dropHealth(in.dropFraction);
    if (in.targetFps <= 0.0) return Health::Ok;
    const double r = in.fps / in.targetFps;
    return r >= kFileSpeedOk ? Health::Ok : (r >= kFileSpeedWarn ? Health::Warn : Health::Bad);
}

} // namespace livim::statushealth
