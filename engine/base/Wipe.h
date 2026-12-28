#pragma once

#include <cstddef>
#include <span>

/// Writes zeros over a secret the client has no more use for. The compiler leaves out a memset of bytes nothing reads
/// afterwards; it keeps this.
inline void Wipe(std::span<std::byte> secret) {
    volatile std::byte* bytes = secret.data();

    for (size_t i = 0; i < secret.size(); i++) {
        bytes[i] = std::byte{ 0 };
    }
}

/// The same for a text, to its end. Only for a copy the client made: a string of Lua is shared by all that equal it, and is
/// never written to.
inline void WipeText(char* secret) {
    for (volatile char* letter = secret; *letter; letter++) {
        *letter = '\0';
    }
}
