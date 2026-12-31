#pragma once

#include <string>

#include <opencv2/videoio.hpp>

#include "export/IExportFrameSource.hpp"

namespace livim {

// Reads through its own cv::VideoCapture, independent of the live FileSource.
class FileExportFrameSource : public IExportFrameSource {
public:
    // endFrame is exclusive, -1 = to the end.
    FileExportFrameSource(std::string path, int startFrame = 0, int endFrame = -1);

    bool     open() override;
    int      frameCount() const override { return frameCount_; }
    cv::Size size() const override { return size_; }
    bool     next(cv::Mat& outBgr) override;
    void     close() override;

private:
    std::string      path_;
    int              startFrame_;
    int              endFrame_;
    cv::VideoCapture cap_;
    int              frameCount_ = -1; // after trimming; -1 = unknown
    int              delivered_ = 0;
    cv::Size         size_{0, 0};
};

} // namespace livim
