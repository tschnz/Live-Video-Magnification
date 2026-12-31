#include "processing/ProcessingChain.hpp"

#include <chrono>
#include <string>
#include <utility>

#include "core/Instrumentation.hpp"
#include "core/LatestFrameMailbox.hpp"
#include "core/Log.hpp"
#include "processing/ChainBuilder.hpp"
#include "processing/ConfigArgs.hpp"

namespace livim {

ProcessingChain::ProcessingChain(FrameQueue* in, LatestFrameMailbox* out, Instrumentation* instr,
                                 AtomicConfig<ProcessorConfig>* config)
    : in_(in), out_(out), instr_(instr), config_(config) {}

ProcessingChain::~ProcessingChain() { stop(); }

void ProcessingChain::setProcessors(std::vector<std::unique_ptr<IProcessor>> procs,
                                    MemSpace rendererSpace) {
    auto chain = insertSpaceBoundaries(std::move(procs), rendererSpace);
    std::lock_guard<std::mutex> lg(pendingMu_);
    pending_ = std::move(chain);
}

void ProcessingChain::start() {
    if (thread_.joinable()) return;
    stop_.store(false, std::memory_order_release);
    thread_ = std::thread([this] { run(); });
}

void ProcessingChain::stop() {
    stop_.store(true, std::memory_order_release);
    if (in_) in_->stop(); // unblocks pop()
    if (thread_.joinable()) thread_.join();
}

void ProcessingChain::run() {
    FrameRef in;
    std::string loggedError; // the same error usually repeats on every frame
    while (!stop_.load(std::memory_order_acquire)) {
        if (!in_->pop(in)) break;

        {
            std::lock_guard<std::mutex> lg(pendingMu_);
            if (pending_) chain_ = std::move(*pending_);
            pending_.reset();
        }

        const std::shared_ptr<const ProcessorConfig> cfg = config_->read();

        try {
            FrameRef original;
            const FrameRef cur = runChainOnce(chain_, in, *cfg, original);

            auto pair = std::make_shared<DisplayFrame>();
            pair->processed = cur;
            pair->original = original;
            pair->processRoi = processRoi(*cfg, original);
            out_->publish(std::move(pair));
        } catch (const std::exception& e) {
            if (loggedError != e.what()) {
                loggedError = e.what();
                LIVIM_LOG_ERROR("processing failed on frame " << in->seq << " (" << in->width << 'x' << in->height
                                << "): " << loggedError << "; settings: " << configArgs(*cfg));
            }
            // The throw may have left temporal state half updated. Show the unprocessed frame instead.
            if (instr_) instr_->onProcessingError();
            for (auto& p : chain_) p->reset();
            auto pair = std::make_shared<DisplayFrame>();
            pair->processed = in;
            pair->original = in;
            out_->publish(std::move(pair));
        } catch (...) {
            if (instr_) instr_->onProcessingError();
            for (auto& p : chain_) p->reset();
        }

        if (instr_) {
            instr_->onProcessed();
            const double ms =
                std::chrono::duration<double, std::milli>(now() - in->captureTs).count();
            instr_->recordLatency(ms);
        }
    }
}

} // namespace livim
