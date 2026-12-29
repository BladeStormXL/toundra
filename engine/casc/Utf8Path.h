#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace Casc {

/// The texts of the client are UTF-8; one that is not, of a settings file another program saved, is in the code page of the system.
std::filesystem::path PathOf(std::string_view text);
/// In UTF-8, whatever the text the path was made of.
std::string TextOf(const std::filesystem::path& path);
/// Whether the path a server gives can be one below another: letters, digits, _ - . and / only, and no way up.
bool IsPlainPath(std::string_view path);

} // namespace Casc
