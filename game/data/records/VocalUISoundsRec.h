#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

enum VOCALUISOUNDS : int32_t;

class VocalUISoundsRec {
    public:
    int32_t m_ID;
    VOCALUISOUNDS m_vocalUIEnum;
    int32_t m_raceID;
    int32_t m_NormalSoundID [2];
    int32_t m_PissedSoundID [2];

    static constexpr Formats::TableFiles FILES = { .stock = "VocalUISounds" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&VocalUISoundsRec::m_ID),
            &VocalUISoundsRec::m_vocalUIEnum,
            &VocalUISoundsRec::m_raceID,
            &VocalUISoundsRec::m_NormalSoundID,
            &VocalUISoundsRec::m_PissedSoundID);
    }
};
