#pragma once

#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

// After the reference src/main/magnification/SpatialFilter.cpp. All images are CV_32F.
namespace livim {

// Both dimensions of the smallest level stay above 5.
int calculateMaxLevels(cv::Size size);

// pyr[levels - 1] is the smallest. The full-resolution image is not stored.
void buildGaussPyr(const cv::Mat& img, int levels, std::vector<cv::Mat>& pyr);

void collapseGaussPyr(const cv::Mat& smallest, int levels, cv::Size size, cv::Mat& dst);

// pyr[0] is the finest band, pyr[levels] the lowpass residual.
void buildLaplacePyr(const cv::Mat& img, int levels, std::vector<cv::Mat>& pyr);

void collapseLaplacePyr(const std::vector<cv::Mat>& pyr, int levels, cv::Mat& dst);

} // namespace livim
