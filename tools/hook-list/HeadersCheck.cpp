// All the headers of the hooks in one program, after windows.h with its macros, against the list inside the client they were made from: each
// function must be there once, under its name and its signature, able to carry a hook and with the same layout. See headers-check.sh, which
// makes headers.inc and functions.inc.
//
//   HeadersCheck <client.exe>        Exit code: 0 all hold, 1 some do not (each is printed), 2 no list to read.
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>
#include <type_traits>
#include <vector>
#include "headers.inc"
#include "wxl/hooks/Version.h"
#include "game/extensions/HookListFormat.h"

namespace {
    struct Row {
        const char* name;
        uint64_t signature;
        uint64_t layout;
    };

    template <class T> constexpr Row Of() {
        static_assert(std::is_function_v<typename T::Function>);
        return { T::Name, T::Signature, T::Layout };
    }

    const Row ROWS[] = {
#include "functions.inc"
    };

    // The way to a base: a frame has its layout behind its scripts, and const stays.
    using wxl::hooks::types::CLayoutFrame, wxl::hooks::types::CSimpleFrame;
    static_assert(std::is_same_v<decltype(wxl::hooks::Base<CLayoutFrame>(static_cast<const CSimpleFrame*>(nullptr))), const CLayoutFrame*>);
    static_assert(wxl::hooks::BaseAt<CSimpleFrame, CLayoutFrame> == wxl::hooks::NO_BASE);

    template <class T> T At(const std::vector<char>& bytes, size_t offset) {
        T value{};

        if (offset + sizeof(T) <= bytes.size()) {
            memcpy(&value, bytes.data() + offset, sizeof(T));
        }

        return value;
    }
}

int main(int argc, char** argv) {
    std::ifstream in(argc == 2 ? argv[1] : "", std::ios::binary);
    const std::vector<char> bytes{ std::istreambuf_iterator<char>(in), {} };
    const size_t at = At<uint32_t>(bytes, 0x3C);
    const auto head = At<IMAGE_NT_HEADERS64>(bytes, at);
    size_t list = 0;

    for (int i = 0; i < head.FileHeader.NumberOfSections; i++) {
        const auto section = At<IMAGE_SECTION_HEADER>(bytes, at + sizeof(IMAGE_NT_HEADERS64) + i * sizeof(IMAGE_SECTION_HEADER));

        if (!memcmp(section.Name, HookList::SECTION, sizeof(section.Name))) {
            list = section.PointerToRawData;
        }
    }

    const auto header = At<HookList::Header>(bytes, list);

    if (!list || memcmp(header.magic, HookList::MAGIC, sizeof(header.magic))) {
        puts("no list of hooks in this program");
        return 2;
    }

    std::vector<HookList::Entry> entries(header.entries);
    std::set<uint32_t> hookable, met;

    for (size_t i = 0; i < entries.size(); i++) {
        entries[i] = At<HookList::Entry>(bytes, list + sizeof(header) + i * sizeof(HookList::Entry));

        if (!(entries[i].flags & ~uint32_t{ HookList::POINT })) {
            hookable.insert(entries[i].address);
        }
    }

    int wrong = 0;

    for (const Row& row : ROWS) {
        const uint64_t name = HookList::Hash(row.name);
        const auto isIt = [&](const HookList::Entry& entry) { return entry.name == name && entry.signature == row.signature; };
        const auto found = std::find_if(entries.begin(), entries.end(), isIt);
        const bool isRight = found != entries.end() && std::find_if(found + 1, entries.end(), isIt) == entries.end() && !(found->flags & ~uint32_t{ HookList::POINT }) && found->layout == row.layout;

        if (!isRight) {
            printf("WRONG %s\n", row.name);
            wrong++;
        } else if (!met.insert(found->address).second) {
            printf("TWICE %s\n", row.name);
            wrong++;
        }
    }

    printf("%zu functions of the headers of %s %d (%s), %d wrong; the program has %zu that can be hooked\n", std::size(ROWS), WXL_HOOKS_CLIENT, WXL_HOOKS_CLIENT_BUILD, WXL_HOOKS_CLIENT_COMMIT, wrong, hookable.size());
    return wrong || std::size(ROWS) != WXL_HOOKS_FUNCTIONS;
}
