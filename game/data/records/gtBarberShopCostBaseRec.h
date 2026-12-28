#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class gtBarberShopCostBaseRec {
    public:
    float m_data;
    int32_t m_generatedID;

    static constexpr Formats::TableFiles FILES = { .stock = "gtBarberShopCostBase" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::RowNumber(&gtBarberShopCostBaseRec::m_generatedID),
            &gtBarberShopCostBaseRec::m_data);
    }
};
