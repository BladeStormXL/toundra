#include "engine/casc/download/ServerAddress.h"
#include <algorithm>
#include <charconv>

namespace Casc {

namespace {

constexpr std::string_view SECURE = "https://";
constexpr std::string_view PLAIN = "http://";
constexpr uint16_t SECURE_PORT = 443;
constexpr uint16_t PLAIN_PORT = 80;
/// Of a name in the DNS.
constexpr size_t MOST_NAME = 253;
constexpr size_t MOST_LABEL = 63;

char Lower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
}

/// Parts of letters, digits and dashes, cut by dots.
bool IsHostName(std::string_view name) {
    if (name.empty() || name.size() > MOST_NAME) {
        return false;
    }

    while (true) {
        const size_t dot = name.find('.');
        const std::string_view label = name.substr(0, dot);
        const auto fits = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; };

        if (label.empty() || label.size() > MOST_LABEL || label.front() == '-' || label.back() == '-' || !std::ranges::all_of(label, fits)) {
            return false;
        }

        if (dot == std::string_view::npos) {
            return true;
        }

        name.remove_prefix(dot + 1);
    }
}

} // namespace

bool ServerAddress::IsLocal() const {
    return this->host == "127.0.0.1" || this->host == "localhost";
}

std::string ServerAddress::Text() const {
    std::string text(this->isPlain ? PLAIN : SECURE);
    text += this->host;

    if (this->port != (this->isPlain ? PLAIN_PORT : SECURE_PORT)) {
        text += ":" + std::to_string(this->port);
    }

    return text;
}

bool ServerAddress::Parse(std::string_view text, ServerAddress& address, std::string& error) {
    const std::string shown = "the address \"" + std::string(text.substr(0, 200)) + "\" ";
    const auto refuse = [&](const char* reason) {
        error = shown + reason;
        return false;
    };

    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }

    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
        text.remove_suffix(1);
    }

    if (text.empty()) {
        return refuse("is empty");
    }

    std::string lower(text);
    std::ranges::transform(lower, lower.begin(), Lower);
    std::string_view rest = lower;
    ServerAddress read;

    if (rest.starts_with(SECURE)) {
        rest.remove_prefix(SECURE.size());
    } else if (rest.starts_with(PLAIN)) {
        rest.remove_prefix(PLAIN.size());
        read.isPlain = true;
    } else if (rest.find("://") != std::string_view::npos) {
        return refuse("starts with something else than https://");
    }

    if (rest.ends_with('/')) {
        rest.remove_suffix(1);
    }

    if (rest.find('@') != std::string_view::npos) {
        return refuse("has the name of a user, which is not possible");
    }

    if (rest.find_first_of("?#") != std::string_view::npos) {
        return refuse("has something after a '?' or a '#', which is not possible");
    }

    if (rest.find_first_of("/\\") != std::string_view::npos) {
        return refuse("has a path, which is not possible: only the name of the server, and a port when it needs one");
    }

    const size_t colon = rest.find(':');
    read.host = rest.substr(0, colon);
    read.port = read.isPlain ? PLAIN_PORT : SECURE_PORT;

    if (colon != std::string_view::npos) {
        const std::string_view digits = rest.substr(colon + 1);
        const auto [end, failed] = std::from_chars(digits.data(), digits.data() + digits.size(), read.port);

        if (failed != std::errc() || end != digits.data() + digits.size() || !read.port) {
            return refuse("has a port that is no number from 1 to 65535");
        }
    }

    if (!IsHostName(read.host)) {
        return refuse("has no name of a server: letters, digits, '-' and '.' only");
    }

    if (read.isPlain && !read.IsLocal()) {
        return refuse("starts with http://, which anybody on the way can read and change: only https:// is possible");
    }

    address = std::move(read);
    return true;
}

} // namespace Casc
