#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <tuple>
#include <type_traits>
#include <vector>
#include "engine/formats/tables/StockRows.h"

/** Where the record of a row type keeps each column of its 3.3.5 file, worked out from the list of the row type. */
namespace Formats {

/// Where a row in memory holds a column of its file.
struct StockPlace {
    enum class Kind : uint8_t {
        Word, ///< 32 bits, a whole number or a float
        Byte, ///< 8 bits
        Text, ///< a `const char*`
    };

    uint32_t offset = 0;
    Kind kind = Kind::Word;
};

/// The bytes from the start of a row to one of its members.
template <class Row, class Member>
uint32_t StockOffset(const Row& row, const Member& member) {
    return static_cast<uint32_t>(std::as_bytes(std::span(&member, 1)).data() - std::as_bytes(std::span(&row, 1)).data());
}

/// The first `columns` values of a member, one after another in memory as in the file.
template <class Member>
void AddPlacesOf(uint32_t first, uint32_t columns, std::vector<StockPlace>& places) {
    using Value = std::remove_all_extents_t<Member>;
    static constexpr StockPlace::Kind KIND = std::is_same_v<Value, const char*> ? StockPlace::Kind::Text : sizeof(Value) == 1 ? StockPlace::Kind::Byte
                                                                                                                              : StockPlace::Kind::Word;
    static constexpr uint32_t STEP = sizeof(Member) / ShapeOf<Member>().columns;

    for (uint32_t value = 0; value < columns; value++) {
        places.push_back({ first + value * STEP, KIND });
    }
}

/// A member has a column for each of its values.
template <class Row, class Member>
void AddStockPlaces(const StockColumn<Row, Member>& column, const Row& row, std::vector<StockPlace>& places) {
    AddPlacesOf<Member>(StockOffset(row, row.*column.member), StockColumn<Row, Member>::SHAPE.columns, places);
}

/// An array the file has the first elements of: the others have no column.
template <class Row, class Element, size_t HELD, uint32_t COUNT>
void AddStockPlaces(const StockFirst<Row, Element, HELD, COUNT>& column, const Row& row, std::vector<StockPlace>& places) {
    AddPlacesOf<Element[HELD]>(StockOffset(row, row.*column.member), StockFirst<Row, Element, HELD, COUNT>::SHAPE.columns, places);
}

/// A value of each structure of an array.
template <class Row, class Element, size_t HELD, class Value, uint32_t COUNT>
void AddStockPlaces(const StockEach<Row, Element, HELD, Value, COUNT>& column, const Row& row, std::vector<StockPlace>& places) {
    for (const Element& element : row.*column.member) {
        for (const auto& value : column.Of(element.*column.value)) {
            places.push_back({ StockOffset(row, value), StockPlace::Kind::Word });
        }
    }
}

/// The number of a row that its file has no column for.
template <class Row>
void AddStockPlaces(const StockRowNumber<Row>&, const Row&, std::vector<StockPlace>&) {
}

/// The file has 8 bits, the row 32.
template <class Row>
void AddStockPlaces(const StockByte<Row>& column, const Row& row, std::vector<StockPlace>& places) {
    places.push_back({ StockOffset(row, row.*column.member), StockPlace::Kind::Word });
}

/// Every column of a localised text leads to the one text the row keeps.
template <class Row>
void AddStockPlaces(const StockLocalised<Row>& column, const Row& row, std::vector<StockPlace>& places) {
    places.insert(places.end(), StockLocalised<Row>::SHAPE.columns, { StockOffset(row, row.*column.member), StockPlace::Kind::Text });
}

/// The columns of the file of a row type, in its order.
template <StockRow Row>
std::vector<StockPlace> StockPlaces() {
    static constexpr auto COLUMNS = Row::StockColumns();
    const Row row {};
    std::vector<StockPlace> places;
    places.reserve(COLUMNS.SHAPE.columns);
    std::apply([&](const auto&... column) { (AddStockPlaces(column, row, places), ...); }, COLUMNS.columns);
    return places;
}

/// Where a row keeps the number it is found by, whether its file has a column for it or not.
template <StockRow Row>
uint32_t StockIdOffset() {
    static constexpr auto COLUMNS = Row::StockColumns();
    const Row row {};
    return StockOffset(row, row.*(std::get<0>(COLUMNS.columns).member));
}

} // namespace Formats
