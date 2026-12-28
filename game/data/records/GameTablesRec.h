#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class GameTablesRec {
    public:
    const char* m_name;
    int32_t m_numRows;
    int32_t m_numColumns;
    int32_t m_generatedID;

    static constexpr Formats::TableFiles FILES = { .stock = "GameTables" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::RowNumber(&GameTablesRec::m_generatedID),
            &GameTablesRec::m_name,
            &GameTablesRec::m_numRows,
            &GameTablesRec::m_numColumns);
    }
};
