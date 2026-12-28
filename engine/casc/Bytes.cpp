#include "engine/casc/Bytes.h"
#include "engine/blizzard-core/util/MD5.h"

namespace Casc {

namespace {

constexpr std::string_view DIGITS = "0123456789abcdef";

} // namespace

std::string Key::Text() const {
    std::string text;
    text.reserve(2 * this->bytes.size());

    for (const uint8_t byte : this->bytes) {
        text += DIGITS[byte >> 4];
        text += DIGITS[byte & 15];
    }

    return text;
}

bool Key::Parse(std::string_view text, Key& key) {
    if (text.size() != 2 * key.bytes.size()) {
        return false;
    }

    Key read;

    for (size_t i = 0; i < text.size(); i++) {
        const char lower = text[i] >= 'A' && text[i] <= 'F' ? static_cast<char>(text[i] + 32) : text[i];
        const size_t digit = DIGITS.find(lower);

        if (digit == std::string_view::npos) {
            return false;
        }

        read.bytes[i / 2] = static_cast<uint8_t>(read.bytes[i / 2] * 16 + static_cast<int>(digit));
    }

    key = read;
    return true;
}

Key Key::Of(Bytes bytes) {
    Blizzard::Util::MD5 md5;
    md5.Process(bytes.data(), static_cast<uint32_t>(bytes.size()));
    Key key;
    md5.Finish(key.bytes.data());
    return key;
}

} // namespace Casc
