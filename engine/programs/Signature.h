#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include "engine/casc/Bytes.h"

namespace Programs {

/** A SHA-256. */
struct Digest {
    std::array<uint8_t, 32> bytes{};

    bool operator==(const Digest&) const = default;
    /// 64 digits, in lower case.
    std::string Text() const;
    /// The same in groups of four, two lines of eight, for people.
    std::string Spaced() const;
    /// False for anything but 64 digits.
    static bool Parse(std::string_view text, Digest& digest);
    /// As a person writes it: with spaces, dashes or colons between the digits, or none.
    static bool ParseTyped(std::string_view text, Digest& digest);
    /// False when the system does not give it.
    static bool Of(Casc::Bytes bytes, Digest& digest);
};

/** Makes the SHA-256 of bytes that come one part after the other. */
class Hasher {
    public:
    Hasher();
    ~Hasher();
    Hasher(const Hasher&) = delete;
    Hasher& operator=(const Hasher&) = delete;

    void Add(Casc::Bytes bytes);
    /// Once. False when the system failed at any step.
    bool Finish(Digest& digest);

    private:
    struct State;
    std::unique_ptr<State> m_state;
};

/** The file "files.sig": the public key of a server (ECDSA, P-256) and its signature of the list, both as two numbers of 32 bytes. */
struct Signature {
    static constexpr size_t MOST_BYTES = 1024;

    std::array<uint8_t, 64> key{};
    std::array<uint8_t, 64> signature{};

    /// False for a text that is not exactly one.
    static bool Parse(std::string_view text, Signature& signature);
    /// What a key is known by: the SHA-256 of its 64 bytes. False when the system does not give it.
    bool GetFingerprint(Digest& fingerprint) const;
    /// Whether the key signed these bytes. False also for a key that is none.
    bool Fits(Casc::Bytes signedBytes) const;
};

} // namespace Programs
