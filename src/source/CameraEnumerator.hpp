#pragma once

#include <string>
#include <vector>

namespace livim {

// `index` is the one cv::VideoCapture opens.
struct CameraDevice {
    int index = 0;
    std::string name;
};

// Implemented once per OS, selected by CMake.
std::vector<CameraDevice> enumerateCameras();

// cv::VideoCaptureAPIs in the order to try them. Plain ints keep this header free of OpenCV.
std::vector<int> preferredCaptureApis();

} // namespace livim
