#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace Casc {

/// The texts of the client are UTF-8; a path made of a plain text would be read in the code page of the system.
inline std::filesystem::path PathOf(std::string_view text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

inline std::string TextOf(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

} // namespace Casc
