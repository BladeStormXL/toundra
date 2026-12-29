#include "engine/casc/Utf8Path.h"
#include <algorithm>
#include <windows.h>

namespace Casc {

std::filesystem::path PathOf(std::string_view text) {
    const int bytes = static_cast<int>(text.size());

    for (const auto& [codePage, flags] : { std::pair<UINT, DWORD>(CP_UTF8, MB_ERR_INVALID_CHARS), std::pair<UINT, DWORD>(CP_ACP, 0) }) {
        if (const int size = bytes ? MultiByteToWideChar(codePage, flags, text.data(), bytes, nullptr, 0) : 0; size > 0) {
            std::wstring wide(static_cast<size_t>(size), L'\0');
            MultiByteToWideChar(codePage, flags, text.data(), bytes, wide.data(), size);
            return std::filesystem::path(std::move(wide));
        }
    }

    return {};
}

std::string TextOf(const std::filesystem::path& path) {
    const std::wstring& wide = path.native();
    const int length = static_cast<int>(wide.size());
    std::string text(static_cast<size_t>(length ? WideCharToMultiByte(CP_UTF8, 0, wide.data(), length, nullptr, 0, nullptr, nullptr) : 0), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), length, text.data(), static_cast<int>(text.size()), nullptr, nullptr);
    return text;
}

bool IsPlainPath(std::string_view path) {
    const auto plain = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == '/'; };
    return !path.empty() && path.front() != '/' && path.find("..") == std::string_view::npos && std::ranges::all_of(path, plain);
}

} // namespace Casc
