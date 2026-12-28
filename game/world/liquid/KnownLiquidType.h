#pragma once

#include <cstdint>
#include "game/data/Tables.h"
#include "game/data/db2/LiquidRows.h"
#include "game/data/dbc/DBClient.h"

/**
 * The liquid a file names, as the client can use it: itself when LiquidType has a row for it, else water. No liquid
 * (0) stays no liquid. What takes a liquid type from a file passes it through here once, so that what reads the row
 * later always finds one.
 */
inline uint32_t KnownLiquidType(uint32_t type) {
    return !type || g_table<LiquidTypeRow>.FindStock(static_cast<int32_t>(type)) ? type : static_cast<uint32_t>(LIQUID_TYPE_WATER);
}

/**
 * Whether the tables of the newer files say that a liquid is a fog over the ground: its material is seen and nothing
 * else, no surface one swims in. False for a liquid they do not have, and without them.
 */
inline bool LiquidIsFog(uint32_t type) {
    const LiquidTypeRow* row = g_table<LiquidTypeRow>.Find(type);
    const LiquidMaterialRow* material = row ? g_table<LiquidMaterialRow>.Find(row->materialId) : nullptr;
    return material && material->flags & LiquidMaterialRow::FLAG_SEEN_ONLY;
}
