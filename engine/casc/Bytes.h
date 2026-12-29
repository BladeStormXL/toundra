#pragma once

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

namespace Casc {

/// The bytes of a file, or of a part of one.
using Bytes = std::span<const uint8_t>;

/// Whether `size` bytes at `at` lie inside `total` bytes, without overflow.
constexpr bool Fits(uint64_t total, uint64_t at, uint64_t size) {
    return at <= total && size <= total - at;
}

/// A value as this computer holds it, lowest byte first. The caller has checked that it fits, as for the ones below.
template <class T>
T Load(Bytes bytes, size_t at = 0) {
    static_assert(std::is_trivially_copyable_v<T>);
    T value;
    std::memcpy(&value, bytes.data() + at, sizeof(T));
    return value;
}

/// A number of `count` bytes, highest byte first.
inline uint64_t LoadBig(Bytes bytes, size_t at, size_t count) {
    uint64_t value = 0;

    for (size_t i = 0; i < count; i++) {
        value = value << 8 | bytes[at + i];
    }

    return value;
}

/// The records of one type that lie in a block, copied out one at a time.
template <class T>
class Records {
    public:
    Records() = default;
    explicit Records(Bytes bytes) : m_bytes(bytes) {}

    size_t size() const { return this->m_bytes.size() / sizeof(T); }
    T operator[](size_t index) const { return Load<T>(this->m_bytes, index * sizeof(T)); }

    private:
    Bytes m_bytes;
};

/// The name of a content, or of a stored file: an MD5.
struct Key {
    std::array<uint8_t, 16> bytes{};

    auto operator<=>(const Key&) const = default;
    bool IsZero() const { return *this == Key(); }
    /// 32 digits, in lower case.
    std::string Text() const;
    /// False for anything but 32 digits.
    static bool Parse(std::string_view text, Key& key);
    /// The MD5 of less than 4 GB.
    static Key Of(Bytes bytes);
};

struct KeyHash {
    using is_avalanching = void;
    uint64_t operator()(const Key& key) const noexcept { return Load<uint64_t>(key.bytes); }
};

} // namespace Casc
