#include "processing/magnification/SpatialFilter.hpp"

namespace livim {

int calculateMaxLevels(cv::Size s) {
    int levels = 0;
    while (s.width > 5 && s.height > 5) {
        s = cv::Size((1 + s.width) / 2, (1 + s.height) / 2);
        ++levels;
    }
    return levels;
}

void buildGaussPyr(const cv::Mat& img, int levels, std::vector<cv::Mat>& pyr) {
    pyr.clear();
    cv::Mat current = img;
    for (int level = 0; level < levels; ++level) {
        cv::Mat down;
        cv::pyrDown(current, down);
        pyr.push_back(down);
        current = down;
    }
}

void collapseGaussPyr(const cv::Mat& smallest, int levels, cv::Size size, cv::Mat& dst) {
    cv::Mat current = smallest;
    for (int level = 0; level < levels; ++level) {
        cv::Mat up;
        cv::pyrUp(current, up);
        current = up;
    }
    cv::resize(current, dst, size);
}

void buildLaplacePyr(const cv::Mat& img, int levels, std::vector<cv::Mat>& pyr) {
    pyr.clear();
    cv::Mat current = img;
    for (int level = 0; level < levels; ++level) {
        cv::Mat down, up, band;
        cv::pyrDown(current, down);
        // Explicit size, so odd dimensions reconstruct exactly.
        cv::pyrUp(down, up, current.size());
        cv::subtract(current, up, band);
        pyr.push_back(band);
        current = down;
    }
    pyr.push_back(current);
}

void collapseLaplacePyr(const std::vector<cv::Mat>& pyr, int levels, cv::Mat& dst) {
    if (levels <= 0) {
        dst = pyr[0].clone();
        return;
    }
    cv::Mat current = pyr[levels];
    for (int level = levels - 1; level >= 0; --level) {
        cv::Mat up, next;
        cv::pyrUp(current, up, pyr[level].size());
        cv::add(up, pyr[level], next);
        current = next;
    }
    dst = current;
}

void img2tempMat(const cv::Mat& frame, cv::Mat& dst, int maxImages) {
    cv::Mat reshaped = frame.reshape(frame.channels(), frame.cols * frame.rows);
    if (!(reshaped.type() == CV_32FC1 || reshaped.type() == CV_32FC3)) {
        reshaped.convertTo(reshaped, reshaped.channels() == 1 ? CV_32FC1 : CV_32FC3);
    }

    if (dst.cols == 0) {
        reshaped.copyTo(dst);
    } else {
        cv::Mat combined;
        cv::hconcat(dst, reshaped, combined);
        dst = combined;
    }

    if (maxImages > 0 && dst.cols > maxImages) {
        cv::Mat trimmed;
        dst.colRange(dst.cols - maxImages, dst.cols).copyTo(trimmed);
        dst = trimmed;
    }
}

void tempMat2img(const cv::Mat& src, int position, cv::Size frameSize, cv::Mat& frame) {
    cv::Mat line = src.col(position).clone();
    frame = line.reshape(line.channels(), frameSize.height).clone();
}

} // namespace livim
