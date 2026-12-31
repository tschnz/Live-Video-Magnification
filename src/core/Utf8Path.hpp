#pragma once

#include <filesystem>
#include <string>

namespace livim {

// Qt and OpenCV take paths as UTF-8, but std::filesystem::path reads a std::string in the ANSI code
// page on Windows.
inline std::filesystem::path pathFromUtf8(const std::string& s) {
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

inline std::string pathToUtf8(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

} // namespace livim
