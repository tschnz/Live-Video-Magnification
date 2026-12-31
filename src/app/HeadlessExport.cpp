#include "app/HeadlessExport.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include <opencv2/videoio.hpp>

#include "core/GpuSupport.hpp"
#include "core/Log.hpp"
#include "core/Utf8Path.hpp"
#include "export/Exporter.hpp"
#include "export/ExportTypes.hpp"
#include "export/FileExportFrameSource.hpp"
#include "processing/MagnificationParamsUi.hpp"

namespace livim {
namespace {

bool hasFlag(int argc, char** argv, const char* name) {
    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], name) == 0) return true;
    return false;
}

std::optional<std::string> optVal(int argc, char** argv, const char* name, bool& presentNoValue) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], name) == 0) {
            if (i + 1 < argc) return std::string(argv[i + 1]);
            presentNoValue = true;
            return std::nullopt;
        }
    }
    return std::nullopt;
}

std::optional<double> parseFullDouble(const std::string& s) {
    try {
        std::size_t pos = 0;
        const double d = std::stod(s, &pos);
        return pos == s.size() ? std::optional<double>(d) : std::nullopt;
    } catch (...) {
        return std::nullopt;
    }
}
std::optional<int> parseFullInt(const std::string& s) {
    try {
        std::size_t pos = 0;
        const int v = std::stoi(s, &pos);
        return pos == s.size() ? std::optional<int>(v) : std::nullopt;
    } catch (...) {
        return std::nullopt;
    }
}

void printUsage() {
    std::printf(
        "LiViM headless export\n"
        "\n"
        "Usage: livim --input <file> --output <file> [options]\n"
        "  (run with no arguments to launch the GUI)\n"
        "\n"
        "Required:\n"
        "  --input <path>        source video file\n"
        "  --output <path>       output file (extension follows --format)\n"
        "\n"
        "Magnification:\n"
        "  --mode <m>            laplace | phase | color          (default laplace)\n"
        "  --amplification <n>   amplification factor             (default per mode)\n"
        "  --wavelength <n>      cutoff wavelength, UI units       (laplace/phase)\n"
        "  --low <n> --high <n>  temporal band in Hz (all modes; capped at capture-fps/2)\n"
        "  --chroma <n>          chrominance attenuation %%         (laplace)\n"
        "  --levels <n>          pyramid levels\n"
        "  --capture-fps <n>     true capture rate for the algorithm (default: source fps)\n"
        "  --grayscale           process in grayscale\n"
        "  --gpu                 run the chain on the GPU (WebGPU / Dawn) instead of the CPU\n"
        "  --downscale <1|2|4|8> process at a fraction of the resolution\n"
        "  --roi <x,y,w,h>       normalized [0,1] region of interest\n"
        "  --roi-mode <m>        crop | process: export only the ROI, or the full picture\n"
        "                        with only the ROI magnified          (default crop)\n"
        "\n"
        "Output:\n"
        "  --file-fps <n>        output frame rate            (default: capture fps)\n"
        "  --split <s>           none | leftright | topbottom (default none)\n"
        "  --overlay             burn in Original/Processed labels (split only)\n"
        "  --format <f>          mp4 | avi | mkv              (default mp4)\n"
        "  --start <frame>       first frame (inclusive)      (default 0)\n"
        "  --end <frame>         end frame (exclusive)        (default: to end)\n"
        "  --verbose             log system details, settings and library messages\n");
}

std::optional<MagnificationMode> parseMode(const std::string& s) {
    if (s == "laplace") return MagnificationMode::Laplace;
    if (s == "phase") return MagnificationMode::Phase;
    if (s == "color") return MagnificationMode::Color;
    return std::nullopt;
}

std::optional<RoiMode> parseRoiMode(const std::string& s) {
    if (s == "crop") return RoiMode::Crop;
    if (s == "process") return RoiMode::Process;
    return std::nullopt;
}

std::optional<SplitMode> parseSplit(const std::string& s) {
    if (s == "none") return SplitMode::None;
    if (s == "leftright") return SplitMode::LeftRight;
    if (s == "topbottom") return SplitMode::TopBottom;
    return std::nullopt;
}

std::optional<ExportFormat> parseFormat(const std::string& s) {
    if (s == "mp4") return ExportFormat::Mp4H264;
    if (s == "avi") return ExportFormat::AviMjpg;
    if (s == "mkv") return ExportFormat::MkvFfv1;
    return std::nullopt;
}

} // namespace

bool wantsHeadlessExport(int argc, char** argv) {
    return hasFlag(argc, argv, "--input") || hasFlag(argc, argv, "--help") ||
           hasFlag(argc, argv, "-h");
}

int runHeadlessExport(int argc, char** argv) {
    if (hasFlag(argc, argv, "--help") || hasFlag(argc, argv, "-h")) {
        printUsage();
        return 0;
    }

    const bool verbose = hasFlag(argc, argv, "--verbose");
    setLogLevels(verbose ? cv::utils::logging::LOG_LEVEL_INFO : cv::utils::logging::LOG_LEVEL_SILENT);

    std::vector<std::string> errors;
    auto getStr = [&](const char* name) -> std::optional<std::string> {
        bool noVal = false;
        auto v = optVal(argc, argv, name, noVal);
        if (noVal) errors.push_back(std::string(name) + " requires a value");
        return v;
    };
    auto getD = [&](const char* name, double def) -> double {
        bool noVal = false;
        auto v = optVal(argc, argv, name, noVal);
        if (noVal) { errors.push_back(std::string(name) + " requires a numeric value"); return def; }
        if (!v) return def;
        if (auto d = parseFullDouble(*v)) return *d;
        errors.push_back("invalid number for " + std::string(name) + ": '" + *v + "'");
        return def;
    };
    auto getI = [&](const char* name, int def) -> int {
        bool noVal = false;
        auto v = optVal(argc, argv, name, noVal);
        if (noVal) { errors.push_back(std::string(name) + " requires an integer value"); return def; }
        if (!v) return def;
        if (auto i = parseFullInt(*v)) return *i;
        errors.push_back("invalid integer for " + std::string(name) + ": '" + *v + "'");
        return def;
    };

    auto getChoice = [&](const char* name, const char* def, auto parse) {
        const std::string s = getStr(name).value_or(def);
        const auto choice = parse(s);
        if (!choice) errors.push_back("unknown value for " + std::string(name) + ": '" + s + "'");
        return choice ? *choice : *parse(def);
    };

    const auto input = getStr("--input");
    const auto output = getStr("--output");
    if (!input || !output) {
        std::fprintf(stderr, "error: --input and --output are required.\n\n");
        printUsage();
        return 2;
    }

    const std::string inputPath = pathToUtf8(*input);
    double sourceFps = 30.0;
    {
        cv::VideoCapture probe(inputPath);
        if (probe.isOpened()) {
            const double f = probe.get(cv::CAP_PROP_FPS);
            if (f > 1.0) sourceFps = f;
        }
    }

    const MagnificationMode mode = getChoice("--mode", "laplace", parseMode);
    MagUiValues ui = defaultsFor(mode);
    ui.captureFps = getD("--capture-fps", sourceFps);
    ui.amplification = getI("--amplification", ui.amplification);
    ui.wavelength = getD("--wavelength", ui.wavelength);
    ui.lowHz = getD("--low", ui.lowHz);
    ui.highHz = getD("--high", ui.highHz);
    ui.chroma = getI("--chroma", ui.chroma);
    ui.levels = getI("--levels", ui.levels);
    {
        // The Butterworth design breaks down above Nyquist.
        const double nyquist = (ui.captureFps > 0.0 ? ui.captureFps : 30.0) / 2.0;
        ui.lowHz = std::clamp(ui.lowHz, 0.0, nyquist);
        ui.highHz = std::clamp(ui.highHz, 0.0, nyquist);
        if (ui.lowHz >= ui.highHz) errors.push_back("--low must be less than --high");
    }

    ExportRequest req;
    req.config.magnification = toParams(ui);
    req.config.grayscale = hasFlag(argc, argv, "--grayscale");
    req.pipeline = hasFlag(argc, argv, "--gpu") ? PipelineMode::Gpu : PipelineMode::Cpu;
    if (req.pipeline == PipelineMode::Gpu) {
        if (const char* why = gpuUnavailableReason()) {
            std::printf("note: --gpu requested but unavailable (%s); using the CPU.\n", why);
            req.pipeline = PipelineMode::Cpu;
        }
    }
    req.config.preprocess.downscale = getI("--downscale", 1);
    const RoiMode roiMode = getChoice("--roi-mode", "crop", parseRoiMode);
    if (auto roi = getStr("--roi")) {
        float x = 0, y = 0, w = 1, h = 1;
        if (std::sscanf(roi->c_str(), "%f,%f,%f,%f", &x, &y, &w, &h) == 4) {
            req.config.preprocess.roiMode = roiMode;
            req.config.preprocess.roiX = x;
            req.config.preprocess.roiY = y;
            req.config.preprocess.roiW = w;
            req.config.preprocess.roiH = h;
        } else {
            errors.push_back("invalid --roi (expected x,y,w,h numbers): '" + *roi + "'");
        }
    }
    req.fileFps = getD("--file-fps", 0.0);
    req.split = getChoice("--split", "none", parseSplit);
    req.textOverlay = hasFlag(argc, argv, "--overlay") && req.split != SplitMode::None;
    req.format = getChoice("--format", "mp4", parseFormat);
    req.startFrame = getI("--start", 0);
    req.endFrame = getI("--end", -1);

    {
        std::filesystem::path outP(*output);
        std::string have = outP.extension().string();
        if (!have.empty() && have.front() == '.') have.erase(0, 1);
        for (char& c : have) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const std::string want = extensionFor(req.format);
        if (have != want) {
            outP.replace_extension(want);
            std::fprintf(stderr, "note: output renamed to %s to match --format\n",
                         outP.string().c_str());
        }
        std::error_code ec;
        if (std::filesystem::equivalent(*input, outP, ec))
            errors.push_back("--output must not be the input file");
        req.outputPath = pathToUtf8(outP);
    }

    if (req.startFrame < 0) errors.push_back("--start must be >= 0");
    if (req.endFrame >= 0 && req.startFrame >= req.endFrame)
        errors.push_back("--start must be less than --end");

    if (!errors.empty()) {
        for (const auto& e : errors) std::fprintf(stderr, "error: %s\n", e.c_str());
        std::fprintf(stderr, "\n");
        printUsage();
        return 2;
    }

    std::printf("Exporting %s -> %s ...\n", input->c_str(), req.outputPath.c_str());

    Exporter exporter;
    exporter.start(std::make_unique<FileExportFrameSource>(inputPath, req.startFrame, req.endFrame), req);

    int lastPct = -1;
    for (;;) {
        const ExportProgress p = exporter.progress();
        if (p.framesTotal > 0) {
            const int pct = static_cast<int>(100.0 * p.framesDone / p.framesTotal);
            if (pct != lastPct) {
                std::printf("\r  %d%% (%d/%d)        ", pct, p.framesDone, p.framesTotal);
                std::fflush(stdout);
                lastPct = pct;
            }
        }
        if (p.phase == ExportPhase::Done || p.phase == ExportPhase::Error ||
            p.phase == ExportPhase::Aborted)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    exporter.join();

    const ExportProgress p = exporter.progress();
    std::printf("\n");
    if (p.phase == ExportPhase::Done) {
        std::printf("Done: %d frames -> %s (%s)\n", p.framesDone,
                    (p.outputPath.empty() ? req.outputPath : p.outputPath).c_str(),
                    p.codecUsed.c_str());
        return 0;
    }
    std::fprintf(stderr, "Export failed: %s\n", p.error.empty() ? "unknown error" : p.error.c_str());
    if (!verbose) std::fprintf(stderr, "Run it again with --verbose for details.\n");
    return 1;
}

} // namespace livim
