#pragma once

#include <cstddef>

#include <opencv2/core.hpp>

#include <webgpu/webgpu_cpp.h>

namespace livim {

// U8 packs four pixels into each u32 word.
enum class WgpuDepth { F32, U8 };

// Tightly packed, row-major, channel-interleaved storage buffer: the byte layout of a continuous
// cv::Mat. Copies share the buffer, as cv::Mat headers do.
struct WgpuMat {
    int rows = 0;
    int cols = 0;
    int channels = 1;
    WgpuDepth depth = WgpuDepth::F32;
    wgpu::Buffer buf;

    std::size_t elemCount() const {
        return static_cast<std::size_t>(rows) * static_cast<std::size_t>(cols) *
               static_cast<std::size_t>(channels);
    }
    std::size_t byteSize() const {
        return depth == WgpuDepth::F32 ? elemCount() * 4 : (elemCount() + 3) / 4 * 4;
    }
    cv::Size size() const { return {cols, rows}; }
    bool empty() const { return buf == nullptr; }
};

} // namespace livim
