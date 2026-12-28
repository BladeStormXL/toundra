#pragma once

#include "engine/formats/tables/RowTable.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace TableReport {

/// A file at hand, whole.
struct File {
    std::string name;
    std::vector<std::byte> bytes;
};

/// Whether a file is one of the 3.3.5 client, by how its bytes start.
inline bool IsStock(const File& file) {
    static constexpr uint32_t MAGIC = 0x43424457; // "WDBC"
    return file.bytes.size() >= sizeof(MAGIC) && Formats::Load<uint32_t>(file.bytes) == MAGIC;
}

/// What one file gave to a table.
struct FileCount {
    std::string file;
    bool isStock = false;
    bool isRead = false;     ///< false: the file was refused, and gave nothing
    size_t rows = 0;         ///< those it gave: a row of a newer file whose number an earlier one had is not among them
    uint32_t keptBack = 0;   ///< rows in parts of a newer file there is no key for
    uint32_t strayTexts = 0; ///< texts a 3.3.5 file names and does not have
};

/**
 * Fills a table of the client from files at hand, as the client does from its archives: what the table held goes. Whether a
 * file is one of the 3.3.5 client is told by how its bytes start, and the newer ones count in their order. The reasons of
 * those that are refused are added to `refused`.
 */
template <class Row>
std::vector<FileCount> Fill(Formats::RowTable<Row>& table, std::vector<File> files, std::vector<Formats::ReadReport>& refused) {
    std::vector<FileCount> counts;
    Formats::NewerRows<Row> newer;
    table.Clear();
    for (File& file : files) {
        FileCount count{ .file = file.name, .isStock = IsStock(file) };
        Formats::ReadReport fault;
        fault.file = file.name;
        if (!count.isStock) {
            const size_t before = newer.rows.size();
            count.isRead = Formats::AddNewerRows(std::move(file.bytes), newer, count.keptBack, fault);
            count.rows = newer.rows.size() - before;
        } else if constexpr (Formats::StockRow<Row>) {
            Formats::StockRows<Row> stock;
            count.isRead = Formats::ReadStockRows(file.bytes, 0, stock, fault);
            count.rows = stock.rows.size();
            count.strayTexts = stock.strayTexts;
            table.TakeStock(std::move(stock));
        } else {
            fault.Refuse(std::string(Row::FILES.newer) + ": the 3.3.5 client has no table of this name, and its rows are not read from one");
        }
        if (!count.isRead) {
            refused.push_back(std::move(fault));
        }
        counts.push_back(std::move(count));
    }
    table.TakeNewer(std::move(newer));
    return counts;
}

/// Whether one of the files was read.
inline bool AnyRead(const std::vector<FileCount>& counts) {
    return std::ranges::any_of(counts, &FileCount::isRead);
}

} // namespace TableReport
