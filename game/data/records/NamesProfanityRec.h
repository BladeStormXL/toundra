#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class NamesProfanityRec {
    public:
    int32_t m_ID;
    const char* m_Name;
    int32_t m_language;

    static constexpr Formats::TableFiles FILES = { .stock = "NamesProfanity" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&NamesProfanityRec::m_ID),
            &NamesProfanityRec::m_Name,
            &NamesProfanityRec::m_language);
    }
};
