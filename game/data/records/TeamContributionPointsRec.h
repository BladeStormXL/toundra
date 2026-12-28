#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class TeamContributionPointsRec {
    public:
    int32_t m_id;
    float m_data;

    static constexpr Formats::TableFiles FILES = { .stock = "TeamContributionPoints" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&TeamContributionPointsRec::m_id),
            &TeamContributionPointsRec::m_data);
    }
};
