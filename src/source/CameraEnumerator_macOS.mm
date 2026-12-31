#include "source/CameraEnumerator.hpp"

// Opening a device needs NSCameraUsageDescription in Info.plist (cmake/Info.plist.in).

#import <AVFoundation/AVFoundation.h>

#include <string>
#include <utility>

#include <opencv2/videoio.hpp>

namespace livim {

std::vector<CameraDevice> enumerateCameras() {
    std::vector<CameraDevice> out;

    // Must match CvCaptureCAM::startCaptureDevice in OpenCV's cap_avfoundation_mac.mm, including the
    // deprecated calls. Otherwise an index opens another camera than the one listed.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    NSArray<AVCaptureDevice*>* devices = [[AVCaptureDevice devicesWithMediaType:AVMediaTypeVideo]
        arrayByAddingObjectsFromArray:[AVCaptureDevice devicesWithMediaType:AVMediaTypeMuxed]];
#pragma clang diagnostic pop
    devices = [devices sortedArrayUsingComparator:^NSComparisonResult(AVCaptureDevice* a, AVCaptureDevice* b) {
        return [a.uniqueID compare:b.uniqueID];
    }];

    int i = 0;
    for (AVCaptureDevice* device in devices) {
        const char* utf8 = [[device localizedName] UTF8String];
        std::string name = (utf8 && *utf8) ? std::string(utf8) : ("Camera " + std::to_string(i));
        out.push_back(CameraDevice{i, std::move(name), [[device uniqueID] UTF8String]});
        ++i;
    }
    return out;
}

// Without permission, OpenCV asks for it itself and runs the main run loop meanwhile. Qt timers then fire
// inside VideoCapture::open() and deadlock on the PlaybackController mutex.
void requestCameraAccess(std::function<void(bool granted)> done) {
    const AVAuthorizationStatus status =
        [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo];
    if (status != AVAuthorizationStatusNotDetermined) {
        done(status == AVAuthorizationStatusAuthorized);
        return;
    }
    [AVCaptureDevice requestAccessForMediaType:AVMediaTypeVideo
                             completionHandler:^(BOOL granted) {
                                 dispatch_async(dispatch_get_main_queue(), ^{ done(granted); });
                             }];
}

std::vector<int> preferredCaptureApis() {
    // CAP_ANY in case OpenCV was built without AVFoundation.
    return {cv::CAP_AVFOUNDATION, cv::CAP_ANY};
}

} // namespace livim
