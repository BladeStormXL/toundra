#pragma once

#include <cstdint>

// The parts of an x64 program file that HookList reads and writes, so that it builds on any system: the client can be built on another one
// than Windows, and HookList runs during that build. The numbers of a program file are little-endian, as those of the computers it is built on.
namespace ProgramFile {

constexpr uint32_t SIGNATURE = 0x00004550; // "PE", two zeros
constexpr uint32_t HOLDS_DATA = 0x00000040;
constexpr uint32_t IS_READ = 0x40000000;
constexpr uint32_t DIRECTORY_OF_DEBUG = 6;
constexpr uint32_t DEBUG_IS_PDB = 2;
/// Where the start of a file says where its headers are.
constexpr uint32_t PLACE_OF_HEADERS = 0x3C;

struct Directory {
    uint32_t address;
    uint32_t size;
};

#pragma pack(push, 4)
struct Headers {
    uint32_t signature;

    uint16_t machine;
    uint16_t sectionCount;
    uint32_t time;
    uint32_t symbolTable;
    uint32_t symbolCount;
    uint16_t optionalSize;
    uint16_t characteristics;

    // The part named optional, which a program always has.
    uint16_t magic;
    uint8_t linkerVersion[2];
    uint32_t codeSize;
    uint32_t dataSize;
    uint32_t emptyDataSize;
    uint32_t entry;
    uint32_t codeStart;
    uint64_t imageBase;
    uint32_t sectionAlignment;
    uint32_t fileAlignment;
    uint16_t systemMajor;
    uint16_t systemMinor;
    uint16_t imageMajor;
    uint16_t imageMinor;
    uint16_t subsystemMajor;
    uint16_t subsystemMinor;
    uint32_t unusedVersion;
    uint32_t imageSize;
    uint32_t headersSize;
    uint32_t checkSum;
    uint16_t subsystem;
    uint16_t dllCharacteristics;
    uint64_t stackReserve;
    uint64_t stackCommit;
    uint64_t heapReserve;
    uint64_t heapCommit;
    uint32_t loaderFlags;
    uint32_t directoryCount;
    Directory directories[16];
};
#pragma pack(pop)

/// Where the sections are counted from, with the size the headers say.
constexpr uint32_t OPTIONAL_START = 24;

struct Section {
    char name[8];
    uint32_t virtualSize;
    uint32_t address;
    uint32_t rawSize;
    uint32_t rawStart;
    uint32_t relocations;
    uint32_t lines;
    uint16_t relocationCount;
    uint16_t lineCount;
    uint32_t characteristics;
};

struct Debug {
    uint32_t characteristics;
    uint32_t time;
    uint16_t major;
    uint16_t minor;
    uint32_t type;
    uint32_t size;
    uint32_t address;
    uint32_t rawStart;
};

static_assert(sizeof(Headers) == 264 && sizeof(Section) == 40 && sizeof(Debug) == 28);

} // namespace ProgramFile
