#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#endif

#include <opencv2/core.hpp>
#include <opencv2/videoio.hpp>

#include "app/HeadlessExport.hpp"

using namespace livim;

namespace {
namespace fs = std::filesystem;

int g_failures = 0;

void check(bool cond, const std::string& what) {
    if (!cond) {
        std::fprintf(stderr, "  %s -> FAIL\n", what.c_str());
        ++g_failures;
    } else {
        std::printf("  %s -> ok\n", what.c_str());
    }
}

bool writeSyntheticClip(const fs::path& path, int frames, cv::Size size, double fps) {
    cv::VideoWriter w(path.string(), cv::VideoWriter::fourcc('M', 'J', 'P', 'G'), fps, size, true);
    if (!w.isOpened()) return false;
    for (int i = 0; i < frames; ++i) {
        cv::Mat f(size, CV_8UC3);
        for (int y = 0; y < size.height; ++y) {
            auto* row = f.ptr<cv::Vec3b>(y);
            for (int x = 0; x < size.width; ++x) {
                const uchar v = static_cast<uchar>((x + y + i * 3) % 256);
                row[x] = cv::Vec3b(v, static_cast<uchar>(255 - v), static_cast<uchar>((v + 64) % 256));
            }
        }
        w.write(f);
    }
    w.release();
    return true;
}

int runExport(const std::vector<std::string>& args) {
    std::vector<char*> argv;
    argv.reserve(args.size());
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    return runHeadlessExport(static_cast<int>(argv.size()), argv.data());
}

fs::path resolveOutput(const fs::path& requested) {
    std::error_code ec;
    if (fs::exists(requested, ec) && fs::file_size(requested, ec) > 0) return requested;
    fs::path fb = requested;
    fb.replace_extension(".avi");
    if (fb != requested && fs::exists(fb, ec) && fs::file_size(fb, ec) > 0) return fb;
    return {};
}

bool decodesBack(const fs::path& path) {
    cv::VideoCapture cap(path.string());
    if (!cap.isOpened()) return false;
    cv::Mat frame;
    return cap.read(frame) && !frame.empty();
}

struct FormatCase {
    const char* name;
    const char* ext;
};

void testFormat(const fs::path& input, const fs::path& dir, const FormatCase& fc) {
    std::printf("\nexport_format[%s]:\n", fc.name);
    const fs::path out = dir / (std::string("out_") + fc.name + "." + fc.ext);
    std::error_code ec;
    fs::remove(out, ec);

    const int rc = runExport({"livim", "--input", input.string(), "--output", out.string(),
                              "--format", fc.name});
    check(rc == 0, "exit code 0 (export reported Done)");

    const fs::path actual = resolveOutput(out);
    check(!actual.empty(), "output file exists and is non-empty");
    if (!actual.empty()) {
        if (actual != out)
            std::printf("  note: encoder fell back to %s\n", actual.filename().string().c_str());
        check(decodesBack(actual), "output decodes back to >=1 frame");
    }
}

} // namespace

int main() {
    std::printf("Export Format Integration Tests (headless path)\n");
    std::printf("===============================================\n");

    const fs::path dir = fs::temp_directory_path() / "livim_export_fmt_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);

    const fs::path input = dir / "input.avi";
    if (!writeSyntheticClip(input, 30, cv::Size(64, 48), 30.0)) {
        std::fprintf(stderr, "FATAL: could not write the synthetic input clip (MJPG writer "
                             "unavailable) -- cannot exercise the export formats.\n");
        return 1;
    }

    const FormatCase formats[] = {
        {"mp4", "mp4"},
        {"avi", "avi"},
        {"mkv", "mkv"},
    };
    for (const auto& fc : formats) testFormat(input, dir, fc);

    {
        std::printf("\nexport_format[extension-normalized]:\n");
        const fs::path req = dir / "renamed.mp4";
        const fs::path want = dir / "renamed.mkv";
        fs::remove(req, ec);
        fs::remove(want, ec);
        const int rc = runExport({"livim", "--input", input.string(), "--output", req.string(),
                                  "--format", "mkv"});
        check(rc == 0, "exit code 0 (export reported Done)");
        check(fs::exists(want, ec) && fs::file_size(want, ec) > 0,
              "output renamed to .mkv to match --format");
        check(!fs::exists(req, ec), "the mismatched .mp4 path was not written");
    }

    {
        std::printf("\nrefused arguments:\n");
        const auto before = fs::file_size(input);
        check(runExport({"livim", "--input", input.string(), "--output", input.string(), "--format",
                         "avi"}) == 2,
              "writing over the input file");
        check(fs::file_size(input) == before && decodesBack(input), "the input file is untouched");
        const std::string out = (dir / "band.avi").string();
        check(runExport({"livim", "--input", input.string(), "--output", out, "--format", "avi",
                         "--low", "3", "--high", "1"}) == 2,
              "a frequency band that ends before it starts");
    }

#ifndef _WIN32
    {
        // A file size limit makes writes fail the way a full disk does.
        std::printf("\nfull disk:\n");
        std::signal(SIGXFSZ, SIG_IGN);
        rlimit limit{};
        getrlimit(RLIMIT_FSIZE, &limit);
        const rlim_t unlimited = limit.rlim_cur;
        for (const auto& fc : formats) {
            const fs::path complete = resolveOutput(dir / (std::string("out_") + fc.name + "." + fc.ext));
            const fs::path out = dir / (std::string("full.") + fc.ext);
            limit.rlim_cur = fs::file_size(complete) / 2;
            setrlimit(RLIMIT_FSIZE, &limit);
            const int rc = runExport({"livim", "--input", input.string(), "--output", out.string(),
                                      "--format", fc.name});
            limit.rlim_cur = unlimited;
            setrlimit(RLIMIT_FSIZE, &limit);
            check(rc == 1, std::string(fc.name) + " reports an error");
        }
    }
#endif

    fs::remove_all(dir, ec);

    std::printf("\n===============================================\n");
    if (g_failures == 0) {
        std::printf("All export format tests passed.\n");
        return 0;
    }
    std::fprintf(stderr, "%d export format check(s) failed.\n", g_failures);
    return 1;
}
