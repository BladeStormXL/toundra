#include "engine/programs/Disk.h"
#include <algorithm>
#include <chrono>
#include <system_error>
#include <thread>
#include <windows.h>
#include "engine/casc/DiskHandle.h"
#include "engine/casc/Utf8Path.h"

namespace Programs::Disk {

namespace fs = std::filesystem;
using namespace std::chrono_literals;

/// A program that looks for viruses holds a new file for a moment.
static constexpr std::chrono::milliseconds PATIENCE = 3s;
static constexpr std::chrono::milliseconds PAUSE = 50ms;

std::string ReasonOf(uint32_t error) {
    return "Windows error " + std::to_string(error) + ", " + std::system_category().message(static_cast<int>(error));
}

std::wstring Long(const fs::path& path) {
    const std::wstring& text = path.native();
    return text.size() < 240 || text.starts_with(L"\\\\") ? text : L"\\\\?\\" + text;
}

static DWORD AttributesOf(const fs::path& path) {
    return GetFileAttributesW(Long(path).c_str());
}

bool IsThere(const fs::path& path) {
    if (AttributesOf(path) != INVALID_FILE_ATTRIBUTES) {
        return true;
    }

    const DWORD error = GetLastError();
    return error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND;
}

bool IsLink(const fs::path& path) {
    WIN32_FIND_DATAW found;
    const HANDLE search = FindFirstFileW(Long(path).c_str(), &found);

    if (search == INVALID_HANDLE_VALUE) {
        return false;
    }

    FindClose(search);
    return (found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(found.dwReserved0);
}

bool IsFolder(const fs::path& path) {
    const DWORD attributes = AttributesOf(path);
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) && !IsLink(path);
}

bool IsHeld(uint32_t error) {
    return error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION || error == ERROR_ACCESS_DENIED || error == ERROR_USER_MAPPED_FILE;
}

bool Insist(const std::function<bool()>& step, uint32_t& error) {
    for (const auto end = std::chrono::steady_clock::now() + PATIENCE;;) {
        if (step()) {
            return true;
        }

        error = GetLastError();

        if (!IsHeld(error) || std::chrono::steady_clock::now() >= end) {
            return false;
        }

        std::this_thread::sleep_for(PAUSE);
    }
}

bool Move(const fs::path& from, const fs::path& to, std::string& error) {
    uint32_t reason = 0;

    if (Insist([&] { return MoveFileExW(Long(from).c_str(), Long(to).c_str(), MOVEFILE_WRITE_THROUGH | MOVEFILE_COPY_ALLOWED) != 0; }, reason)) {
        return true;
    }

    error = Casc::TextOf(from) + " cannot be moved to " + Casc::TextOf(to) + ": " + ReasonOf(reason);
    return false;
}

bool MakeFolder(const fs::path& path, std::string& error) {
    const auto isMade = [&path] {
        const DWORD attributes = AttributesOf(path);
        return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
    };

    if (isMade()) {
        return true;
    }

    if (path.has_parent_path() && path.parent_path() != path && !MakeFolder(path.parent_path(), error)) {
        return false;
    }

    const bool isNew = CreateDirectoryW(Long(path).c_str(), nullptr) != 0;
    const DWORD reason = GetLastError();

    // Another client may have made it meanwhile.
    if (isNew || isMade()) {
        return true;
    }

    error = Casc::TextOf(path) + " cannot be made: " + ReasonOf(reason);
    return false;
}

/// Both separators and both cases of a letter are one here.
static std::string Alike(std::string_view text) {
    std::string alike(text);
    std::ranges::transform(alike, alike.begin(), [](char c) { return c == '/' ? '\\' : c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    return alike;
}

std::string WithoutFolder(std::string_view text, const fs::path& folder, std::string_view name) {
    std::string way = Alike(Casc::TextOf(folder));

    while (way.ends_with('\\')) {
        way.pop_back();
    }

    std::string out(text);
    std::string alike = Alike(text);

    for (size_t at = 0; !way.empty() && (at = alike.find(way, at)) != std::string::npos;) {
        const size_t end = at + way.size();
        const char next = end < alike.size() ? alike[end] : ' ';

        if (next == '\\') {
            out.erase(at, way.size() + 1);
            alike.erase(at, way.size() + 1);
        } else if (next == ' ' || next == ':') {
            out.replace(at, way.size(), name);
            alike.replace(at, way.size(), name);
            at += name.size();
        } else {
            at = end;
        }
    }

    return out;
}

std::optional<std::vector<uint8_t>> ReadSmall(const fs::path& path, size_t most) {
    const Casc::DiskHandle file(Long(path), Casc::DiskMode::Read);
    uint64_t size = 0;

    if (!file || !file.GetSize(size) || size > most) {
        return std::nullopt;
    }

    std::vector<uint8_t> bytes(static_cast<size_t>(size));

    if (!file.ReadAt(0, bytes)) {
        return std::nullopt;
    }

    return bytes;
}

bool WriteNew(const fs::path& path, Casc::Bytes bytes, std::string& error) {
    const Casc::DiskHandle file(Long(path), Casc::DiskMode::WriteNew);

    if (file && file.WriteAt(0, bytes) && file.Flush()) {
        return true;
    }

    const DWORD reason = GetLastError();
    error = Casc::TextOf(path) + " cannot be written: " + ReasonOf(reason);
    return false;
}

bool WriteWhole(const fs::path& path, std::string_view text, std::string& error) {
    fs::path made = path;
    made += ".new";
    uint32_t reason = 0;
    DeleteFileW(Long(made).c_str());

    if (!WriteNew(made, std::vector<uint8_t>(text.begin(), text.end()), error)) {
        DeleteFileW(Long(made).c_str());
        return false;
    }

    if (!Insist([&] { return MoveFileExW(Long(made).c_str(), Long(path).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0; }, reason)) {
        error = Casc::TextOf(path) + " cannot be written: " + ReasonOf(reason);
        DeleteFileW(Long(made).c_str());
        return false;
    }

    return true;
}

} // namespace Programs::Disk
