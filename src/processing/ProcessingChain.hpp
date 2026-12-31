#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "core/AtomicConfig.hpp"
#include "core/Frame.hpp"
#include "core/PipelineTypes.hpp"
#include "processing/IProcessor.hpp"

namespace livim {

class LatestFrameMailbox;
class Instrumentation;

// Runs the processors on its own thread, one frame at a time, because the temporal filters need the
// frames in order.
class ProcessingChain {
public:
    ProcessingChain(FrameQueue* in, LatestFrameMailbox* out, Instrumentation* instr,
                    AtomicConfig<ProcessorConfig>* config);
    ~ProcessingChain();

    // Can be called while running. Takes effect at the next frame.
    void setProcessors(std::vector<std::unique_ptr<IProcessor>> procs, MemSpace rendererSpace);

    void start();
    void stop();

private:
    void run();

    FrameQueue* in_;
    LatestFrameMailbox* out_;
    Instrumentation* instr_;
    AtomicConfig<ProcessorConfig>* config_;

    std::mutex pendingMu_;
    std::optional<std::vector<std::unique_ptr<IProcessor>>> pending_;

    std::vector<std::unique_ptr<IProcessor>> chain_; // processing thread only
    std::thread thread_;
    std::atomic<bool> stop_{false};
};

} // namespace livim
