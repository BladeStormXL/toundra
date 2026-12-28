#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class SpellMechanicRec {
    public:
    int32_t m_id;
    const char* m_stateName;

    static constexpr Formats::TableFiles FILES = { .stock = "SpellMechanic" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&SpellMechanicRec::m_id),
            Formats::Localised(&SpellMechanicRec::m_stateName));
    }
};
