#pragma once

#include <sstream>
#include <string>

#include <opencv2/videoio.hpp>

namespace livim {

// For the log. `cap` must be open.
inline std::string captureInfo(const cv::VideoCapture& cap) {
    const auto fourcc = static_cast<unsigned>(cap.get(cv::CAP_PROP_FOURCC));
    std::string codec;
    for (int shift = 0; shift < 32; shift += 8) {
        const char c = static_cast<char>((fourcc >> shift) & 0xff);
        codec += (c > ' ' && c <= '~') ? c : '?';
    }
    std::ostringstream s;
    s << cap.get(cv::CAP_PROP_FRAME_WIDTH) << 'x' << cap.get(cv::CAP_PROP_FRAME_HEIGHT) << ", "
      << cap.get(cv::CAP_PROP_FPS) << " fps, codec " << codec << ", backend " << cap.getBackendName();
    return s.str();
}

} // namespace livim
