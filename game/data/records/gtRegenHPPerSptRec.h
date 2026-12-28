#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class gtRegenHPPerSptRec {
    public:
    float m_data;
    int32_t m_generatedID;

    static constexpr Formats::TableFiles FILES = { .stock = "gtRegenHPPerSpt" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::RowNumber(&gtRegenHPPerSptRec::m_generatedID),
            &gtRegenHPPerSptRec::m_data);
    }
};
