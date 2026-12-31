#pragma once

#include <functional>
#include <string>
#include <vector>

namespace livim {

// `index` is the one cv::VideoCapture opens. `id` is set where the index of a camera changes when another
// one is plugged in or out.
struct CameraDevice {
    int index = 0;
    std::string name;
    std::string id;
};

// Implemented once per OS, selected by CMake.
std::vector<CameraDevice> enumerateCameras();

// Asks the user for camera permission where the OS needs it. Call it before opening a camera. `done` runs on
// the main thread: at once if the user has already decided, otherwise after the answer.
void requestCameraAccess(std::function<void(bool granted)> done);

// cv::VideoCaptureAPIs in the order to try them. Plain ints keep this header free of OpenCV.
std::vector<int> preferredCaptureApis();

} // namespace livim
