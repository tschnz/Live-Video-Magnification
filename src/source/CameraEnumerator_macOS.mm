#include "source/CameraEnumerator.hpp"

// Opening a device needs NSCameraUsageDescription in Info.plist (cmake/Info.plist.in).

#import <AVFoundation/AVFoundation.h>

#include <string>

#include <opencv2/videoio.hpp>

namespace livim {

std::vector<CameraDevice> enumerateCameras() {
    std::vector<CameraDevice> out;

    // Deprecated, but OpenCV's AVFoundation backend uses this order for its indices.
    NSArray<AVCaptureDevice*>* devices = [AVCaptureDevice devicesWithMediaType:AVMediaTypeVideo];
    int i = 0;
    for (AVCaptureDevice* device in devices) {
        const char* utf8 = [[device localizedName] UTF8String];
        std::string name = (utf8 && *utf8) ? std::string(utf8) : ("Camera " + std::to_string(i));
        out.push_back(CameraDevice{i, std::move(name)});
        ++i;
    }
    return out;
}

std::vector<int> preferredCaptureApis() {
    // CAP_ANY in case OpenCV was built without AVFoundation.
    return {cv::CAP_AVFOUNDATION, cv::CAP_ANY};
}

} // namespace livim
