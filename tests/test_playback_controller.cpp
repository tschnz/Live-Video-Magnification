#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>

#include "core/GpuSupport.hpp"
#include "pipeline/PlaybackController.hpp"
#include "processing/MagnificationParamsUi.hpp"

using namespace livim;
namespace fs = std::filesystem;

namespace {
int g_failures = 0;

constexpr int kFrames = 60;
constexpr int kSceneCut = 30;
constexpr double kFps = 30.0;

void check(bool pass, const std::string& what) {
    std::printf("  %s -> %s\n", what.c_str(), pass ? "ok" : "FAIL");
    if (!pass) ++g_failures;
}

bool waitFor(const std::function<bool()>& condition, int timeoutMs = 5000) {
    for (int i = 0; i < timeoutMs; ++i) {
        if (condition()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}

// Two still scenes: a filter that runs on across a jump adds a visible difference.
bool writeClip(const fs::path& path) {
    cv::VideoWriter w(path.string(), cv::VideoWriter::fourcc('M', 'J', 'P', 'G'), kFps,
                      cv::Size(128, 96), true);
    if (!w.isOpened()) return false;
    for (int i = 0; i < kFrames; ++i) {
        cv::Mat f(96, 128, CV_8UC3, cv::Scalar::all(i < kSceneCut ? 60 : 160));
        cv::circle(f, cv::Point(i < kSceneCut ? 40 : 90, 48), 24, cv::Scalar(200, 120, 90), -1);
        w.write(f);
    }
    w.release();
    return true;
}

std::int64_t ptsOf(int frame) {
    return static_cast<std::int64_t>(frame * 1'000'000.0 / kFps);
}

// Allows parallel runs.
std::string uniqueName(const std::string& base) {
    return base + "_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
}

double magnifiedBy(const DisplayFrame& df) {
    return cv::norm(df.processed->cpu, df.original->cpu, cv::NORM_INF);
}

DisplayFrameRef waitForFrame(PlaybackController& pc, int frame, const DisplayFrameRef& after = nullptr) {
    DisplayFrameRef found;
    waitFor([&] {
        const DisplayFrameRef df = pc.mailbox()->latest();
        if (df && df != after && df->processed->ptsUs == ptsOf(frame)) found = df;
        return found != nullptr;
    });
    return found;
}

MagnificationParams paramsFor(MagnificationMode mode) {
    MagUiValues ui = defaultsFor(mode);
    ui.captureFps = kFps;
    ui.amplification = 50;
    return toParams(ui);
}

void testJumpsRestartTheFilters(const std::string& clip, MagnificationMode mode, const char* name) {
    std::printf("\njumps restart the filters (%s):\n", name);
    PlaybackController pc;
    pc.setMagnification(paramsFor(mode));
    check(pc.openFile(clip), "opens");
    pc.setPlaybackFps(100.0);
    pc.play();
    check(waitForFrame(pc, 20) != nullptr, "plays to frame 20");
    pc.pause();
    pc.seekFrame(kSceneCut + 15);
    const DisplayFrameRef sought = waitForFrame(pc, kSceneCut + 15);
    check(sought && magnifiedBy(*sought) == 0.0, "a seek into the other scene shows no ghost");

    pc.setLoop(true);
    pc.play();
    check(waitForFrame(pc, kFrames - 1) != nullptr, "plays to the last frame");
    const DisplayFrameRef first = waitForFrame(pc, 0);
    check(first && magnifiedBy(*first) == 0.0, "looping back shows no ghost");
}

void testSceneCutIsMagnified(const std::string& clip) {
    std::printf("\nthe two scenes differ enough to notice a ghost:\n");
    PlaybackController pc;
    pc.setMagnification(paramsFor(MagnificationMode::Phase));
    pc.openFile(clip);
    pc.setPlaybackFps(100.0);
    pc.play();
    const DisplayFrameRef cut = waitForFrame(pc, kSceneCut + 1);
    check(cut && magnifiedBy(*cut) > 10.0, "playing across the cut changes the picture");
}

void testEngineSwitch(const std::string& clip) {
    std::printf("\nswitching the engine:\n");
    if (gpuUnavailableReason()) {
        std::printf("  skipped, no GPU\n");
        return;
    }
    PlaybackController pc;
    pc.setMagnification(paramsFor(MagnificationMode::Phase));
    pc.openFile(clip);
    pc.setInOut(5, 25);
    pc.play();
    waitFor([&] { return pc.currentFrame() >= 12; });
    pc.pause();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const std::int64_t position = pc.currentFrame();
    const DisplayFrameRef shown = pc.mailbox()->latest();

    for (const PipelineMode mode : {PipelineMode::Cpu, PipelineMode::Gpu}) {
        const std::string to = mode == PipelineMode::Cpu ? " (to CPU)" : " (to GPU)";
        pc.setPipelineMode(mode);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        check(!pc.isPlaying(), "stays paused" + to);
        check(pc.currentFrame() == position, "keeps the position" + to);
        check(pc.mailbox()->latest() == shown, "keeps the picture" + to);
    }
    pc.play();
    pc.setPipelineMode(PipelineMode::Cpu);
    check(pc.isPlaying(), "keeps playing");
    check(waitFor([&] { return pc.atEnd(); }), "still stops at the out-point");
    check(pc.currentFrame() == 24, "at the last frame before it");
}

void testPausedPictureFollowsSettings(const std::string& clip) {
    std::printf("\nsettings changed while paused:\n");
    PlaybackController pc;
    pc.openFile(clip);
    pc.play();
    waitForFrame(pc, 10);
    pc.pause();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const std::int64_t position = pc.currentFrame();
    const auto shows = [&](int width, int height, int channels) {
        return waitFor([&] {
            const DisplayFrameRef df = pc.mailbox()->latest();
            return df && df->processed->width == width && df->processed->height == height &&
                   df->processed->cpu.channels() == channels;
        });
    };
    pc.setRoi(RoiMode::Crop, 0.25f, 0.25f, 0.5f, 0.5f);
    check(shows(64, 48, 3), "the ROI is applied");
    pc.setRoi(RoiMode::Crop, 0.0f, 0.0f, 0.5f, 0.5f);
    check(shows(32, 24, 3), "a second ROI refines it");
    pc.setRoiMode(RoiMode::Process);
    check(shows(128, 96, 3), "processing the ROI instead shows the full picture");
    const PreprocessParams kept = pc.preprocess();
    check(kept.roiX == 0.25f && kept.roiY == 0.25f && kept.roiW == 0.25f && kept.roiH == 0.25f,
          "and keeps the region");
    pc.setRoi(RoiMode::Process, 0.5f, 0.5f, 0.5f, 0.5f);
    check(pc.preprocess().roiX == 0.5f && pc.preprocess().roiW == 0.5f, "a second ROI replaces it");
    pc.clearRoi();
    pc.setRoiMode(RoiMode::Crop);
    check(pc.preprocess().roiMode == RoiMode::None, "there is nothing to switch after a reset");
    pc.setDownscale(2);
    check(shows(64, 48, 3), "the resolution is applied");
    pc.setGrayscale(true);
    check(shows(64, 48, 1), "grayscale is applied");
    check(!pc.isPlaying() && pc.currentFrame() == position, "playback stays where it was");
}

void testEnd(const std::string& clip) {
    std::printf("\nat the end:\n");
    PlaybackController pc;
    pc.openFile(clip);
    pc.setPlaybackFps(200.0);
    pc.play();
    check(waitFor([&] { return pc.atEnd(); }), "parks there");
    pc.seekFrame(10);
    check(waitForFrame(pc, 10) != nullptr, "a seek shows its frame");
    check(!pc.isPlaying(), "and does not count as playing");
    pc.play();
    check(waitForFrame(pc, 20) != nullptr, "play continues from there");
}

void testRates(const std::string& clip) {
    std::printf("\nrates:\n");
    PlaybackController pc;
    pc.openFile(clip);
    pc.setLoop(true);
    pc.play();
    for (int i = 0; i < 4; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        pc.stats();
    }
    check(pc.stats().fps > 0.0, "are measured while playing");
    pc.pause();
    check(pc.stats().fps == 0.0, "read 0 as soon as it pauses");
}

void testBadFiles(const std::string& clip, const fs::path& dir) {
    std::printf("\nunreadable files:\n");
    const fs::path garbage = dir / "garbage.avi";
    std::ofstream(garbage) << "not a video";

    PlaybackController pc;
    pc.openFile(clip);
    pc.setLoop(true);
    pc.play();
    check(!pc.openFile(garbage.string()), "are rejected");
    check(pc.hasSource() && pc.isPlaying(), "and the open video keeps playing");

    // The header still promises every frame.
    const fs::path cut = dir / "cut.avi";
    fs::copy_file(clip, cut, fs::copy_options::overwrite_existing);
    fs::resize_file(cut, fs::file_size(cut) / 2);
    check(pc.openFile(cut.string()), "a truncated file opens");
    pc.setInOut(pc.frameCount() - 2, -1);
    pc.play();
    check(waitFor([&] { return !pc.isPlaying(); }), "looping over its missing part stops");
}

void testMissingCameraIsNotReplaced() {
    std::printf("\nmissing camera:\n");
    PlaybackController pc;
    check(!pc.openCamera({0, "Unplugged", "no-such-id"}), "an unplugged camera does not open another one");
    check(!pc.hasSource(), "no source is left");
}

} // namespace

int main() {
    const fs::path dir = fs::temp_directory_path() / uniqueName("livim_playback_test");
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const std::string clip = (dir / "clip.avi").string();
    if (!writeClip(clip)) {
        std::fprintf(stderr, "FATAL: could not write the test clip\n");
        return 1;
    }

    testSceneCutIsMagnified(clip);
    testJumpsRestartTheFilters(clip, MagnificationMode::Laplace, "laplace");
    testJumpsRestartTheFilters(clip, MagnificationMode::Phase, "phase");
    testJumpsRestartTheFilters(clip, MagnificationMode::Color, "color");
    testEngineSwitch(clip);
    testPausedPictureFollowsSettings(clip);
    testEnd(clip);
    testRates(clip);
    testBadFiles(clip, dir);
    testMissingCameraIsNotReplaced();

    fs::remove_all(dir, ec);
    std::printf("\n%s\n", g_failures == 0 ? "All playback tests passed." : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
