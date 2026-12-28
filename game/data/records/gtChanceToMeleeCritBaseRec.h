#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class gtChanceToMeleeCritBaseRec {
    public:
    float m_data;
    int32_t m_generatedID;

    static constexpr Formats::TableFiles FILES = { .stock = "gtChanceToMeleeCritBase" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::RowNumber(&gtChanceToMeleeCritBaseRec::m_generatedID),
            &gtChanceToMeleeCritBaseRec::m_data);
    }
};
