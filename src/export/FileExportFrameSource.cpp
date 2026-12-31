#include "export/FileExportFrameSource.hpp"

#include <algorithm>
#include <utility>

#include "core/Log.hpp"
#include "source/CaptureInfo.hpp"

namespace livim {

FileExportFrameSource::FileExportFrameSource(std::string path, int startFrame, int endFrame)
    : path_(std::move(path)), startFrame_(std::max(0, startFrame)), endFrame_(endFrame) {}

bool FileExportFrameSource::open() {
    if (!cap_.open(path_)) {
        LIVIM_LOG_ERROR("cannot open " << path_);
        return false;
    }

    const double total = cap_.get(cv::CAP_PROP_FRAME_COUNT);
    const int totalFrames = total > 0.0 ? static_cast<int>(total) : -1;
    LIVIM_LOG_INFO("opened " << path_ << ": " << captureInfo(cap_) << ", " << total << " frames");

    int end = endFrame_;
    if (totalFrames > 0) {
        if (end < 0 || end > totalFrames) end = totalFrames;
        const int start = std::min(startFrame_, totalFrames);
        frameCount_ = std::max(0, end - start);
    } else {
        frameCount_ = -1;
    }
    endFrame_ = end;

    if (startFrame_ > 0) cap_.set(cv::CAP_PROP_POS_FRAMES, static_cast<double>(startFrame_));

    int w = static_cast<int>(cap_.get(cv::CAP_PROP_FRAME_WIDTH));
    int h = static_cast<int>(cap_.get(cv::CAP_PROP_FRAME_HEIGHT));
    if (w <= 0 || h <= 0) {
        cv::Mat probe;
        if (!cap_.read(probe)) return false;
        w = probe.cols;
        h = probe.rows;
        cap_.set(cv::CAP_PROP_POS_FRAMES, static_cast<double>(startFrame_));
    }
    size_ = cv::Size(w, h);
    delivered_ = 0;
    return true;
}

bool FileExportFrameSource::next(cv::Mat& outBgr) {
    if (endFrame_ >= 0 && startFrame_ + delivered_ >= endFrame_) return false;
    if (!cap_.read(outBgr)) {
        if (endFrame_ >= 0)
            LIVIM_LOG_WARNING("cannot read frame " << startFrame_ + delivered_ << ", the export ends before frame "
                                                   << endFrame_);
        return false;
    }
    ++delivered_;
    return true;
}

void FileExportFrameSource::close() {
    if (cap_.isOpened()) cap_.release();
}

} // namespace livim
