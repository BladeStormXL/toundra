#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class EmotesTextDataRec {
    public:
    int32_t m_ID;
    const char* m_text_lang;

    static constexpr Formats::TableFiles FILES = { .stock = "EmotesTextData" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&EmotesTextDataRec::m_ID),
            Formats::Localised(&EmotesTextDataRec::m_text_lang));
    }
};
