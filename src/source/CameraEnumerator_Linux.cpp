#include "source/CameraEnumerator.hpp"

#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <linux/videodev2.h>

#include <cstring>
#include <string>

#include <opencv2/videoio.hpp>

namespace livim {

std::vector<CameraDevice> enumerateCameras() {
    std::vector<CameraDevice> out;

    // OpenCV's V4L2 backend opens /dev/video<N> for index N.
    for (int i = 0; i < 64; ++i) {
        const std::string path = "/dev/video" + std::to_string(i);
        const int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;

        v4l2_capability cap{};
        if (::ioctl(fd, VIDIOC_QUERYCAP, &cap) == 0) {
            // Older drivers only set the global capabilities.
            const unsigned caps =
                (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;

            // UVC cameras also register metadata nodes.
            if (caps & V4L2_CAP_VIDEO_CAPTURE) {
                std::string name(reinterpret_cast<const char*>(cap.card),
                                 ::strnlen(reinterpret_cast<const char*>(cap.card), sizeof(cap.card)));
                if (name.empty()) name = "Camera " + std::to_string(i);
                out.push_back(CameraDevice{i, std::move(name), {}});
            }
        }
        ::close(fd);
    }
    return out;
}

void requestCameraAccess(std::function<void(bool granted)> done) { done(true); }

std::vector<int> preferredCaptureApis() {
    // CAP_ANY in case OpenCV was built without V4L2.
    return {cv::CAP_V4L2, cv::CAP_ANY};
}

} // namespace livim
