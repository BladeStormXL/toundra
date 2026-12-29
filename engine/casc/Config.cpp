#include "engine/casc/Config.h"

namespace Casc {

namespace {

/// Takes what stands before `end` off the front of the text, and `end` with it.
std::string_view TakeUntil(std::string_view& text, char end) {
    const size_t at = text.find(end);
    const std::string_view part = text.substr(0, at);
    text = at == std::string_view::npos ? std::string_view() : text.substr(at + 1);
    return part;
}

std::string_view TakeLine(std::string_view& text) {
    std::string_view line = TakeUntil(text, '\n');

    if (line.ends_with('\r')) {
        line.remove_suffix(1);
    }

    return line;
}

} // namespace

std::string_view FirstRowValue(std::string_view text, std::string_view column) {
    std::string_view names = TakeLine(text);
    std::string_view row;

    while (!text.empty() && (row.empty() || row.starts_with('#'))) {
        row = TakeLine(text);
    }

    while (!names.empty()) {
        std::string_view name = TakeUntil(names, '|');
        const std::string_view value = TakeUntil(row, '|');

        if (TakeUntil(name, '!') == column) {
            return value;
        }
    }

    return {};
}

Config::Config(std::string_view text) {
    constexpr std::string_view EQUALS = " = ";

    while (!text.empty()) {
        const std::string_view line = TakeLine(text);
        const size_t at = line.find(EQUALS);

        if (at != std::string_view::npos && !line.starts_with('#')) {
            this->m_values.emplace_back(line.substr(0, at), line.substr(at + EQUALS.size()));
        }
    }
}

std::vector<std::string_view> Config::Words(std::string_view name) const {
    std::vector<std::string_view> words;

    for (const auto& [known, value] : this->m_values) {
        if (known != name) {
            continue;
        }

        for (std::string_view left = value; !left.empty();) {
            if (const std::string_view word = TakeUntil(left, ' '); !word.empty()) {
                words.push_back(word);
            }
        }

        break;
    }

    return words;
}

bool Config::Keys(std::string_view name, std::vector<Key>& keys) const {
    const std::vector<std::string_view> words = this->Words(name);
    keys.resize(words.size());

    for (size_t i = 0; i < words.size(); i++) {
        if (!Key::Parse(words[i], keys[i])) {
            return false;
        }
    }

    return true;
}

} // namespace Casc
