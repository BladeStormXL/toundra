#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>
#include "engine/formats/tables/StockPlaces.h"
#include "game/data/NewerTables.h"
#include "game/data/TableRows.h"
#include "game/data/Tables.h"
#include "game/data/dbc/StockTables.h"

/**
 * The reading of one table, for Tables.cpp alone. A reader is made for each type of row, and there are hundreds: compiled in one file they were most
 * of the time of a build. The files of game/data/readers hold them, each those of a part of the tables, so that they are compiled side by side.
 */
namespace TableReaders {

/// What came of filling a table on any thread, for the main one to tell.
struct TableReading {
    // Of its 3.3.5 file.
    std::string file;
    Formats::ReadReport fault;
    uint32_t strayTexts = 0;
    bool isRequired = true;          ///< the client does not start without it
    std::optional<StockTable> table; ///< for who asks the 3.3.5 tables by name

    // Of its newer rows.
    const TableReading* lead = nullptr; ///< of the table that leads to them (TableFiles::with), which this one waits for
    NewerTables::Asked newer;
    bool hasNewer = false;              ///< there are some
    std::atomic<bool> isRead = false;   ///< the table is filled, and the rest of this is settled
};

using Reader = void (*)(TableReading& reading);

/// A table for who does not know the type of its rows.
template <class Row>
StockTable DescribeStock(std::span<const Row> rows, const Formats::IdIndex& index) {
    StockTable table;
    table.name = Row::FILES.stock;
    table.records = std::as_bytes(rows);
    table.recordSize = sizeof(Row);
    table.rows = static_cast<uint32_t>(rows.size());
    table.idOffset = Formats::StockIdOffset<Row>();
    table.index = &index;
    table.columns = Formats::StockPlaces<Row>();

    if (!rows.empty()) {
        const auto [least, most] = std::ranges::minmax(rows | std::views::transform(Formats::StockIdOf<Row>));
        table.leastId = least;
        table.mostId = most;
    }

    return table;
}

/// The stray texts of a table read before there was a console to say them in. Tables::Load says them.
template <class Row>
inline uint32_t s_untoldStrayTexts = 0;

template <class Row>
void ReadStock(TableReading& reading) {
    Formats::Table<Row>& table = g_table<Row>;
    reading.file = Formats::StockFileOf<Row>();
    reading.isRequired = !Row::FILES.isOptional;

    // Rows somebody may point to are not read again.
    if (table.StockRows().empty()) {
        std::vector<std::byte> bytes;
        Formats::StockRows<Row> read;

        if (!Tables::ReadFile(reading.file.c_str(), bytes, reading.fault) || !Formats::ReadStockRows(bytes, Tables::StockLanguage(), read, reading.fault)) {
            return;
        }

        reading.strayTexts = read.strayTexts;
        table.TakeStock(std::move(read));
    } else {
        reading.strayTexts = std::exchange(s_untoldStrayTexts<Row>, 0);
    }

    if (!Row::FILES.isWithheld) {
        reading.table = DescribeStock(table.StockRows(), table.StockIndex());
    }
}

template <class Row>
void ReadNewer(TableReading& reading) {
    if (reading.lead) {
        reading.lead->isRead.wait(false, std::memory_order_acquire);

        if (!reading.lead->hasNewer) {
            return;
        }
    }

    Formats::NewerRows<Row> rows;
    reading.newer = NewerTables::Ask(rows);
    reading.hasNewer = !rows.rows.empty();
    g_table<Row>.TakeNewer(std::move(rows));
}

template <class Row>
void Read(TableReading& reading) {
    if constexpr (Formats::StockRow<Row>) {
        ReadStock<Row>(reading);
    }

    if constexpr (Formats::NewerRow<Row>) {
        ReadNewer<Row>(reading);
    }
}

constexpr size_t PARTS = 8;

/// Gives the readers of a part of the tables their place in `readers`, which has one for each table, in the order of HeldRows.
template <size_t PART>
void Give(std::span<Reader> readers);
template <>
void Give<0>(std::span<Reader> readers);
template <>
void Give<1>(std::span<Reader> readers);
template <>
void Give<2>(std::span<Reader> readers);
template <>
void Give<3>(std::span<Reader> readers);
template <>
void Give<4>(std::span<Reader> readers);
template <>
void Give<5>(std::span<Reader> readers);
template <>
void Give<6>(std::span<Reader> readers);
template <>
void Give<7>(std::span<Reader> readers);

template <size_t PART, class... Rows>
void GivePart(std::span<Reader> readers, Formats::RowTypes<Rows...>) {
    // Only the types of this part are looked at: to pass over the others takes the compiler as long as to read these.
    constexpr size_t COUNT = (sizeof...(Rows) + PARTS - 1 - PART) / PARTS;
    [&]<size_t... TURNS>(std::index_sequence<TURNS...>) {
        ((readers[TURNS * PARTS + PART] = &Read<__type_pack_element<TURNS * PARTS + PART, Rows...>>), ...);
    }(std::make_index_sequence<COUNT>());
}

} // namespace TableReaders
