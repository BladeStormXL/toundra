#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class GMTicketCategoryRec {
    public:
    int32_t m_id;
    const char* m_category;

    static constexpr Formats::TableFiles FILES = { .stock = "GMTicketCategory" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&GMTicketCategoryRec::m_id),
            Formats::Localised(&GMTicketCategoryRec::m_category));
    }
};
