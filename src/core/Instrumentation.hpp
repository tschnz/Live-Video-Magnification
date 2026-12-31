#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "core/Clock.hpp"

namespace livim {

// GCC warns that std::hardware_destructive_interference_size is ABI-unstable.
inline constexpr std::size_t kCacheLine = 64;

struct StatsSnapshot {
    std::uint64_t captured = 0;
    std::uint64_t processed = 0;       // equals captured when nothing was dropped
    std::uint64_t displayed = 0;
    std::uint64_t displaySkipped = 0;  // processed frames overwritten before display
    std::uint64_t sourceDrops = 0;     // must stay 0 for files
    std::uint64_t procErrors = 0;      // frames on which a processing stage threw
    std::uint64_t readErrors = 0;
    std::size_t   queueDepth = 0;
    double        fps = 0.0;
    double        latencyMeanMs = 0.0; // capture -> processed
    double        latencyP95Ms = 0.0;
    double        dropFraction = 0.0;  // moving average of dropped / (dropped + processed)
};

// Counters are padded to avoid false sharing between the threads that write them.
class Instrumentation {
public:
    void onCaptured() { captured_.fetch_add(1, std::memory_order_relaxed); }
    void onProcessed() { processed_.fetch_add(1, std::memory_order_relaxed); }
    void onDisplayed() { displayed_.fetch_add(1, std::memory_order_relaxed); }
    void addDisplaySkipped(std::uint64_t n) {
        displaySkipped_.fetch_add(n, std::memory_order_relaxed);
    }
    void setQueueDepth(std::size_t d) { queueDepth_.store(d, std::memory_order_relaxed); }
    void setSourceDrops(std::uint64_t d) { sourceDrops_.store(d, std::memory_order_relaxed); }
    void onProcessingError() { procErrors_.fetch_add(1, std::memory_order_relaxed); }
    void onSourceReadError() { readErrors_.fetch_add(1, std::memory_order_relaxed); }

    void recordLatency(double ms);
    // Also computes the rates since the last call. They read 0 while not running and start afresh after.
    StatsSnapshot snapshot(bool running = true);
    void reset();

private:
    alignas(kCacheLine) std::atomic<std::uint64_t> captured_{0};
    alignas(kCacheLine) std::atomic<std::uint64_t> processed_{0};
    alignas(kCacheLine) std::atomic<std::uint64_t> displayed_{0};
    alignas(kCacheLine) std::atomic<std::uint64_t> displaySkipped_{0};
    alignas(kCacheLine) std::atomic<std::uint64_t> sourceDrops_{0};
    alignas(kCacheLine) std::atomic<std::uint64_t> procErrors_{0};
    alignas(kCacheLine) std::atomic<std::uint64_t> readErrors_{0};
    alignas(kCacheLine) std::atomic<std::size_t> queueDepth_{0};

    static constexpr int kBuckets = 64;
    static constexpr double kBucketMs = 5.0; // covers 0..320 ms, the last bucket takes the rest

    std::mutex histMu_;
    std::array<std::uint64_t, kBuckets> hist_{};
    std::uint64_t latencyCount_ = 0;
    double latencySumMs_ = 0.0;

    Timestamp lastSnapshotTs_{};
    std::uint64_t lastProcessed_ = 0;
    bool haveLastSnapshot_ = false;

    // GUI thread only, inside snapshot().
    static constexpr double kFpsEmaAlpha = 0.3;
    double fpsEma_ = 0.0;
    bool haveFpsEma_ = false;

    std::uint64_t lastSourceDrops_ = 0;
    double dropEma_ = 0.0;
    bool haveDropEma_ = false;
};

} // namespace livim
