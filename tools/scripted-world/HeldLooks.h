#pragma once

#include <cstdint>
#include <string>
#include "game/data/Tables.h"
#include "game/data/db2/ItemLooks.h"
#include "game/data/db2/ItemRows.h"
#include "game/data/records/ItemDisplayInfoRec.h"
#include "tools/scripted-world/NamedFiles.h"

// The displays the scenes put in a hand on data with the newer files.

/// The file of the newer model of a display that is held, or nothing.
inline std::string NewerHeldFile(uint32_t display) {
    const ItemLook* const look = ItemLooks::Of(display, 0, 0, 0);
    const ItemModel* const held = look ? look->Held() : nullptr;
    return held && !held->textures.empty() ? NameOf(FileKey(held->file)) : std::string();
}

/// A path as one way to write it: small letters, one kind of stroke, no ending.
inline std::string PlainPath(const std::string& path) {
    std::string plain = path.substr(0, path.find_last_of('.'));

    for (char& letter : plain) {
        letter = letter == '\\' ? '/' : static_cast<char>(tolower(static_cast<unsigned char>(letter)));
    }

    return plain;
}

/// The first display whose newer model has a name that begins so. `isInBoth`: the 3.3.5 file has it too, with a model of another
/// path; else it has no such display. 0: there is none.
inline uint32_t NewerDisplay(const char* begins, bool isInBoth) {
    for (const ItemDisplayRow& row : g_table<ItemDisplayRow>.Rows()) {
        const ItemDisplayInfoRec* stock = g_table<ItemDisplayInfoRec>.Find(static_cast<int32_t>(row.id));

        if (!row.models[0] || (stock != nullptr) != isInBoth || (stock && !*stock->m_modelName[0])) {
            continue;
        }

        const std::string path = PlainPath(NewerHeldFile(row.id));
        const std::string name = path.substr(path.find_last_of('/') + 1);
        // Those with a string are named as the crossbows, which have none.
        const bool isNamed = name.starts_with(begins) && name.find("crossbow") == std::string::npos;

        if (isNamed && (!stock || path != PlainPath(std::string("item/objectcomponents/weapon/") + stock->m_modelName[0]))) {
            return row.id;
        }
    }

    return 0;
}
