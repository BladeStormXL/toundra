#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class UISoundLookupsRec {
    public:
    int32_t m_ID;
    int32_t m_SoundID;
    const char* m_SoundName;

    static constexpr Formats::TableFiles FILES = { .stock = "UISoundLookups" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&UISoundLookupsRec::m_ID),
            &UISoundLookupsRec::m_SoundID,
            &UISoundLookupsRec::m_SoundName);
    }
};
