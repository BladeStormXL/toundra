#include "game/data/Tables.h"
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <system_error>
#include <thread>
#include <utility>
#include "engine/base/Processor.h"
#include "engine/console/IConsole.h"
#include "engine/storm/storm.h"
#include "game/data/TableReading.h"
#include "game/data/TableRows.h"
#include "game/data/dbc/RecordTable.h"

namespace {

using Reader = void (*)(TableReading& reading);

template <class Row>
void Read(TableReading& reading) {
    static_assert(Row::FILES.newer == nullptr, "a table with a newer file is read by ClientTables::Load");
    Formats::RowTable<Row>& table = g_table<Row>;
    reading.file = Formats::StockFileOf<Row>();
    reading.isRequired = !Row::FILES.isOptional;

    // Rows somebody may point to are not read again.
    if (table.StockRows().empty()) {
        std::vector<std::byte> bytes;
        Formats::StockRows<Row> read;

        if (!StockFiles::Read(reading.file.c_str(), bytes, reading.fault) || !Formats::ReadStockRows(bytes, StockFiles::Language(), read, reading.fault)) {
            return;
        }

        reading.strayTexts = read.strayTexts;
        table.TakeStock(std::move(read));
    }

    reading.table = DescribeStock(table.StockRows(), table.StockIndex());
}

template <class... Rows>
std::vector<Reader> ReadersOf(Formats::RowTypes<Rows...>) {
    return { &Read<Rows>... };
}

} // namespace

std::vector<StockTable> Tables::ReadAll(std::span<const Reader> others) {
    std::vector<Reader> readers = ReadersOf(HeldRows());
    readers.insert(readers.end(), others.begin(), others.end());
    STORM_ASSERT(readers.size() <= StockTables::MOST);
    std::vector<TableReading> readings(readers.size());
    std::atomic<size_t> next = 0;
    // Each table is a file of its own and touches no other: every processor takes the next one until none is left.
    const auto read = [&] {
        for (size_t table = next++; table < readers.size(); table = next++) {
            readers[table](readings[table]);
        }
    };
    // More of them gain next to nothing: the archives are read one at a time.
    static constexpr uint32_t MOST_HELPERS = 8;
    std::vector<std::thread> helpers;

    for (uint32_t i = 0; i < std::min(Processor::GetWorkerCount(), MOST_HELPERS); i++) {
        try {
            helpers.emplace_back(read);
        } catch (const std::system_error&) {
            // The system has no more threads: those that started do the work with this one.
            break;
        }
    }

    read();

    for (std::thread& helper : helpers) {
        helper.join();
    }

    std::vector<StockTable> tables;

    for (TableReading& reading : readings) {
        if (reading.fault.Refused()) {
            if (reading.isRequired) {
                StockFiles::Refuse(reading.fault);
            }

            ConsoleWriteA("%s is not read: %s", WARNING_COLOR, reading.file.c_str(), reading.fault.reason.c_str());
            continue;
        }

        tables.push_back(std::move(reading.table));

        if (reading.strayTexts) {
            ConsoleWriteA("%s names %u texts it does not have: they are empty", WARNING_COLOR, reading.file.c_str(), reading.strayTexts);
        }
    }

    return tables;
}
