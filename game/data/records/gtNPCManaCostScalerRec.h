#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class gtNPCManaCostScalerRec {
    public:
    float m_data;
    int32_t m_generatedID;

    static constexpr Formats::TableFiles FILES = { .stock = "gtNPCManaCostScaler" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::RowNumber(&gtNPCManaCostScalerRec::m_generatedID),
            &gtNPCManaCostScalerRec::m_data);
    }
};
