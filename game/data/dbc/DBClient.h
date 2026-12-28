#pragma once

#include "game/data/dbc/Types.h"
#include "game/data/dbc/RecordTable.h"
#include "game/data/records/SpellRec.h"
#include "game/data/records/Startup_StringsRec.h"
#include "game/data/records/VideoHardwareRec.h"

class ItemSubClassRec;
class MapDifficultyRec;
class MapRec;

enum ITEM_CLASS : int32_t;

enum STRINGLOOKUP : uint32_t {
    SLOOKUP_INVENTORYICONPATH = 3,
    NUM_STRINGLOOKUPS = 4, // 12213 assertion bound

    // Unused 0.5.3 definitions; current assignments are unverified.
    // SLOOKUP_UNUSED = 0,
    // SLOOKUP_DEFAULTCURSOR = 1,
    // SLOOKUP_INVENTORYICONBUTTONGEOMETRY = 2,
    // SLOOKUP_QUESTGIVERINDICATORTEXTURE = 4,
    // SLOOKUP_QUESTGIVERINDICATORMODEL = 5,
    // SLOOKUP_QUESTGIVERINDICATORMODELFUTURE = 6,
    // SLOOKUP_TAXINODEINDICATORMODEL = 7,
    // SLOOKUP_BINDERINDICATORMODEL = 8,
    // SLOOKUP_QUESTGIVERINDICATORMODELCOMPLETION = 9,
    // NUM_STRINGLOOKUPS = 10,
};

extern const char* g_localeNames[NUM_DB_LOCALES];

const MapDifficultyRec* GetMapDifficultyEntryByMapIdAndDifficulty(int32_t mapId, uint32_t difficulty, int32_t* index);
int32_t GetMaxPlayersForMap(const MapRec* map, int32_t difficulty);
int32_t GetMapResetTime(int32_t mapId, uint32_t difficulty);
extern RecordTable<SpellRec> g_spellDB;

uint32_t ClientDBGetNumWeaponSubclasses();
int32_t ClientDBGetUnarmedWeapon();
/// Reads every table of the game. Once in the life of the program: some rows are worked on after they are read, the places of the
/// 3.3.5 lights among them, and a second call would do that to them again.
void ClientDBInitialize();
void ClientDBShutdown();
void GameTablesInitialize();
void InitLights(bool transform);
// Lights.cpp; DayNight::LoadLightIntBand uses it (inferred).
class CImVector InterpolateIntBand(const class LightIntBandRec& rec, int32_t time);
void InitResistances();
void InitTerrainTypeFlags();
void SDBItemSubclassInitialize();
const ItemSubClassRec* SDBItemSubclassGetSubClassRec(ITEM_CLASS classID, uint32_t subClassID);
int32_t GetPhysicalDamageClassID();
uint32_t GetPhysicalDamageClassMask();

int32_t GetMapResetTime(int32_t mapId, uint32_t difficulty);
DB_LOCALE_INDEX LocaleNameToIndex(const char* locale);

void DBCache_ClearTemporaryCaches();
const char* ClientDBStringLookup(STRINGLOOKUP lookup);
