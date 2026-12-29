#pragma once

#include <concepts>
#include <cstdint>
#include <string>

namespace Formats {

/**
 * The files of a row type, by their name without folder and ending. A row type says them in one line beside its columns:
 *
 *     static constexpr Formats::TableFiles FILES = { .stock = "SpellIcon" };
 *     static constexpr Formats::TableFiles FILES = { .stock = "LiquidType", .newer = "LiquidType", .layout = 0xD1ECEEC9 };
 *     static constexpr Formats::TableFiles FILES = { .newer = "SoundKit", .layout = 0xA7FB0451, .with = "SpellVisual" };
 */
struct TableFiles {
    const char* stock = nullptr; ///< of the 3.3.5 client (.dbc)
    const char* newer = nullptr; ///< a newer one (.db2)
    uint32_t layout = 0;         ///< of the newer file: one with another layout is refused
    const char* with = nullptr;  ///< another newer file, by its name: without its rows those of this one are of no use, and are left out
    bool isOptional = false;     ///< the client starts without the 3.3.5 file, unless it also asks for the table before the others
    bool isWithheld = false;     ///< who asks for the 3.3.5 tables by name is not given this one
    bool takesGiven = false;     ///< the table also takes rows that come from no file, in the place of those of the 3.3.5 file
};

template <class Row>
concept NamesFiles = requires {
    { Row::FILES } -> std::convertible_to<TableFiles>;
};

/// The 3.3.5 file of a row type, with its folder.
template <class Row>
std::string StockFileOf() {
    return std::string("DBFilesClient\\") + Row::FILES.stock + ".dbc";
}

} // namespace Formats
