#pragma once

#include <cstdint>
#include <string>
#include "engine/blizzard-core/files/ArchiveNames.h"
#include "engine/blizzard-core/files/FileKey.h"

/// A file in words: its name, for a number the one the tables of names in the archives give it, else its number. The client itself does not ask
/// them when it has a storage; a scene that looks for a file by its name does.
inline std::string NameOf(FileKey file) {
    const char* const name = file.IsNumber() ? ArchiveNames::Find(file.GetNumber()) : file.GetName();
    return name ? name : FileText(file).Get();
}
