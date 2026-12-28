#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class DurabilityQualityRec {
    public:
    int32_t m_id;
    float m_data;

    static constexpr Formats::TableFiles FILES = { .stock = "DurabilityQuality" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&DurabilityQualityRec::m_id),
            &DurabilityQualityRec::m_data);
    }
};
