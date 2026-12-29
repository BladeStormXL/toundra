#include "engine/programs/ServerTrust.h"
#include <charconv>

namespace Programs {

namespace {

/// Takes "name value\n" off the front of a text.
bool TakeLine(std::string_view& text, std::string_view name, std::string_view& value) {
    const size_t end = text.find('\n');

    if (end == std::string_view::npos || !text.starts_with(name) || text.substr(name.size(), 1) != " ") {
        return false;
    }

    value = text.substr(name.size() + 1, end - name.size() - 1);
    text.remove_prefix(end + 1);
    return true;
}

} // namespace

std::string ServerRecord::Text() const {
    return "toundra-server 1\nkey " + this->key.Text() + "\nnumber " + std::to_string(this->number) + "\nlist " + this->list.Text() + "\n";
}

bool ServerRecord::Parse(std::string_view text, ServerRecord& record) {
    ServerRecord read;
    std::string_view version;
    std::string_view key;
    std::string_view number;
    std::string_view list;

    if (!TakeLine(text, "toundra-server", version) || version != "1" || !TakeLine(text, "key", key) || !Digest::Parse(key, read.key) || !TakeLine(text, "number", number) || !TakeLine(text, "list", list) || !Digest::Parse(list, read.list) || !text.empty()) {
        return false;
    }

    const auto [end, failed] = std::from_chars(number.data(), number.data() + number.size(), read.number);

    if (failed != std::errc() || end != number.data() + number.size()) {
        return false;
    }

    record = read;
    return true;
}

KeyVerdict JudgeKey(const Digest& key, const ServerRecord* record, const Digest* given) {
    const bool isAccepted = record && record->key == key;

    if (given) {
        return *given != key ? KeyVerdict::Other : isAccepted ? KeyVerdict::Known : KeyVerdict::Ask;
    }

    return !record ? KeyVerdict::Ask : isAccepted ? KeyVerdict::Known : KeyVerdict::Other;
}

bool IsOld(const ProgramList& list, const Digest& listDigest, const ServerRecord* record) {
    return record && (list.number < record->number || (list.number == record->number && record->number && listDigest != record->list));
}

} // namespace Programs
