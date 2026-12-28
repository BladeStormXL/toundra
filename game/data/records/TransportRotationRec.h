#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class TransportRotationRec {
    public:
    int32_t m_id;
    int32_t m_gameObjectsID;
    int32_t m_TimeIndex;
    float m_rot [4];

    static constexpr Formats::TableFiles FILES = { .stock = "TransportRotation" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&TransportRotationRec::m_id),
            &TransportRotationRec::m_gameObjectsID,
            &TransportRotationRec::m_TimeIndex,
            &TransportRotationRec::m_rot);
    }
};
