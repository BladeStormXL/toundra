#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "engine/formats/tables/NewerRows.h"

/**
 * The newer tables (.db2). The client knows which ones it can use and where it keeps their fields, not how such a file is made: who
 * gives them, an extension, is asked for each by the names of its fields. Without a giver there are none.
 */
namespace NewerTables {

/// A newer table the client can use, for who does not know the type of its rows.
struct Wanted {
    const char* name;      ///< of its file, without folder and ending
    const char* standsFor; ///< the 3.3.5 table its rows stand in the place of; null when there is none
    const char* needs;     ///< TableFiles::with
    const char* neededBy;  ///< TableFiles::neededBy
    size_t rowSize;
    std::span<const Formats::RowColumn> columns;

    std::span<const std::byte> (*rows)();   ///< those the client holds
    const std::byte* (*find)(uint32_t id);  ///< the one of a number; null without one
    void (*drop)();                         ///< lets them go
};

/// All of them, in the order of HeldRows, at the same place until the program ends.
std::span<const Wanted> All();

/// The most bytes the rows of a table may take, and its texts: many times those of the largest of the game. A giver that counts wrong must
/// not take the memory of the computer.
constexpr size_t MOST_BYTES = size_t{ 256 } << 20;

/// What a giver says of a table before it writes its rows.
struct Offer {
    size_t rows = 0;
    size_t textSize = 0;  ///< the most bytes of texts there can be
    void* held = nullptr; ///< of the giver
    std::string note;     ///< why the table is refused, or what there is to say of one that is given; empty: nothing. Fill may change it
};

/// Who gives the tables. It is asked from several threads at once, one for each table.
class Giver {
    public:
    enum class Answer {
        None,    ///< there is no such table
        Given,
        Refused, ///< there is one, and it cannot be given
    };

    virtual ~Giver() = default;
    virtual Answer Open(const Wanted& table, Offer& offer) = 0;
    /// Once for each table that is given, right after its Open: writes the fields that are wanted into rows that hold their defaults,
    /// and the texts into zeros. No bytes for the rows: there are none to write, or they are not wanted any more. A giver may not hear of
    /// it then, and nothing counts on it. False when it could not.
    virtual bool Fill(const Wanted& table, Offer& offer, std::span<std::byte> rows, std::span<char> texts) = 0;
};

/// Null for none. False once the client has begun to read its tables. Main thread.
bool SetGiver(Giver* giver);
bool HasGiver();

/**
 * Whether the client asks for the newer table of this name, as it does unless it is told not to. In any case. False when no table has
 * this name, and once the client has begun to read its tables. Main thread.
 */
bool Use(std::string_view name, bool isUsed);
/// Before the client reads its tables, all of them are asked for again.
void UseEvery();

/// The row of a type as its table gives it when no field is written, and the bytes it is made of.
struct Rows {
    std::span<const std::byte> defaults;
    std::span<std::byte> bytes;
    std::span<char> texts;
};

/// What came of asking for a table.
struct Asked {
    Giver::Answer answer = Giver::Answer::None;
    std::string note;
};

namespace Detail {
    /// Null for a table nobody gives.
    const Wanted* Open(const char* name, Offer& offer, Asked& asked);
    void Fill(const Wanted& table, Offer& offer, const Rows& rows, Asked& asked);
    void Refuse(const Wanted& table, Offer& offer, const char* why, Asked& asked);
} // namespace Detail

/// Asks for the rows of a type. Any thread.
template <Formats::NewerRow Row>
Asked Ask(Formats::NewerRows<Row>& into) {
    into = {};
    Offer offer;
    Asked asked;
    const Wanted* const table = Detail::Open(Row::FILES.newer, offer, asked);

    if (!table) {
        return asked;
    }

    const Row defaults{};

    try {
        into.rows.assign(offer.rows, defaults);
        into.texts.assign(offer.textSize, '\0');
    } catch (const std::exception&) {
        into = {};
        Detail::Refuse(*table, offer, "there is no memory for its rows", asked);
        return asked;
    }

    Detail::Fill(*table, offer, { std::as_bytes(std::span(&defaults, 1)), std::as_writable_bytes(std::span(into.rows)), into.texts }, asked);

    if (asked.answer != Giver::Answer::Given) {
        into = {};
    }

    return asked;
}

/**
 * Lets go the tables that are of no use without one that was not given: those that need it, and those it is a part of, with all that
 * needs these. `isGiven` has an answer for each of All. Gives what to say of it in one line, empty when all is well. Once, when all
 * have been asked for.
 */
std::string Settle(std::vector<bool> isGiven);

} // namespace NewerTables
