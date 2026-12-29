#include "engine/blizzard-core/files/ArchiveNames.h"
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include "engine/blizzard-core/files/SFile2-Core.h"
#include "engine/formats/names/FileNames.h"

namespace {

/// What the engine keeps a path in.
constexpr size_t PATH_BYTES = 260;

struct Names {
    Formats::FileNames tables;
    std::atomic<bool> areRead;
    /// One that reads a table may ask for a name itself, by way of an extension.
    std::recursive_mutex lock;
    bool isReading = false;
    /// The files looked for by their number, empty for one that is not there.
    std::unordered_map<uint32_t, std::string> unnamed;
};

/// Never destroyed: another thread may still ask while the process ends.
Names& s_names = *new Names;

bool ReadWhole(const char* name, std::vector<std::byte>& bytes) {
    SFileImpl* file = nullptr;

    if (!SFileOpenFile(name, &file)) {
        return false;
    }

    bytes.resize(SFileGetFileSize(file, nullptr));
    const bool read = bytes.empty() || SFileReadFile(file, bytes.data(), static_cast<uint32_t>(bytes.size()), nullptr, nullptr, 0);
    SFileCloseFile(file);
    return read;
}

void ReadTables() {
    const std::lock_guard lock(s_names.lock);

    if (s_names.areRead || s_names.isReading) {
        return;
    }

    s_names.isReading = true;

    for (const char* table : Formats::FileNames::TABLES) {
        for (const std::string& candidate : Formats::FileNames::Candidates(table)) {
            std::vector<std::byte> bytes;

            if (!ReadWhole(candidate.c_str(), bytes)) {
                continue;
            }

            Formats::ReadReport report;
            report.file = candidate;

            if (!s_names.tables.Add(std::move(bytes), table, report)) {
                fprintf(stderr, "Table of file names refused: %s\n", report.Text().c_str());
            }

            break;
        }
    }

    s_names.isReading = false;
    s_names.areRead = true;
}

} // namespace

const char* ArchiveNames::Find(uint32_t number) {
    if (!s_names.areRead) {
        ReadTables();
    }

    if (const std::string_view name = s_names.tables.Find(number); !name.empty() && name.size() < PATH_BYTES) {
        return name.data();
    }

    const std::lock_guard lock(s_names.lock);
    const auto [known, isNew] = s_names.unnamed.try_emplace(number);
    std::string& name = known->second;

    if (isNew) {
        for (const char* extension : { "blp", "m2", "skin", "skel", "anim", "bone", "wmo", "adt", "ogg", "mp3", "wav" }) {
            name = Formats::FileNames::Fallback(number, extension);
            char path[PATH_BYTES];
            SFILE_TYPE type;

            if (System_SFile2::FindNamedFile(name.c_str(), path, sizeof(path), 0, &type, nullptr, nullptr)) {
                break;
            }

            name.clear();
        }
    }

    return name.empty() ? nullptr : name.c_str();
}
