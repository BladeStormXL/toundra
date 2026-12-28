#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class gtOCTClassCombatRatingScalarRec {
    public:
    int32_t m_id;
    float m_data;

    static constexpr Formats::TableFiles FILES = { .stock = "gtOCTClassCombatRatingScalar" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&gtOCTClassCombatRatingScalarRec::m_id),
            &gtOCTClassCombatRatingScalarRec::m_data);
    }
};
