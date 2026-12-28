#include "game/data/dbc/MapDifficulty.h"
#include "game/data/Tables.h"
#include "game/data/records/MapDifficultyRec.h"
#include "game/data/records/MapRec.h"

const MapDifficultyRec* GetMapDifficultyEntryByMapIdAndDifficulty(int32_t mapId, uint32_t difficulty, int32_t* index) {
    for (int32_t i = 0; i < g_table<MapDifficultyRec>.Size(); i++) {
        const MapDifficultyRec* rec = g_table<MapDifficultyRec>.At(i);

        if (rec->m_mapID != mapId) {
            continue;
        }

        for (int32_t j = i; j < g_table<MapDifficultyRec>.Size(); j++) {
            const MapDifficultyRec* entry = g_table<MapDifficultyRec>.At(j);

            if (entry->m_mapID != mapId) {
                break;
            }

            if (entry->m_difficulty == static_cast<int32_t>(difficulty)) {
                if (index) {
                    *index = j;
                }

                return entry;
            }
        }
    }

    return nullptr;
}

int32_t GetMaxPlayersForMap(const MapRec* map, int32_t difficulty) {
    const MapDifficultyRec* entry = GetMapDifficultyEntryByMapIdAndDifficulty(map->m_ID, difficulty, nullptr);

    if (!entry || !entry->m_maxPlayers) {
        return map->m_maxPlayers;
    }

    return entry->m_maxPlayers;
}

int32_t GetMapResetTime(int32_t mapId, uint32_t difficulty) {
    const MapDifficultyRec* entry = GetMapDifficultyEntryByMapIdAndDifficulty(mapId, difficulty, nullptr);

    if (entry) {
        return entry->m_raidDuration;
    }

    return 0;
}
