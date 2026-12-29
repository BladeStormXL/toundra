#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "engine/casc/Bytes.h"

/** The steps on the disk this library is made of. Where one takes an `error`, it gets the reason when the answer is false. */
namespace Programs::Disk {

/// The last error of the system, in words.
std::string ReasonOf(uint32_t error);
/// A path in the form that has no limit of length.
std::wstring Long(const std::filesystem::path& path);
/// Also for a link whose target is gone, and for what cannot be asked.
bool IsThere(const std::filesystem::path& path);
/// Whether it leads to another place.
bool IsLink(const std::filesystem::path& path);
/// A folder, and no link to one.
bool IsFolder(const std::filesystem::path& path);
/// Whether another program may let go of the file soon.
bool IsHeld(uint32_t error);
/// Repeats a step of the system for some seconds while somebody holds the file. False with the last error.
bool Insist(const std::function<bool()>& step, uint32_t& error);
/// Never over a file that is there.
bool Move(const std::filesystem::path& from, const std::filesystem::path& to, std::string& error);
/// Those above it too.
bool MakeFolder(const std::filesystem::path& path, std::string& error);
/// A text without the way to a folder: what is in it is named from there, and the folder itself by `name`. For what people pass on.
std::string WithoutFolder(std::string_view text, const std::filesystem::path& folder, std::string_view name);
/// A whole file. Nothing when it is not there, is larger, or cannot be read.
std::optional<std::vector<uint8_t>> ReadSmall(const std::filesystem::path& path, size_t most);
/// A new file, on the disk itself when this returns.
bool WriteNew(const std::filesystem::path& path, Casc::Bytes bytes, std::string& error);
/// Over the one that is there: who reads it finds the old one or the new one.
bool WriteWhole(const std::filesystem::path& path, std::string_view text, std::string& error);

} // namespace Programs::Disk
