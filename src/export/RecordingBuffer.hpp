#pragma once

#include <atomic>
#include <cstddef>
#include <deque>
#include <mutex>

#include <opencv2/core.hpp>

#include "core/IFrameSink.hpp"

namespace livim {

// Raw 1080p30 grows by about 11 GB per minute, so the buffer closes itself at `maxBytes` (0 = unlimited)
// and raises limitReached().
class RecordingBuffer : public IFrameSink {
public:
    explicit RecordingBuffer(std::size_t maxBytes = 0) : maxBytes_(maxBytes) {}

    // No-op once closed.
    void append(const cv::Mat& bgr) override;

    // Call before stopping the producer, so no late frame gets in.
    void close() { closed_.store(true, std::memory_order_release); }

    std::size_t frameCount() const { return count_.load(std::memory_order_acquire); }
    std::size_t byteCount() const { return bytes_.load(std::memory_order_acquire); }
    std::size_t capacityBytes() const { return maxBytes_; } // 0 = unlimited
    bool limitReached() const { return limitHit_.load(std::memory_order_acquire); }

    // Call only after the producer has stopped.
    std::deque<cv::Mat> takeFrames();

private:
    const std::size_t        maxBytes_;
    mutable std::mutex       m_;
    std::deque<cv::Mat>      frames_;
    std::atomic<bool>        closed_{false};
    std::atomic<bool>        limitHit_{false};
    std::atomic<std::size_t> count_{0};
    std::atomic<std::size_t> bytes_{0};
};

} // namespace livim
