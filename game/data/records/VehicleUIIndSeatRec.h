#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class VehicleUIIndSeatRec {
    public:
    int32_t m_id;
    int32_t m_vehicleUiindicatorID;
    int32_t m_virtualSeatIndex;
    float m_xpos;
    float m_ypos;

    static constexpr Formats::TableFiles FILES = { .stock = "VehicleUIIndSeat" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&VehicleUIIndSeatRec::m_id),
            &VehicleUIIndSeatRec::m_vehicleUiindicatorID,
            &VehicleUIIndSeatRec::m_virtualSeatIndex,
            &VehicleUIIndSeatRec::m_xpos,
            &VehicleUIIndSeatRec::m_ypos);
    }
};
