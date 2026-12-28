#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class LanguageWordsRec {
    public:
    int32_t m_ID;
    int32_t m_languageID;
    const char* m_word;

    static constexpr Formats::TableFiles FILES = { .stock = "LanguageWords" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&LanguageWordsRec::m_ID),
            &LanguageWordsRec::m_languageID,
            &LanguageWordsRec::m_word);
    }
};
