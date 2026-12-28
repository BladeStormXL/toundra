#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "engine/formats/Bytes.h"
#include "engine/formats/tables/IdIndex.h"
#include "engine/formats/tables/StockPlaces.h"
#include "engine/formats/tables/StockRows.h"
#include "game/data/dbc/StockTables.h"

/** What came of reading the files of a table on any thread, for the main one to tell. */
struct TableReading {
    // Of its 3.3.5 file.
    std::string file;
    Formats::ReadReport fault;
    uint32_t strayTexts = 0;
    bool isRequired = true; ///< the client does not start without it
    std::optional<StockTable> table; ///< for who asks the 3.3.5 tables by name

    // Of its newer files.
    const char* with = nullptr;                ///< the file they need (TableFiles::with): nothing is told of them without it
    std::vector<Formats::ReadReport> refused;  ///< damaged, or of another layout
    std::vector<std::string> readInPart;       ///< what is told of those with rows there is no key for
};

/** The 3.3.5 file of a row type, without folder and ending. */
template <Formats::StockRow Row>
constexpr std::string_view StockNameOf() {
    if constexpr (Formats::NamesFiles<Row>) {
        return Row::FILES.stock;
    } else {
        const std::string_view file = Row::STOCK_FILE;
        const size_t start = file.rfind('\\') + 1;
        return file.substr(start, file.rfind('.') - start);
    }
}

/** A table for who does not know the type of its rows. */
template <Formats::StockRow Row>
StockTable DescribeStock(std::span<const Row> rows, const Formats::IdIndex& index) {
    StockTable table;
    table.name = StockNameOf<Row>();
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
