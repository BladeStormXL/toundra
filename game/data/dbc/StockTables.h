#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>
#include "engine/formats/tables/IdIndex.h"
#include "engine/formats/tables/StockPlaces.h"

/** A table of the 3.3.5 client for who does not know the type of its records: its rows in memory and their columns. */
struct StockTable {
    std::string_view name; ///< of its file, without folder and ending
    std::span<const std::byte> records;
    uint32_t recordSize = 0;
    uint32_t rows = 0;
    uint32_t idOffset = 0; ///< in a record, of the number of the row
    int32_t leastId = 0;   ///< 0 without rows, as `mostId`
    int32_t mostId = 0;
    bool newer = false; ///< the client also took rows of a .db2 of this name
    const Formats::IdIndex* index = nullptr;
    std::vector<Formats::StockPlace> columns; ///< by their number in the file
};

namespace StockTables {
    /** No client has more tables. */
    inline constexpr size_t MOST = 256;

    /**
     * Every table of the 3.3.5 client, from any thread. None before ClientDBInitialize has read them all, and none from
     * ClientDBShutdown on; what they name stays in memory until the program ends.
     */
    std::span<const StockTable> Held();
}
