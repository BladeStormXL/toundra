#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class DeclinedWordCasesRec {
    public:
    int32_t m_id;
    int32_t m_declinedWordID;
    int32_t m_caseIndex;
    const char* m_declinedWord;

    static constexpr Formats::TableFiles FILES = { .stock = "DeclinedWordCases", .isOptional = true };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&DeclinedWordCasesRec::m_id),
            &DeclinedWordCasesRec::m_declinedWordID,
            &DeclinedWordCasesRec::m_caseIndex,
            &DeclinedWordCasesRec::m_declinedWord);
    }
};
