#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class gtChanceToSpellCritBaseRec {
    public:
    float m_data;
    int32_t m_generatedID;

    static constexpr Formats::TableFiles FILES = { .stock = "gtChanceToSpellCritBase" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::RowNumber(&gtChanceToSpellCritBaseRec::m_generatedID),
            &gtChanceToSpellCritBaseRec::m_data);
    }
};
