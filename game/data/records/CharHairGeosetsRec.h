#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"
#include <windows.h>

class CharHairGeosetsRec {
    public:
    int32_t m_ID;
    int32_t m_raceID;
    int32_t m_sexID;
    int32_t m_VariationID;
    int32_t m_GeosetID;
    BOOL m_Showscalp;

    static constexpr Formats::TableFiles FILES = { .stock = "CharHairGeosets" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&CharHairGeosetsRec::m_ID),
            &CharHairGeosetsRec::m_raceID,
            &CharHairGeosetsRec::m_sexID,
            &CharHairGeosetsRec::m_VariationID,
            &CharHairGeosetsRec::m_GeosetID,
            &CharHairGeosetsRec::m_Showscalp);
    }
};
