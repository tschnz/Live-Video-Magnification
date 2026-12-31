#pragma once

#include <opencv2/core/utils/logger.hpp>

namespace livim {

// A tag of our own, so our level is independent of OpenCV's.
inline cv::utils::logging::LogTag logTag{"livim", cv::utils::logging::LOG_LEVEL_WARNING};

// For both. Call it before starting threads.
inline void setLogLevels(cv::utils::logging::LogLevel level) {
    cv::utils::logging::setLogLevel(level);
    logTag.level = level;
}

} // namespace livim

// Usage: LIVIM_LOG_ERROR("cannot open " << path);
#define LIVIM_LOG_ERROR(...) CV_LOG_ERROR(&livim::logTag, __VA_ARGS__)
#define LIVIM_LOG_WARNING(...) CV_LOG_WARNING(&livim::logTag, __VA_ARGS__)
#define LIVIM_LOG_INFO(...) CV_LOG_INFO(&livim::logTag, __VA_ARGS__)
