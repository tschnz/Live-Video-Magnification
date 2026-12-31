#include <cstdio>
#include <string>

#include "ui/StatusHealth.hpp"

namespace {
int g_failures = 0;
using livim::statushealth::Health;
namespace sh = livim::statushealth;

const char* healthName(Health h) {
    switch (h) {
        case Health::Idle: return "Idle";
        case Health::Ok:   return "Ok";
        case Health::Warn: return "Warn";
        case Health::Bad:  return "Bad";
    }
    return "?";
}

void checkH(Health got, Health want, const std::string& what) {
    if (got != want) {
        std::fprintf(stderr, "FAIL: %s: got %s, want %s\n", what.c_str(), healthName(got), healthName(want));
        ++g_failures;
    }
}

sh::Inputs cam(double dropFraction, double fps = 15.0, double targetFps = 30.0) {
    sh::Inputs in;
    in.live = true;
    in.camera = true;
    in.fps = fps;
    in.targetFps = targetFps;
    in.dropFraction = dropFraction;
    return in;
}
sh::Inputs file(double fps, double targetFps) {
    sh::Inputs in;
    in.live = true;
    in.camera = false;
    in.fps = fps;
    in.targetFps = targetFps;
    in.dropFraction = 0.0;
    return in;
}

void testIdleWhenNotLive() {
    sh::Inputs in;
    checkH(sh::speed(in), Health::Idle, "idle: speed");
}

void testCameraSlowButNotDroppingIsGreen() {
    checkH(sh::speed(cam( 0.0,  15.0,  30.0)), Health::Ok,
           "cam slow-no-drop: speed Ok");
}

void testCameraDropEscalates() {
    checkH(sh::speed(cam(0.01)), Health::Ok, "cam drop 1%: Ok");
    checkH(sh::speed(cam(0.05)), Health::Warn, "cam drop 5%: Warn");
    checkH(sh::speed(cam(0.30)), Health::Bad, "cam drop 30%: Bad");
    checkH(sh::speed(cam(0.67)), Health::Bad, "cam drop 67% (30->10 fps): Bad");
}

void testFileSpeedVsTarget() {
    checkH(sh::speed(file(30.0, 30.0)), Health::Ok, "file 100% of target: Ok");
    checkH(sh::speed(file(27.0, 30.0)), Health::Warn, "file 90% of target: Warn");
    checkH(sh::speed(file(20.0, 30.0)), Health::Bad, "file 67% of target: Bad");
    checkH(sh::speed(file(10.0, 0.0)), Health::Ok, "file unknown target: Ok");
}

} // namespace

int main() {
    std::printf("=== StatusHealth Tests ===\n");
    testIdleWhenNotLive();
    testCameraSlowButNotDroppingIsGreen();
    testCameraDropEscalates();
    testFileSpeedVsTarget();

    if (g_failures == 0) {
        std::printf("All StatusHealth tests passed.\n");
        return 0;
    }
    std::fprintf(stderr, "%d StatusHealth test(s) failed.\n", g_failures);
    return 1;
}
