#pragma once

#include "FillTable.h"

#include "engine/formats/tables/StockPlaces.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

/**
 * What a table of rows was made of, in words, and a walk over all it holds. Shared by the checks that load the tables
 * from loose files and by the one that asks the client for the tables it loaded.
 */
namespace TableReport {

struct Totals {
    unsigned tables = 0;
    unsigned sources = 0;
    unsigned refused = 0;      ///< files left out: another layout, or damaged
    uint64_t rows = 0;
    uint64_t stockRows = 0;
    uint64_t added = 0;        ///< rows the newer files gave
    uint64_t doubled = 0;      ///< rows of a 3.3.5 file whose id a newer one has too
    uint64_t texts = 0;
    uint64_t badTexts = 0;     ///< texts that are not UTF-8
    uint64_t wrongRows = 0;    ///< rows their own id does not find
};

/// Whether the bytes are a text in UTF-8, with no character written longer than it needs to be.
inline bool IsUtf8(std::string_view text) {
    size_t at = 0;
    while (at < text.size()) {
        const unsigned char lead = static_cast<unsigned char>(text[at]);
        const size_t more = lead < 0x80 ? 0 : lead >= 0xC2 && lead < 0xE0 ? 1 : lead >= 0xE0 && lead < 0xF0 ? 2 : lead >= 0xF0 && lead < 0xF5 ? 3 : 4;
        if (more == 4 || at + more >= text.size() + (more == 0 ? 1 : 0)) {
            return false;
        }
        for (size_t i = 1; i <= more; ++i) {
            if ((static_cast<unsigned char>(text[at + i]) & 0xC0) != 0x80) {
                return false;
            }
        }
        at += more + 1;
    }
    return true;
}

/// The text members of a row type, by their place in the row: those of the newer file, and those only the 3.3.5 file has.
template <class Row>
std::vector<size_t> TextMembers() {
    std::vector<size_t> places;
    const auto add = [&](std::span<const Formats::RowColumn> columns) {
        for (const Formats::RowColumn& column : columns) {
            for (uint32_t element = 0; column.kind == Formats::ColumnKind::Text && element < column.elements; ++element) {
                const size_t place = column.offset + element * sizeof(const char*);
                if (std::find(places.begin(), places.end(), place) == places.end()) {
                    places.push_back(place);
                }
            }
        }
    };
    add(Row::NewerColumns());
    if constexpr (Formats::StockRow<Row>) {
        for (const Formats::StockPlace& place : Formats::StockPlaces<Row>()) {
            if (place.kind == Formats::StockPlace::Kind::Text && std::ranges::find(places, place.offset) == places.end()) {
                places.push_back(place.offset);
            }
        }
    }
    return places;
}

/// Reads every text of a row. The sum is of no use but to keep the reads.
template <class Row>
uint64_t ReadTexts(const Row& row, Totals* totals) {
    static const std::vector<size_t> TEXTS = TextMembers<Row>();
    const std::span<const std::byte> bytes = std::as_bytes(std::span<const Row, 1>(&row, 1));
    uint64_t sum = 0;
    for (const size_t place : TEXTS) {
        const char* text = nullptr;
        std::memcpy(&text, bytes.subspan(place, sizeof(text)).data(), sizeof(text));
        const std::string_view view(text ? text : "");
        sum += view.size() + (view.empty() ? 0 : static_cast<unsigned char>(view.back()));
        if (totals) {
            totals->texts += 1;
            totals->badTexts += IsUtf8(view) ? 0 : 1;
        }
    }
    return sum;
}

/// Reads every row and every text of a table and asks it for every id: a wrong address inside it is met. The sum is of no use but
/// to keep the reads. A row type that does not keep its number is only read.
template <class Row>
uint64_t Walk(const Formats::RowTable<Row>& table, Totals* totals = nullptr) {
    uint64_t sum = 0;
    const auto walk = [&](const Row& row, bool isNewer) {
        sum += ReadTexts(row, totals);
        if constexpr (requires { row.id; }) {
            const int32_t id = static_cast<int32_t>(row.id);
            const Row* const own = isNewer ? table.FindNewer(id) : table.FindStock(id);
            const Row* const newer = table.FindNewer(id);
            // Two rows of one id inside one file: the id finds one of them.
            const bool right = own != nullptr && own->id == row.id && table.IsNewer(row) == isNewer && table.Find(id) == (newer ? newer : own);
            sum += row.id;
            if (totals && !right) {
                totals->wrongRows += 1;
            }
        }
    };
    for (const Row& row : table.NewerRows()) {
        walk(row, true);
    }
    for (const Row& row : table.StockRows()) {
        walk(row, false);
    }
    return sum;
}

/// Prints what the table holds and what its files gave, and adds it to the totals.
template <class Row>
void Print(const Formats::RowTable<Row>& table, std::span<const FileCount> files, std::span<const Formats::ReadReport> refused, Totals& totals) {
    const size_t rows = static_cast<size_t>(table.Size()), newer = table.NewerRows().size();
    const Totals before = totals;
    Walk(table, &totals);
    totals.tables += 1;
    totals.sources += static_cast<unsigned>(files.size());
    totals.rows += rows;
    totals.stockRows += rows - newer;
    totals.added += newer;
    totals.doubled += table.StockRows().size() - (rows - newer);
    totals.refused += static_cast<unsigned>(refused.size());
    std::printf("%s (layout 0x%08X): %zu rows, %zu of newer files and %zu of the 3.3.5 file alone; %llu texts, %llu not UTF-8; %llu rows their id does not find\n", Row::FILES.newer, Row::FILES.layout, rows,
                newer, rows - newer, static_cast<unsigned long long>(totals.texts - before.texts), static_cast<unsigned long long>(totals.badTexts - before.badTexts),
                static_cast<unsigned long long>(totals.wrongRows - before.wrongRows));
    if (files.empty()) {
        std::printf("    no file\n");
    }
    for (const FileCount& file : files) {
        std::printf("    %s: %s, %zu rows%s\n", file.file.c_str(), file.isStock ? "3.3.5 file" : "newer file", file.rows, file.isRead ? "" : ", refused");
        if (file.keptBack) {
            std::printf("    %s: %u more rows are in parts of the file there is no key for\n", file.file.c_str(), file.keptBack);
        }
        if (file.strayTexts) {
            std::printf("    %s: %u texts it names are not in the file\n", file.file.c_str(), file.strayTexts);
        }
    }
    for (const Formats::ReadReport& report : refused) {
        std::printf("    REFUSED %s\n", report.Text().c_str());
    }
}

inline void PrintTotals(const Totals& totals) {
    std::printf("%u tables from %u files, %u refused: %llu rows, %llu of 3.3.5 files, %llu added by newer files, %llu of an id both have; %llu texts, %llu not UTF-8; "
                "%llu rows their id does not find\n",
                totals.tables, totals.sources, totals.refused, static_cast<unsigned long long>(totals.rows), static_cast<unsigned long long>(totals.stockRows), static_cast<unsigned long long>(totals.added),
                static_cast<unsigned long long>(totals.doubled), static_cast<unsigned long long>(totals.texts), static_cast<unsigned long long>(totals.badTexts),
                static_cast<unsigned long long>(totals.wrongRows));
}

} // namespace TableReport
