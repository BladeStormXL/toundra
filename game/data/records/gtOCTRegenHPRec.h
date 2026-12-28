#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class gtOCTRegenHPRec {
    public:
    float m_data;
    int32_t m_generatedID;

    static constexpr Formats::TableFiles FILES = { .stock = "gtOCTRegenHP" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::RowNumber(&gtOCTRegenHPRec::m_generatedID),
            &gtOCTRegenHPRec::m_data);
    }
};
