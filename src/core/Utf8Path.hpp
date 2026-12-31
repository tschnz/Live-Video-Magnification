#pragma once

#include <filesystem>
#include <string>

namespace livim {

// On Windows, std::filesystem::path reads a std::string in the ANSI code page. Qt and OpenCV use UTF-8.
inline std::filesystem::path pathFromUtf8(const std::string& s) {
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

inline std::string pathToUtf8(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

} // namespace livim
