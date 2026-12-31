#pragma once

#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <vector>

#include "core/Frame.hpp"

namespace livim {

// Fixed-size pool. Frames return to it when their last reference drops, and stay valid if the pool is
// destroyed first.
class FramePool {
public:
    explicit FramePool(std::size_t capacity);

    FramePool(const FramePool&) = delete;
    FramePool& operator=(const FramePool&) = delete;
    FramePool(FramePool&&) = delete;
    FramePool& operator=(FramePool&&) = delete;

    // Blocks until a frame is free. Returns nullptr if the pool was stopped.
    [[nodiscard]] MutableFrameRef acquire();

    void stop();

    void reset();

    std::size_t capacity() const { return capacity_; }

private:
    struct Core {
        std::mutex m;
        std::condition_variable cv;
        std::vector<std::unique_ptr<Frame>> storage;
        std::vector<Frame*> freeList;
        bool stopped = false;
    };

    std::shared_ptr<Core> core_;
    std::size_t capacity_;
};

} // namespace livim
