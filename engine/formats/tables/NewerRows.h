#pragma once

#include "engine/formats/tables/TableFiles.h"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>
#include <vector>

namespace Formats {

/// What a field of a newer table holds. A number of 64 bits is two U32 elements, the low word first.
enum class ColumnKind : uint8_t {
    U32 = 1,
    I32 = 2, ///< the sign is extended from the width the field has in its table
    F32 = 3,
    Text = 4,
};

/// One member of a row type: the field of the newer table it takes, by the name its public definition gives it, and where it is in
/// the row. `bytes` is the size of one element of the member: a whole number may be kept in 1 or 2 bytes, where one that has no room
/// becomes the nearest that has. A text is a `const char*`, whatever `bytes` says.
struct RowColumn {
    const char* name;
    size_t offset;
    uint16_t elements;
    ColumnKind kind;
    uint8_t bytes = sizeof(uint32_t);

    size_t ElementSize() const { return this->kind == ColumnKind::Text ? sizeof(const char*) : this->bytes; }
};

/**
 * A row type with a newer table and the list of the members that table fills, its number first. A member it has no field for keeps
 * the value the row type gives it:
 *
 *     struct ExampleRow {
 *         static constexpr TableFiles FILES = { .newer = "Example" };
 *         uint32_t id = 0; const char* name = ""; float size[3] = {};
 *         static std::span<const RowColumn> NewerColumns() {
 *             static constexpr RowColumn COLUMNS[] = {
 *                 { "ID", offsetof(ExampleRow, id), 1, ColumnKind::U32 },
 *                 { "Name_lang", offsetof(ExampleRow, name), 1, ColumnKind::Text },
 *                 { "Size", offsetof(ExampleRow, size), 3, ColumnKind::F32 },
 *             };
 *             return COLUMNS;
 *         }
 *     };
 *
 * Who gives the rows writes their bytes: a row is no more than its members.
 */
template <class Row>
concept NewerRow = requires(const Row& row) {
    requires Row::FILES.newer != nullptr;
    { Row::NewerColumns() } -> std::convertible_to<std::span<const RowColumn>>;
    { row.id } -> std::convertible_to<uint32_t>;
} && std::is_trivially_copyable_v<Row> && std::is_standard_layout_v<Row>;

/// The rows of a newer table and the texts they point into. Moved, they stay good; a copy would point into the texts of the first.
template <class Row>
struct NewerRows {
    NewerRows() = default;
    NewerRows(NewerRows&&) = default;
    NewerRows& operator=(NewerRows&&) = default;

    std::vector<Row> rows;
    std::vector<char> texts;
};

} // namespace Formats
