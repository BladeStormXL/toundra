#pragma once

#include <cstdint>
#include <string>
#include "game/data/Tables.h"
#include "game/data/db2/ItemLooks.h"
#include "game/data/db2/ItemRows.h"
#include "game/data/dbc/DBClient.h"
#include "game/data/records/ItemDisplayInfoRec.h"

// The displays the scenes put in a hand on data with the newer files.

/// The file of the newer model of a display that is held, or nothing.
inline std::string NewerHeldFile(uint32_t display) {
    const ItemLook* const look = ItemLooks::Of(display, 0, 0, 0);
    const ItemModel* const held = look ? look->Held() : nullptr;
    return held && !held->textures.empty() ? held->path : std::string();
}

/// The name of a file alone, in small letters, without its folder and its ending.
inline std::string StemOf(const std::string& path) {
    std::string stem = path.substr(path.find_last_of("/\\") + 1);
    stem = stem.substr(0, stem.find('.'));

    for (char& letter : stem) {
        letter = static_cast<char>(tolower(static_cast<unsigned char>(letter)));
    }

    return stem;
}

/// The first display whose newer model has a name that begins so. `isInBoth`: the 3.3.5 file has it too, with another model; else it
/// has no such display. 0: there is none.
inline uint32_t NewerDisplay(const char* begins, bool isInBoth) {
    for (const ItemDisplayRow& row : g_table<ItemDisplayRow>.Rows()) {
        ItemDisplayInfoRec stock;
        const bool isStock = g_itemDisplayInfoDB.GetRecord(static_cast<int32_t>(row.id), &stock) != 0;

        if (!row.models[0] || isStock != isInBoth || (isStock && !*stock.m_modelName[0])) {
            continue;
        }

        const std::string stem = StemOf(NewerHeldFile(row.id));

        if (stem.starts_with(begins) && (!isStock || stem != StemOf(stock.m_modelName[0]))) {
            return row.id;
        }
    }

    return 0;
}
