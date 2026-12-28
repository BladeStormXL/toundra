#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class Cfg_ConfigsRec {
    public:
    int32_t m_id;
    int32_t m_realmType;
    int32_t m_playerKillingAllowed;
    int32_t m_roleplaying;
    int32_t m_generatedID;

    static constexpr Formats::TableFiles FILES = { .stock = "Cfg_Configs" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::RowNumber(&Cfg_ConfigsRec::m_generatedID),
            &Cfg_ConfigsRec::m_id,
            &Cfg_ConfigsRec::m_realmType,
            &Cfg_ConfigsRec::m_playerKillingAllowed,
            &Cfg_ConfigsRec::m_roleplaying);
    }
};
