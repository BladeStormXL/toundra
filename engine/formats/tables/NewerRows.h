#pragma once

#include "engine/formats/tables/IdIndex.h"
#include "engine/formats/tables/PackedTable.h"
#include "engine/formats/tables/TableFiles.h"

#include <algorithm>
#include <concepts>
#include <cstring>
#include <functional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace Formats {

/// One member of a row type: where it is in the row, and the column of the file it takes. A number of 32 bits or a
/// float for each element; `const char*` for each element of a text. `bits` as in TableColumn. `bytes` is the size of one
/// element of the member: a whole number may be kept in 1 or 2 bytes, where one that has no room becomes the nearest that has.
struct RowColumn {
    size_t offset;
    int32_t field;
    uint16_t elements;
    ColumnKind kind;
    uint8_t bits = 0;
    uint8_t bytes = sizeof(uint32_t);
};

/// Writes a value of a file to a member of 1, 2 or 4 bytes.
inline void KeepNumber(uint32_t value, ColumnKind kind, std::span<std::byte> member) {
    if (member.size() < sizeof(value)) {
        const int64_t most = (int64_t{ 1 } << (member.size() * 8 - (kind == ColumnKind::I32 ? 1 : 0))) - 1;
        value = kind == ColumnKind::I32 ? static_cast<uint32_t>(std::clamp<int64_t>(static_cast<int32_t>(value), -most - 1, most)) : static_cast<uint32_t>(std::min<int64_t>(value, most));
    }
    std::memcpy(member.data(), &value, member.size()); // the low bytes come first
}

/// A text a row points to: where it is in the file, and where its pointer is in the rows.
struct TextUse {
    const char* at;
    size_t length;
    size_t pointerAt;
};

/**
 * Copies the texts the rows of one file use into one block, and points the rows at the copies. Bytes of the file that
 * several texts share are copied once, whether the texts are the same or one is the end of another, so the block is
 * never larger than the file: a file whose every row names one long text costs the text once.
 */
inline void KeepTexts(std::vector<TextUse>& uses, std::span<std::byte> rows, std::vector<std::vector<char>>& blocks) {
    static const char EMPTY[1] = { '\0' };
    std::sort(uses.begin(), uses.end(), [](const TextUse& a, const TextUse& b) { return std::less<const char*>()(a.at, b.at); });
    // Each text with the zero that ends it; the runs of bytes they cover, counted then copied.
    size_t total = 0;
    const char* end = nullptr;
    for (const TextUse& use : uses) {
        if (use.length == 0) {
            continue;
        }
        const char* stop = use.at + use.length + 1;
        if (end == nullptr || std::less<const char*>()(end, use.at)) {
            total += use.length + 1;
            end = stop;
        } else if (std::less<const char*>()(end, stop)) {
            total += static_cast<size_t>(stop - end);
            end = stop;
        }
    }
    std::vector<char> block(total);
    size_t written = 0;
    const char* runStart = nullptr;
    size_t runAt = 0;
    end = nullptr;
    for (const TextUse& use : uses) {
        const char* text = EMPTY;
        if (use.length != 0) {
            const char* stop = use.at + use.length + 1;
            if (end == nullptr || std::less<const char*>()(end, use.at)) {
                runStart = use.at;
                runAt = written;
                std::memcpy(block.data() + written, use.at, use.length + 1);
                written += use.length + 1;
                end = stop;
            } else if (std::less<const char*>()(end, stop)) {
                std::memcpy(block.data() + written, end, static_cast<size_t>(stop - end));
                written += static_cast<size_t>(stop - end);
                end = stop;
            }
            text = block.data() + runAt + (use.at - runStart);
        }
        std::memcpy(rows.subspan(use.pointerAt, sizeof(text)).data(), &text, sizeof(text));
    }
    if (!block.empty()) {
        blocks.push_back(std::move(block)); // the bytes stay where they are: the pointers hold
    }
}

/**
 * A row type with a newer file and the list of the members that file fills. A member it has no column for keeps the value
 * the row type gives it:
 *
 *     struct ExampleRow {
 *         static constexpr TableFiles FILES = { .newer = "Example", .layout = 0x12345678 };
 *         int32_t id = 0; const char* name = ""; float size[3] = {};
 *         static std::span<const RowColumn> NewerColumns() {
 *             static constexpr RowColumn COLUMNS[] = {
 *                 { offsetof(ExampleRow, id), COLUMN_ID, 1, ColumnKind::U32 },
 *                 { offsetof(ExampleRow, name), 0, 1, ColumnKind::Text },
 *                 { offsetof(ExampleRow, size), 1, 3, ColumnKind::F32 },
 *             };
 *             return COLUMNS;
 *         }
 *     };
 */
template <class Row>
concept NewerRow = requires {
    requires Row::FILES.newer != nullptr;
    { Row::NewerColumns() } -> std::convertible_to<std::span<const RowColumn>>;
};

/// The rows of the newer files of a table, one file after another, and the texts they point into. Moved, they stay good; a
/// copy would point into the texts of the first.
template <class Row>
struct NewerRows {
    NewerRows() = default;
    NewerRows(NewerRows&&) = default;
    NewerRows& operator=(NewerRows&&) = default;

    std::vector<Row> rows;
    std::vector<uint32_t> ids; ///< of each row
    std::vector<std::vector<char>> texts;
};

/**
 * Adds the rows of a whole file; one whose id an earlier file gave is left out. False when the file is refused, for its
 * layout too: `into` is then as it was. `keptBack` is how many rows are in parts of the file there is no key for.
 */
template <NewerRow Row>
bool AddNewerRows(std::vector<std::byte> file, NewerRows<Row>& into, uint32_t& keptBack, ReadReport& fault) {
    const std::span<const RowColumn> members = Row::NewerColumns();
    std::vector<TableColumn> columns;
    for (const RowColumn& member : members) {
        columns.push_back({ "", member.field, member.elements, member.kind, member.bits });
    }
    keptBack = 0;
    PackedTable packed;
    if (!packed.Open(std::move(file), { Row::FILES.newer, Row::FILES.layout, columns }, fault)) {
        return false;
    }
    for (const SkippedSection& section : packed.Skipped()) {
        keptBack += section.records;
    }
    IdIndex earlier;
    earlier.Build(into.ids);
    const size_t first = into.rows.size();
    // Tables of hundreds of thousands of rows: a list that grows by itself ends with up to twice the room it needs.
    into.rows.reserve(first + packed.Rows());
    into.ids.reserve(first + packed.Rows());
    std::vector<TextUse> uses;
    for (uint32_t number = 0; number < packed.Rows(); ++number) {
        const uint32_t id = packed.Id(number);
        if (earlier.Find(id) != IdIndex::NONE) {
            continue;
        }
        const size_t rowAt = (into.rows.size() - first) * sizeof(Row);
        Row row{};
        const std::span<std::byte> bytes = std::as_writable_bytes(std::span(&row, 1));
        for (size_t column = 0; column < members.size(); ++column) {
            const RowColumn& member = members[column];
            for (uint32_t element = 0; element < member.elements; ++element) {
                if (member.kind == ColumnKind::Text) {
                    const std::string_view text = packed.ReadText(number, static_cast<int32_t>(column), element);
                    uses.push_back({ text.data(), text.size(), rowAt + member.offset + element * sizeof(const char*) });
                } else {
                    const uint32_t value = packed.Read(number, static_cast<int32_t>(column), element);
                    KeepNumber(value, member.kind, bytes.subspan(member.offset + element * member.bytes, member.bytes));
                }
            }
        }
        into.rows.push_back(row);
        into.ids.push_back(id);
    }
    KeepTexts(uses, std::as_writable_bytes(std::span<Row>(into.rows).subspan(first)), into.texts);
    return true;
}

} // namespace Formats
