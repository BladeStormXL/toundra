#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace Casc {

/** A web server files are asked from: https, or http on this computer. */
struct ServerAddress {
    std::string host; ///< in lower case
    uint16_t port = 0;
    bool isPlain = false; ///< http

    bool operator==(const ServerAddress&) const = default;

    /// Whether it is this computer.
    bool IsLocal() const;
    /// As an address is written, without a last slash.
    std::string Text() const;
    /**
     * Reads an address as people type it: "files.example.org", with "https://" in front or not, with a port and a last slash or not. Anything
     * more, and http for another computer than this one, is refused with the reason.
     */
    static bool Parse(std::string_view text, ServerAddress& address, std::string& error);
};

} // namespace Casc
