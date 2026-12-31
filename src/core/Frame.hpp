#pragma once

#include <cstdint>
#include <memory>

#include <opencv2/core.hpp>

#include "core/Clock.hpp"

namespace livim {

struct WgpuMat;

enum class MemSpace { Cpu, Gpu };

enum class PixelFormat { BGR8, Gray8 };

struct Frame {
    std::uint64_t seq = 0;        // per source; gaps are display skips
    std::uint32_t segment = 0;    // changes when playback jumps, which restarts the temporal filters
    std::int64_t  ptsUs = 0;      // source presentation timestamp
    Timestamp     captureTs{};
    int           width = 0;
    int           height = 0;
    PixelFormat   format = PixelFormat::BGR8;
    MemSpace      space = MemSpace::Cpu;

    // Only the payload that matches `space` is set.
    cv::Mat                  cpu;
    std::shared_ptr<WgpuMat> wgpu;
};

// Producers fill a MutableFrameRef, then publish it as an immutable FrameRef.
using FrameRef = std::shared_ptr<const Frame>;
using MutableFrameRef = std::shared_ptr<Frame>;

} // namespace livim
