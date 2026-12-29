#pragma once

// The list of the functions a hook can be put on, as HookList (third-party/hook-list) puts it into the program, in a section of its own, and the
// client reads it. It belongs to one build: it carries the identity the linker gave to the program and to its debug information.

#include <cstdint>
#include <string_view>

namespace HookList {
    constexpr char MAGIC[8] = { 'H', 'O', 'O', 'K', 'S', '0', '0', '1' };

    constexpr char SECTION[8] = { '.', 'h', 'o', 'o', 'k', 's' };

    struct Header {
        char magic[8];
        uint8_t identity[16]; // of the program, as its debug directory has it
        uint32_t age;
        uint32_t entries;
        uint32_t textSize; // the texts follow the entries
        uint32_t reserved;
    };

    enum Flags : uint32_t {
        POINT = 1,      // the name is that of a marked point
        NO_PLACE = 2,   // the function is in the program, compiled without a place
        KEPT = 4,       // without a place on purpose: it decides what an addon may do
        COPIED = 8,     // written inline: some callers hold a copy of it
        VARIADIC = 16,  // takes a varying number of arguments: a hook cannot pass them on
    };

    // Sorted by `name`, then by `signature`.
    struct Entry {
        uint64_t name;
        uint64_t signature;
        uint64_t layout;
        uint32_t address; // from the start of the program in memory
        uint32_t flags;
        uint32_t line;
        uint32_t text; // three texts, each with its zero: the name, the signature, the file
    };

    static_assert(sizeof(Header) == 40 && sizeof(Entry) == 40);

    constexpr uint64_t Hash(std::string_view text, uint64_t hash = 0xCBF29CE484222325ull) {
        for (const char c : text) {
            hash = (hash ^ static_cast<uint8_t>(c)) * 0x100000001B3ull;
        }

        return hash;
    }

    // Sixteen bytes before an entry and two at it (cmake/Hooks.cmake).
    constexpr uint32_t PLACE_BEFORE = 16;
}
