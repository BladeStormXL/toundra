#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class gtChanceToMeleeCritRec {
    public:
    float m_data;
    int32_t m_generatedID;

    static constexpr Formats::TableFiles FILES = { .stock = "gtChanceToMeleeCrit" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::RowNumber(&gtChanceToMeleeCritRec::m_generatedID),
            &gtChanceToMeleeCritRec::m_data);
    }
};
