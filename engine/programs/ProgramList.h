#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include "engine/programs/Signature.h"

namespace Programs {

/// The one program of a list that is in no folder: what the client loads by itself.
constexpr std::string_view HOST_FILE = "WarcraftXL64.dll";
/// The folder of all the others, with its separator.
constexpr std::string_view EXTENSIONS_FOLDER = "Extensions\\";

/**
 * Whether a list may name this path: HOST_FILE, or a file in a folder of EXTENSIONS_FOLDER. Letters, digits, '_', '-', '.' and spaces between
 * its separators; no part that Windows reads as another one (a dot or a space at its end, the name of a device); one of a few extensions.
 */
bool IsProgramPath(std::string_view path);
/// Whether it is a file of settings (.ini): the extension makes and writes it, so its content is never checked after it was put there.
bool IsSettingsPath(std::string_view path);
/// In lower case: two paths with the same one are one file.
std::string FoldPath(std::string_view path);
/// The folder of an extension, "Extensions\name", folded; empty for HOST_FILE.
std::string ExtensionOf(std::string_view path);

struct ListedFile {
    std::string path;
    uint64_t size = 0;
    Digest digest;
    /// Put there when there is none, and never touched afterwards.
    bool isSettings = false;
};

/**
 * The file "files.txt" of a storage: the programs of one set. Every line ends with a line feed; the first ones are in this order:
 *
 *   toundra-files 1
 *   number <a number that grows from one set to the next>
 *   least-build <the oldest build of the client that can use the set>
 *   server <host>                          one line for each name the server has
 *   file <size> <SHA-256> <path>           a program
 *   settings <size> <SHA-256> <path>       a .ini
 *   gone <path>                            what an older set had and nobody may load any more
 */
struct ProgramList {
    static constexpr size_t MOST_BYTES = 1 << 20;
    static constexpr size_t MOST_LINES = 8192;
    static constexpr uint64_t MOST_FILE = 256 << 20;
    static constexpr uint64_t MOST_TOTAL = 1024 << 20;

    uint64_t number = 0;
    uint64_t leastBuild = 0;
    std::vector<std::string> servers;
    std::vector<ListedFile> files;
    std::vector<std::string> gone;

    /// Anything that is not exactly as above is refused, with the reason.
    static bool Parse(std::string_view text, ProgramList& list, std::string& error);
    bool IsFor(std::string_view host) const;
};

} // namespace Programs
