#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class FootprintTexturesRec {
    public:
    int32_t m_ID;
    const char* m_FootstepFilename;

    static constexpr Formats::TableFiles FILES = { .stock = "FootprintTextures" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&FootprintTexturesRec::m_ID),
            &FootprintTexturesRec::m_FootstepFilename);
    }
};
