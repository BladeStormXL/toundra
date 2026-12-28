#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class DeclinedWordRec {
    public:
    int32_t m_id;
    const char* m_word;

    static constexpr Formats::TableFiles FILES = { .stock = "DeclinedWord", .isOptional = true };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&DeclinedWordRec::m_id),
            &DeclinedWordRec::m_word);
    }
};
