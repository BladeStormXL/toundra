#include "engine/casc/NameHash.h"
#include <bit>

namespace Casc {

namespace {

uint32_t Normal(char letter) {
    if (letter == '/') {
        return '\\';
    }

    return static_cast<uint8_t>(letter >= 'a' && letter <= 'z' ? letter - 32 : letter);
}

/// Four letters, the first one lowest; what follows the name counts as zeros.
uint32_t Word(std::string_view name, size_t at) {
    uint32_t word = 0;

    for (size_t i = 0; i < 4 && at + i < name.size(); i++) {
        word |= Normal(name[at + i]) << 8 * i;
    }

    return word;
}

} // namespace

uint64_t NameHash(std::string_view name) {
    uint32_t a = 0xDEADBEEF + static_cast<uint32_t>(name.size());
    uint32_t b = a;
    uint32_t c = a;

    if (name.empty()) {
        return static_cast<uint64_t>(c) << 32 | b;
    }

    size_t at = 0;

    for (; name.size() - at > 12; at += 12) {
        a += Word(name, at);
        b += Word(name, at + 4);
        c += Word(name, at + 8);
        a = (a - c) ^ std::rotl(c, 4);
        c += b;
        b = (b - a) ^ std::rotl(a, 6);
        a += c;
        c = (c - b) ^ std::rotl(b, 8);
        b += a;
        a = (a - c) ^ std::rotl(c, 16);
        c += b;
        b = (b - a) ^ std::rotl(a, 19);
        a += c;
        c = (c - b) ^ std::rotl(b, 4);
        b += a;
    }

    a += Word(name, at);
    b += Word(name, at + 4);
    c += Word(name, at + 8);
    c = (c ^ b) - std::rotl(b, 14);
    a = (a ^ c) - std::rotl(c, 11);
    b = (b ^ a) - std::rotl(a, 25);
    c = (c ^ b) - std::rotl(b, 16);
    a = (a ^ c) - std::rotl(c, 4);
    b = (b ^ a) - std::rotl(a, 14);
    c = (c ^ b) - std::rotl(b, 24);
    return static_cast<uint64_t>(c) << 32 | b;
}

} // namespace Casc
