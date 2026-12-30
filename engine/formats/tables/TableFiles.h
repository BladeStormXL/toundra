#pragma once

#include <concepts>
#include <string>

namespace Formats {

/**
 * The files of a row type, by their name without folder and ending. A row type says them in one line beside its columns:
 *
 *     static constexpr Formats::TableFiles FILES = { .stock = "SpellIcon" };
 *     static constexpr Formats::TableFiles FILES = { .stock = "LiquidType", .newer = "LiquidType" };
 *     static constexpr Formats::TableFiles FILES = { .newer = "SoundKit", .with = "SpellVisual", .neededBy = "SpellVisual" };
 *
 * Tables whose rows lead to each other are one group: beside a 3.3.5 row a newer one of another table says the wrong thing. `with` and
 * `neededBy` are names of other newer tables, and speak of the newer rows alone. A table has no `neededBy` when only a part is missed
 * without it: who reads a row that names one of its rows then leaves that part out, and takes no 3.3.5 row of the same number.
 */
struct TableFiles {
    const char* stock = nullptr;    ///< of the 3.3.5 client (.dbc)
    const char* newer = nullptr;    ///< a newer one (.db2)
    const char* with = nullptr;     ///< the table that leads to these rows: without rows of it this one is not asked for
    const char* neededBy = nullptr; ///< a table whose rows are wrong without these: they are left out when nobody gives this one
    bool isOptional = false;        ///< the client starts without the 3.3.5 file, unless it also asks for the table before the others
    bool isWithheld = false;        ///< who asks for the 3.3.5 tables by name is not given this one
    bool takesGiven = false;        ///< the table also takes rows that come from no file, in the place of those of the 3.3.5 file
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
