#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class StringLookupsRec {
    public:
    int32_t m_ID;
    const char* m_String;

    static constexpr Formats::TableFiles FILES = { .stock = "StringLookups" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&StringLookupsRec::m_ID),
            &StringLookupsRec::m_String);
    }
};
