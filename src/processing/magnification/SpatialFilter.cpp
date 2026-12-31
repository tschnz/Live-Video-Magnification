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
        // Odd dimensions only reconstruct with an explicit size.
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

} // namespace livim
