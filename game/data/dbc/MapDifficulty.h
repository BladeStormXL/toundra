#pragma once

#include <cstdint>

class MapDifficultyRec;
class MapRec;

/// The row of MapDifficulty for a map at a difficulty, and its place in the table in `index`. Null when there is none.
const MapDifficultyRec* GetMapDifficultyEntryByMapIdAndDifficulty(int32_t mapId, uint32_t difficulty, int32_t* index);
int32_t GetMaxPlayersForMap(const MapRec* map, int32_t difficulty);
int32_t GetMapResetTime(int32_t mapId, uint32_t difficulty);
