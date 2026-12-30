#include "game/data/NewerTables.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <iterator>
#include <unordered_set>
#include "engine/storm/storm.h"
#include "game/data/TableRows.h"
#include "game/data/Tables.h"

using NewerTables::Asked;
using NewerTables::Giver;
using NewerTables::Offer;
using NewerTables::Wanted;

namespace {

Giver* s_giver;
/// The tables that are not asked for, by their name as the row types have it. Only read once the client reads its tables.
std::unordered_set<std::string_view> s_unused;

template <class Row>
std::span<const std::byte> RowsOf() {
    return std::as_bytes(g_table<Row>.NewerRows());
}

template <class Row>
const std::byte* RowOf(uint32_t id) {
    const Row* const row = g_table<Row>.FindNewer(static_cast<int32_t>(id));
    return row ? std::as_bytes(std::span(row, 1)).data() : nullptr;
}

template <class Row>
void Drop() {
    g_table<Row>.TakeNewer({});
}

template <class... Rows>
constexpr size_t COUNT_OF = (size_t{ Formats::NewerRow<Rows> } + ...);

template <class... Rows>
auto Describe(Formats::RowTypes<Rows...>) {
    std::array<Wanted, COUNT_OF<Rows...>> all;
    size_t place = 0;
    const auto add = [&]<class Row>() {
        if constexpr (Formats::NewerRow<Row>) {
            constexpr const Formats::TableFiles& FILES = Row::FILES;
            all[place++] = { FILES.newer, FILES.stock, FILES.with, FILES.neededBy, sizeof(Row), Row::NewerColumns(), RowsOf<Row>, RowOf<Row>, Drop<Row> };
        }
    };
    (add.template operator()<Rows>(), ...);
    return all;
}

const Wanted* Named(std::string_view name) {
    const std::span<const Wanted> all = NewerTables::All();
    const auto found = std::ranges::find_if(all, [&](const Wanted& one) { return strlen(one.name) == name.size() && !SStrCmpI(one.name, name.data(), name.size()); });
    return found != all.end() ? &*found : nullptr;
}

/// Whether the texts the rows point to are all in the block, and end there. A text nobody wrote is the one of the defaults.
bool AreTextsInside(const Wanted& table, const NewerTables::Rows& rows) {
    const bool isEnded = !rows.texts.empty() && rows.texts.back() == '\0';
    const char* const first = rows.texts.data();
    const char* const end = first + rows.texts.size();
    const auto textAt = [](std::span<const std::byte> row, size_t offset) {
        const char* text;
        memcpy(&text, row.subspan(offset, sizeof(text)).data(), sizeof(text));
        return text;
    };

    for (const Formats::RowColumn& column : table.columns) {
        for (size_t element = 0; column.kind == Formats::ColumnKind::Text && element < column.elements; element++) {
            const size_t offset = column.offset + element * sizeof(const char*);
            const char* const unwritten = textAt(rows.defaults, offset);

            for (size_t at = 0; at < rows.bytes.size(); at += table.rowSize) {
                const char* const text = textAt(rows.bytes.subspan(at, table.rowSize), offset);
                const bool isInside = isEnded && !std::less<const char*>()(text, first) && std::less<const char*>()(text, end);

                if (text != unwritten && !isInside) {
                    return false;
                }
            }
        }
    }

    return true;
}

} // namespace

std::span<const Wanted> NewerTables::All() {
    static const auto s_all = Describe(HeldRows());
    return s_all;
}

bool NewerTables::SetGiver(Giver* giver) {
    if (Tables::HasBegun()) {
        return false;
    }

    s_giver = giver;
    return true;
}

bool NewerTables::HasGiver() {
    return s_giver != nullptr;
}

bool NewerTables::Use(std::string_view name, bool isUsed) {
    const Wanted* const table = Tables::HasBegun() ? nullptr : Named(name);

    if (!table) {
        return false;
    }

    if (isUsed) {
        s_unused.erase(table->name);
    } else {
        s_unused.insert(table->name);
    }

    return true;
}

void NewerTables::UseEvery() {
    if (!Tables::HasBegun()) {
        s_unused.clear();
    }
}

const Wanted* NewerTables::Detail::Open(const char* name, Offer& offer, Asked& asked) {
    const Wanted* const table = Named(name);

    if (!s_giver || !table || s_unused.contains(table->name)) {
        return nullptr;
    }

    asked.answer = s_giver->Open(*table, offer);
    asked.note = offer.note;

    if (asked.answer != Giver::Answer::Given) {
        return nullptr;
    }

    // Each apart, and no product: a count can be anything.
    if (offer.rows > MOST_BYTES / table->rowSize || offer.textSize > MOST_BYTES) {
        Refuse(*table, offer, "it has more rows or texts than a table can have", asked);
        return nullptr;
    }

    return table;
}

void NewerTables::Detail::Fill(const Wanted& table, Offer& offer, const Rows& rows, Asked& asked) {
    const bool isFilled = s_giver->Fill(table, offer, rows.bytes, rows.texts);

    if (!isFilled) {
        // What was said of a table that was going to be given is no reason.
        const bool isTold = !offer.note.empty() && offer.note != asked.note;
        asked = { Giver::Answer::Refused, isTold ? std::move(offer.note) : "its rows could not be written" };
    } else if (!AreTextsInside(table, rows)) {
        asked = { Giver::Answer::Refused, "a row names a text outside those that were given" };
    } else {
        asked.note = std::move(offer.note);
    }
}

void NewerTables::Detail::Refuse(const Wanted& table, Offer& offer, const char* why, Asked& asked) {
    s_giver->Fill(table, offer, {}, {});
    asked = { Giver::Answer::Refused, why };
}

std::string NewerTables::Settle(std::vector<bool> isGiven) {
    const std::span<const Wanted> all = All();
    const auto placeOf = [&](const char* name) { return static_cast<size_t>(Named(name) - all.data()); };
    const std::vector<bool> wasGiven = isGiven;
    std::vector<bool> isMissed(all.size());
    std::vector<bool> hadRows;
    size_t dropped = 0;
    std::ranges::transform(all, std::back_inserter(hadRows), [](const Wanted& table) { return !table.rows().empty(); });
    // One that was not asked for is missing for want of the one it needs.
    const auto causeOf = [&](size_t place) {
        while (all[place].needs && !hadRows[placeOf(all[place].needs)]) {
            place = placeOf(all[place].needs);
        }

        return place;
    };
    const auto drop = [&](size_t place) {
        dropped += !all[place].rows().empty();
        all[place].drop();
        isGiven[place] = false;
    };

    // One that goes may be what another needs, or a part of another.
    for (bool isSettled = false; !isSettled;) {
        isSettled = true;

        for (size_t place = 0; place < all.size(); place++) {
            const Wanted& table = all[place];

            if (isGiven[place] && table.needs && all[placeOf(table.needs)].rows().empty()) {
                drop(place);
                isSettled = false;
            }

            if (!isGiven[place] && table.neededBy && !all[placeOf(table.neededBy)].rows().empty()) {
                drop(placeOf(table.neededBy));

                if (!wasGiven[place]) {
                    isMissed[causeOf(place)] = true;
                }

                isSettled = false;
            }
        }
    }

    std::string missed;

    for (size_t place = 0; place < all.size(); place++) {
        if (isMissed[place]) {
            missed += (missed.empty() ? "" : ", ") + std::string(all[place].name);
        }
    }

    return dropped ? std::to_string(dropped) + " newer tables are left out, for want of " + missed : "";
}
