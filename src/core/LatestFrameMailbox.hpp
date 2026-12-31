#pragma once

#include <atomic>
#include <memory>
#include <utility>

#include "core/AtomicSharedPtr.hpp"
#include "core/Frame.hpp"

namespace livim {

// Published as one object so that side-by-side panes always show the same frame.
struct DisplayFrame {
    FrameRef processed;
    FrameRef original;  // same geometry before magnification; may be null
    cv::Rect processRoi; // in pixels, outlined in the view; empty = no outline
};

using DisplayFrameRef = std::shared_ptr<const DisplayFrame>;

// The only place a frame may be skipped. Display does not feed the temporal filters.
class LatestFrameMailbox {
public:
    void publish(DisplayFrameRef f) { slot_.store(std::move(f), std::memory_order_release); }
    DisplayFrameRef latest() const { return slot_.load(std::memory_order_acquire); }
    void clear() { slot_.store(nullptr, std::memory_order_release); }

private:
    AtomicSharedPtr<const DisplayFrame> slot_{nullptr};
};

} // namespace livim
