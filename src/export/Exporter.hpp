#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include <opencv2/core.hpp>

#include "export/ExportTypes.hpp"
#include "export/IExportFrameSource.hpp"

namespace livim {

class LatestFrameMailbox;

// Renders and encodes on its own thread with its own processing chain, independent of the live pipeline.
class Exporter {
public:
    Exporter() = default;
    ~Exporter();

    Exporter(const Exporter&) = delete;
    Exporter& operator=(const Exporter&) = delete;

    // Call only when idle or after a finished run. Processed frames are also published to `preview`.
    void start(std::unique_ptr<IExportFrameSource> source, ExportRequest request,
               LatestFrameMailbox* preview = nullptr);

    // Takes effect at the next frame. Idempotent.
    void abort();

    // Blocks for at most one frame's work.
    void join();

    ExportProgress progress() const;

private:
    void run(std::unique_ptr<IExportFrameSource> source, ExportRequest request);

    LatestFrameMailbox*     preview_ = nullptr;
    std::thread             thread_;
    std::atomic<bool>       abort_{false};
    std::atomic<ExportPhase> phase_{ExportPhase::Idle};
    std::atomic<int>        framesDone_{0};
    std::atomic<int>        framesTotal_{-1};

    // Guarded by msgMu_.
    mutable std::mutex      msgMu_;
    std::string             error_;
    std::string             codecUsed_;
    std::string             outputPath_; // may differ from the request after a fallback
};

} // namespace livim
