#pragma once

#include "engine/console/ConsoleVar.h"
#include "engine/console/Types.h"
#include "engine/storm/storm.h"
#include "game/world/map/CMap.h"

/**
 * The setting modernStockMaps of the test programs, which the client does not have: with 0 the programs of the game draw the maps of the older
 * files, from the next map loaded on, so that their pictures can be compared with those of the game. Once, before the first map.
 */
inline void RegisterStockMapsSwitch() {
    const auto set = [](CVar*, const char*, const char* value, void*) {
        CMap::SetStockMapsNewer(SStrToInt(value) != 0);
        return true;
    };
    const CVar* const setting = CVar::Register("modernStockMaps", "draw the maps of the older files with the programs of the newer client", CVAR_FLAGS::CVAR_NONE, "1", set, CATEGORY_GRAPHICS, false, nullptr, false);
    CMap::SetStockMapsNewer(setting->m_intValue != 0);
}
