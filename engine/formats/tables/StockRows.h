#pragma once

#include "engine/formats/Bytes.h"
#include "engine/formats/tables/TableFiles.h"

#include <algorithm>
#include <concepts>
#include <cstring>
#include <span>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

namespace Formats {

/**
 * The rows of a table of the 3.3.5 client (WDBC), filled from a file read whole. A row type names its file and says its
 * columns once, beside its members, in the order the file has them:
 *
 *     class ExampleRec {
 *         public:
 *         static constexpr Formats::TableFiles FILES = { .stock = "Example" };
 *
 *         int32_t m_ID;
 *         float m_size[3];
 *         const char* m_name_lang;
 *         const char* m_icon;
 *
 *         static consteval auto StockColumns() {
 *             return Formats::StockList(
 *                 Formats::Id(&ExampleRec::m_ID),
 *                 &ExampleRec::m_size,
 *                 Formats::Localised(&ExampleRec::m_name_lang),
 *                 &ExampleRec::m_icon);
 *         }
 *     };
 *
 * The type of a member says what its column holds and how wide it is: a number of 32 or 8 bits, a text for
 * `const char*`, one column for each element of an array and for each value of a small structure such as a range. The
 * number of columns and the size of a record come from the list, and a file with others is refused.
 */

/// The columns of a record and its bytes in the file.
struct StockShape {
    uint32_t columns = 0;
    uint32_t rowSize = 0;
};

/// The parts of a file whose header was checked.
struct StockParts {
    uint32_t rows = 0;
    Bytes records;
    Bytes texts;
};

/// Checks the header of a file, and that its records and its texts are whole. A file without records is taken whatever
/// the rest of its header says. The reason of a refusal names the table by `name`.
bool OpenStock(Bytes file, std::string_view name, StockShape shape, StockParts& parts, ReadReport& fault);

/// The languages a localised text has a column for, before the column of its flags.
inline constexpr uint32_t STOCK_LANGUAGES = 16;

/// Where the reading of a record stands.
struct StockCursor {
    const std::byte* at = nullptr;
    uint32_t number = 0; ///< of the record in the file
    uint32_t language = 0;
    std::span<const char> texts; ///< the texts of the file, a zero at the end
    uint32_t strayTexts = 0;     ///< the columns that named none of them

    template <class Value>
    void Take(Value& value) {
        std::memcpy(&value, this->at, sizeof(value));
        this->at += sizeof(value);
    }

    /// A column that names no text of the file gives an empty one, and is counted.
    void TakeText(const char*& text) {
        uint32_t offset = 0;
        this->Take(offset);
        const bool found = offset < this->texts.size();
        text = found ? this->texts.data() + offset : "";
        this->strayTexts += !found;
    }
};

/// The columns of the file a member of this type covers.
template <class Member>
consteval StockShape ShapeOf() {
    if constexpr (std::is_array_v<Member>) {
        const StockShape element = ShapeOf<std::remove_extent_t<Member>>();
        return { element.columns * static_cast<uint32_t>(std::extent_v<Member>), element.rowSize * static_cast<uint32_t>(std::extent_v<Member>) };
    } else if constexpr (std::is_same_v<Member, const char*>) {
        return { 1, sizeof(uint32_t) };
    } else if constexpr (std::is_class_v<Member>) {
        static_assert(std::is_trivially_copyable_v<Member> && alignof(Member) == sizeof(uint32_t), "a structure of a row holds values of 32 bits only");
        return { sizeof(Member) / sizeof(uint32_t), sizeof(Member) };
    } else {
        static_assert((std::is_arithmetic_v<Member> || std::is_enum_v<Member>) && (sizeof(Member) == 4 || sizeof(Member) == 1), "a column holds 32 or 8 bits");
        return { 1, sizeof(Member) };
    }
}

/// A member filled as its type says.
template <class RowType, class Member>
struct StockColumn {
    using Row = RowType;
    static constexpr StockShape SHAPE = ShapeOf<Member>();

    Member Row::*member;

    void Read(Row& row, StockCursor& from) const {
        if constexpr (std::is_same_v<Member, const char*>) {
            from.TakeText(row.*member);
        } else if constexpr (std::is_same_v<std::remove_extent_t<Member>, const char*>) {
            for (const char*& text : row.*member) {
                from.TakeText(text);
            }
        } else {
            from.Take(row.*member);
        }
    }
};

/// The first elements of an array: the file has fewer than the row, whose others keep their value.
template <class RowType, class Element, size_t HELD, uint32_t COUNT>
struct StockFirst {
    using Row = RowType;
    static_assert(COUNT > 0 && COUNT < HELD, "an array the file fills whole is named alone");
    static constexpr StockShape SHAPE = ShapeOf<Element[COUNT]>();

    Element (Row::*member)[HELD];

    void Read(Row& row, StockCursor& from) const {
        for (uint32_t element = 0; element < COUNT; ++element) {
            if constexpr (std::is_same_v<Element, const char*>) {
                from.TakeText((row.*member)[element]);
            } else {
                from.Take((row.*member)[element]);
            }
        }
    }
};

/// A value of each structure of an array, when the file has all the first values, then all the second ones. Of a value that is itself
/// an array the file has the first COUNT elements.
template <class RowType, class Element, size_t HELD, class Value, uint32_t COUNT>
struct StockEach {
    using Row = RowType;
    using One = std::remove_extent_t<Value>;
    static_assert((std::is_arithmetic_v<One> || std::is_enum_v<One>) && sizeof(One) == sizeof(uint32_t), "each value holds 32 bits");
    static_assert(COUNT > 0 && COUNT <= sizeof(Value) / sizeof(One), "the file has no more than the row holds");
    static constexpr StockShape SHAPE = ShapeOf<One[HELD * COUNT]>();

    Element (Row::*member)[HELD];
    Value Element::*value;

    /// The values the file has of one of the structures.
    static std::span<const One> Of(const Value& value) {
        if constexpr (std::is_array_v<Value>) {
            return std::span<const One>(value).first(COUNT);
        } else {
            return std::span<const One>(&value, 1);
        }
    }

    void Read(Row& row, StockCursor& from) const {
        for (Element& element : row.*member) {
            if constexpr (std::is_array_v<Value>) {
                std::ranges::for_each(std::span<One>(element.*value).first(COUNT), [&](One& one) { from.Take(one); });
            } else {
                from.Take(element.*value);
            }
        }
    }
};

/// The column that numbers the rows. Rows are found by it as an int32_t, whatever the sign the member has.
template <class RowType, class Number>
struct StockId : StockColumn<RowType, Number> {
    static_assert(std::is_same_v<Number, int32_t> || std::is_same_v<Number, uint32_t>, "the number of a row has 32 bits");
};

/// A number the file holds in 8 bits and the row in 32.
template <class RowType>
struct StockByte {
    using Row = RowType;
    static constexpr StockShape SHAPE = { 1, 1 };

    uint32_t Row::*member;

    void Read(Row& row, StockCursor& from) const {
        uint8_t value = 0;
        from.Take(value);
        row.*member = value;
    }
};

/// The number of a row in a file that has no column for it: it takes nothing from the file.
template <class RowType>
struct StockRowNumber {
    using Row = RowType;
    static constexpr StockShape SHAPE = {};

    int32_t Row::*member;

    void Read(Row& row, StockCursor& from) const { row.*member = static_cast<int32_t>(from.number); }
};

/// A text with a column for each language and one for its flags: the member is the text of the language of the client.
template <class RowType>
struct StockLocalised {
    using Row = RowType;
    static constexpr StockShape SHAPE = { STOCK_LANGUAGES + 1, (STOCK_LANGUAGES + 1) * sizeof(uint32_t) };

    const char* Row::*member;

    void Read(Row& row, StockCursor& from) const {
        const std::byte* const next = from.at + SHAPE.rowSize;
        from.at += from.language * sizeof(uint32_t);
        from.TakeText(row.*member);
        from.at = next;
    }
};

template <class Row, class Number>
consteval StockId<Row, Number> Id(Number Row::*member) {
    return { { member } };
}

template <class Row>
consteval StockRowNumber<Row> RowNumber(int32_t Row::*member) {
    return { member };
}

template <class Row>
consteval StockLocalised<Row> Localised(const char* Row::*member) {
    return { member };
}

template <class Row>
consteval StockByte<Row> Byte(uint32_t Row::*member) {
    return { member };
}

/// FirstOf<2>(&ExampleRow::color): the file has two of the colours of the row.
template <uint32_t COUNT, class Row, class Element, size_t HELD>
consteval StockFirst<Row, Element, HELD, COUNT> FirstOf(Element (Row::*member)[HELD]) {
    return { member };
}

/// Each(&ExampleRow::lamps, &Lamp::color): the colours of all the lamps follow each other in the file.
template <class Row, class Element, size_t HELD, class Value>
consteval StockEach<Row, Element, HELD, Value, 1> Each(Element (Row::*member)[HELD], Value Element::*value) {
    static_assert(!std::is_array_v<Value>, "EachFirstOf says how many elements of an array the file has");
    return { member, value };
}

/// EachFirstOf<3>(&ExampleRow::lamps, &Lamp::words): the first three words of the first lamp, then those of the second.
template <uint32_t COUNT, class Row, class Element, size_t HELD, class Value>
consteval StockEach<Row, Element, HELD, Value, COUNT> EachFirstOf(Element (Row::*member)[HELD], Value Element::*value) {
    return { member, value };
}

template <class Column>
inline constexpr bool NUMBERS_ROWS = false;
template <class Row, class Number>
inline constexpr bool NUMBERS_ROWS<StockId<Row, Number>> = true;
template <class Row>
inline constexpr bool NUMBERS_ROWS<StockRowNumber<Row>> = true;

/// The columns of a row type. The first one numbers the rows: Id or RowNumber.
template <class First, class... Others>
struct StockColumnList {
    using Row = typename First::Row;
    static_assert(NUMBERS_ROWS<First> && (!NUMBERS_ROWS<Others> && ...), "the first column of the list, and no other, is the number of the row");
    static_assert((std::is_same_v<Row, typename Others::Row> && ...), "the columns are those of one row type");
    static constexpr StockShape SHAPE = { (First::SHAPE.columns + ... + Others::SHAPE.columns), (First::SHAPE.rowSize + ... + Others::SHAPE.rowSize) };

    std::tuple<First, Others...> columns;

    /// Returns how many of its texts are not in the file.
    uint32_t Read(Row& row, StockCursor from) const {
        std::apply([&](const auto&... column) { (column.Read(row, from), ...); }, this->columns);
        return from.strayTexts;
    }

    int32_t IdOf(const Row& row) const { return static_cast<int32_t>(row.*(std::get<0>(this->columns).member)); }
};

template <class Column>
consteval Column AsColumn(Column column) {
    return column;
}

template <class Row, class Member>
consteval StockColumn<Row, Member> AsColumn(Member Row::*member) {
    return { member };
}

template <class... Columns>
consteval auto StockList(Columns... columns) {
    return StockColumnList<decltype(AsColumn(columns))...>{ { AsColumn(columns)... } };
}

/// A row type with a 3.3.5 file and the list of its columns.
template <class Row>
concept StockRow = requires { requires Row::FILES.stock != nullptr; } && requires(const Row& row) {
    { Row::StockColumns().IdOf(row) } -> std::same_as<int32_t>;
};

/// The number a row is found by.
template <StockRow Row>
int32_t StockIdOf(const Row& row) {
    static constexpr auto COLUMNS = Row::StockColumns();
    return COLUMNS.IdOf(row);
}

/// The rows of a file in the order of the file, and the texts they point into. Moved, the rows stay good; a copy would point
/// into the texts of the first.
template <class Row>
struct StockRows {
    StockRows() = default;
    StockRows(StockRows&&) = default;
    StockRows& operator=(StockRows&&) = default;

    std::vector<Row> rows;
    std::vector<char> texts;
    uint32_t strayTexts = 0; ///< the columns that name a text outside of the file: those are empty
};

/**
 * Fills the rows from a whole file, which may go afterwards. A text is asked from the file only for the language read: the
 * columns of the others are not looked at. One that lies outside of the file is an empty text, and `strayTexts` counts it.
 * False when the file is refused, and `into` is then empty.
 */
template <StockRow Row>
bool ReadStockRows(Bytes file, uint32_t language, StockRows<Row>& into, ReadReport& fault) {
    static constexpr auto COLUMNS = Row::StockColumns();
    into = {};
    StockParts parts;
    if (!OpenStock(file, StockFileOf<Row>(), COLUMNS.SHAPE, parts, fault)) {
        return false;
    }
    if (language >= STOCK_LANGUAGES) {
        return fault.Refuse(StockFileOf<Row>() + " has no texts for the language " + std::to_string(language));
    }
    if (parts.rows == 0) {
        return true;
    }
    StockRows<Row> read;
    read.texts.resize(parts.texts.size() + 1); // the zero after the last text, should the file lack it
    if (!parts.texts.empty()) {
        std::memcpy(read.texts.data(), parts.texts.data(), parts.texts.size());
    }
    read.rows.resize(parts.rows);
    for (uint32_t number = 0; number < parts.rows; ++number) {
        const size_t place = static_cast<size_t>(number) * COLUMNS.SHAPE.rowSize;
        read.strayTexts += COLUMNS.Read(read.rows[number], { parts.records.data() + place, number, language, read.texts });
    }
    into = std::move(read);
    return true;
}

} // namespace Formats
