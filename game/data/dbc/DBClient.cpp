#include "game/data/dbc/DBClient.h"
#include <atomic>
#include <span>
#include <utility>
#include <vector>
#include "engine/console/IConsole.h"
#include "engine/storm/storm.h"
#include "engine/storm/stpl.h"
#include "game/app/Client.h"
#include "game/app/Hardware.h"
#include "game/data/TableReading.h"
#include "game/data/TableRows.h"
#include "game/data/Tables.h"
#include "game/data/db2/AnimationReplacements.h"
#include "game/data/db2/Animations.h"
#include "game/data/db2/CreatureLooks.h"
#include "game/data/dbc/StockTables.h"
#include "game/data/records/MapDifficultyRec.h"
#include "game/data/records/StringLookupsRec.h"
#include "game/data/records/TerrainTypeRec.h"

const char* g_localeNames[NUM_DB_LOCALES] = { "deDE", "enGB", "enUS", "esES", "frFR", "koKR", "zhCN", "zhTW", "enCN", "enTW", "esMX", "ruRU" };

static int32_t s_physicalDamageClassID = -1;

static const ItemSubClassRec* s_unarmedWeaponSubclass;

static const ItemClassRec* s_weaponClassRecPtr;

static TSFixedArray<const ResistancesRec*> s_resistances;

static TSFixedArray<uint32_t> s_terrainTypeSoundIDs;

static TSFixedArray<const ItemSubClassRec*> s_weaponSubclasses;

RecordTable<AreaGroupRec> g_areaGroupDB;
RecordTable<AreaPOIRec> g_areaPOIDB;
RecordTable<AreaTableRec> g_areaTableDB;
RecordTable<AreaTriggerRec> g_areaTriggerDB;
RecordTable<AttackAnimKitsRec> g_attackAnimKitsDB;
RecordTable<AttackAnimTypesRec> g_attackAnimTypesDB;
RecordTable<BankBagSlotPricesRec> g_bankBagSlotPricesDB;
RecordTable<BarberShopStyleRec> g_barberShopStyleDB;
RecordTable<CameraShakesRec> g_cameraShakesDB;
RecordTable<CharBaseInfoRec> g_charBaseInfoDB;
RecordTable<CharHairGeosetsRec> g_charHairGeosetsDB;
RecordTable<CharSectionsRec> g_charSectionsDB;
RecordTable<CharStartOutfitRec> g_charStartOutfitDB;
RecordTable<CharTitlesRec> g_charTitlesDB;
RecordTable<CharacterFacialHairStylesRec> g_characterFacialHairStylesDB;
RecordTable<ChrClassesRec> g_chrClassesDB;
RecordTable<ChrRacesRec> g_chrRacesDB;
RecordTable<CinematicCameraRec> g_cinematicCameraDB;
RecordTable<CinematicSequencesRec> g_cinematicSequencesDB;
RecordTable<CreatureFamilyRec> g_creatureFamilyDB;
RecordTable<CreatureMovementInfoRec> g_creatureMovementInfoDB;
RecordTable<CreatureSpellDataRec> g_creatureSpellDataDB;
RecordTable<CreatureTypeRec> g_creatureTypeDB;
RecordTable<DanceMovesRec> g_danceMovesDB;
RecordTable<DestructibleModelDataRec> g_destructibleModelDataDB;
RecordTable<DungeonEncounterRec> g_dungeonEncounterDB;
RecordTable<DungeonMapRec> g_dungeonMapDB;
RecordTable<DungeonMapChunkRec> g_dungeonMapChunkDB;
RecordTable<DurabilityCostsRec> g_durabilityCostsDB;
RecordTable<DurabilityQualityRec> g_durabilityQualityDB;
RecordTable<ExhaustionRec> g_exhaustionDB;
RecordTable<FactionGroupRec> g_factionGroupDB;
RecordTable<FactionRec> g_factionDB;
RecordTable<FactionTemplateRec> g_factionTemplateDB;
RecordTable<FileDataRec> g_fileDataDB;
RecordTable<GameObjectArtKitRec> g_gameObjectArtKitDB;
RecordTable<GameObjectDisplayInfoRec> g_gameObjectDisplayInfoDB;
RecordTable<GemPropertiesRec> g_gemPropertiesDB;
RecordTable<GlyphPropertiesRec> g_glyphPropertiesDB;
RecordTable<GlyphSlotRec> g_glyphSlotDB;
RecordTable<HelmetGeosetVisDataRec> g_helmetGeosetVisDataDB;
RecordTable<ItemRec> g_itemDB;
RecordTable<ItemBagFamilyRec> g_itemBagFamilyDB;
RecordTable<ItemClassRec> g_itemClassDB;
RecordTable<ItemCondExtCostsRec> g_itemCondExtCostsDB;
RecordTable<ItemDisplayInfoRec> g_itemDisplayInfoDB;
RecordTable<ItemExtendedCostRec> g_itemExtendedCostDB;
RecordTable<ItemLimitCategoryRec> g_itemLimitCategoryDB;
RecordTable<ItemPetFoodRec> g_itemPetFoodDB;
RecordTable<ItemPurchaseGroupRec> g_itemPurchaseGroupDB;
RecordTable<ItemRandomPropertiesRec> g_itemRandomPropertiesDB;
RecordTable<ItemRandomSuffixRec> g_itemRandomSuffixDB;
RecordTable<ItemSetRec> g_itemSetDB;
RecordTable<ItemSubClassMaskRec> g_itemSubClassMaskDB;
RecordTable<ItemSubClassRec> g_itemSubClassDB;
RecordTable<ItemVisualEffectsRec> g_itemVisualEffectsDB;
RecordTable<ItemVisualsRec> g_itemVisualsDB;
RecordTable<LoadingScreensRec> g_loadingScreensDB;
RecordTable<LoadingScreenTaxiSplinesRec> g_loadingScreenTaxiSplinesDB;
RecordTable<LockRec> g_lockDB;
RecordTable<LockTypeRec> g_lockTypeDB;
RecordTable<MapRec> g_mapDB;
RecordTable<MapDifficultyRec> g_mapDifficultyDB;
RecordTable<MovieRec> g_movieDB;
RecordTable<MovieFileDataRec> g_movieFileDataDB;
RecordTable<MovieVariationRec> g_movieVariationDB;
RecordTable<NameGenRec> g_nameGenDB;
RecordTable<OverrideSpellDataRec> g_overrideSpellDataDB;
RecordTable<PaperDollItemFrameRec> g_paperDollItemFrameDB;
RecordTable<ParticleColorRec> g_particleColorDB;
RecordTable<PetPersonalityRec> g_petPersonalityDB;
RecordTable<ResistancesRec> g_resistancesDB;
RecordTable<RandPropPointsRec> g_randPropPointsDB;
RecordTable<ScalingStatDistributionRec> g_scalingStatDistributionDB;
RecordTable<ScalingStatValuesRec> g_scalingStatValuesDB;
RecordTable<ScreenEffectRec> g_screenEffectDB;
RecordTable<SkillCostsDataRec> g_skillCostsDataDB;
RecordTable<SkillLineAbilityRec> g_skillLineAbilityDB;
RecordTable<SkillLineCategoryRec> g_skillLineCategoryDB;
RecordTable<SkillLineRec> g_skillLineDB;
RecordTable<SkillRaceClassInfoRec> g_skillRaceClassInfoDB;
RecordTable<SkillTiersRec> g_skillTiersDB;
RecordTable<SpellCastTimesRec> g_spellCastTimesDB;
RecordTable<SpellCategoryRec> g_spellCategoryDB;
RecordTable<SpellChainEffectsRec> g_spellChainEffectsDB;
RecordTable<SpellDescriptionVariablesRec> g_spellDescriptionVariablesDB;
RecordTable<SpellDifficultyRec> g_spellDifficultyDB;
RecordTable<SpellDispelTypeRec> g_spellDispelTypeDB;
RecordTable<SpellDurationRec> g_spellDurationDB;
RecordTable<SpellEffectCameraShakesRec> g_spellEffectCameraShakesDB;
RecordTable<SpellFocusObjectRec> g_spellFocusObjectDB;
RecordTable<SpellIconRec> g_spellIconDB;
RecordTable<SpellItemEnchantmentRec> g_spellItemEnchantmentDB;
RecordTable<SpellItemEnchantmentConditionRec> g_spellItemEnchantmentConditionDB;
RecordTable<SpellMechanicRec> g_spellMechanicDB;
RecordTable<SpellMissileRec> g_spellMissileDB;
RecordTable<SpellMissileMotionRec> g_spellMissileMotionDB;
RecordTable<SpellRadiusRec> g_spellRadiusDB;
RecordTable<SpellRangeRec> g_spellRangeDB;
RecordTable<SpellRuneCostRec> g_spellRuneCostDB;
RecordTable<SpellRec> g_spellDB;
RecordTable<SpellShapeshiftFormRec> g_spellShapeshiftFormDB;
RecordTable<SpellVisualEffectNameRec> g_spellVisualEffectNameDB;
RecordTable<SpellVisualKitRec> g_spellVisualKitDB;
RecordTable<SpellVisualKitAreaModelRec> g_spellVisualKitAreaModelDB;
RecordTable<SpellVisualKitModelAttachRec> g_spellVisualKitModelAttachDB;
RecordTable<SpellVisualRec> g_spellVisualDB;
RecordTable<StableSlotPricesRec> g_stableSlotPricesDB;
RecordTable<SummonPropertiesRec> g_summonPropertiesDB;
RecordTable<TalentRec> g_talentDB;
RecordTable<TalentTabRec> g_talentTabDB;
RecordTable<TaxiNodesRec> g_taxiNodesDB;
RecordTable<TaxiPathNodeRec> g_taxiPathNodeDB;
RecordTable<TaxiPathRec> g_taxiPathDB;
RecordTable<TotemCategoryRec> g_totemCategoryDB;
RecordTable<TransportAnimationRec> g_transportAnimationDB;
RecordTable<TransportPhysicsRec> g_transportPhysicsDB;
RecordTable<TransportRotationRec> g_transportRotationDB;
RecordTable<UnitBloodLevelsRec> g_unitBloodLevelsDB;
RecordTable<UnitBloodRec> g_unitBloodDB;
RecordTable<VehicleRec> g_vehicleDB;
RecordTable<VehicleSeatRec> g_vehicleSeatDB;
RecordTable<VehicleUIIndicatorRec> g_vehicleUIIndicatorDB;
RecordTable<VehicleUIIndSeatRec> g_vehicleUIIndSeatDB;
RecordTable<WMOAreaTableRec> g_wmoAreaTableDB;
RecordTable<WeatherRec> g_weatherDB;
RecordTable<WorldMapAreaRec> g_worldMapAreaDB;
RecordTable<WorldMapContinentRec> g_worldMapContinentDB;
RecordTable<WorldMapOverlayRec> g_worldMapOverlayDB;
RecordTable<WorldMapTransformsRec> g_worldMapTransformsDB;
RecordTable<WorldSafeLocsRec> g_worldSafeLocsDB;
RecordTable<LightIntBandRec> g_lightIntBandDB;
RecordTable<LightFloatBandRec> g_lightFloatBandDB;

// What StockTables::Held gives, and whether it does.
static std::vector<StockTable> s_stockTables;
static std::atomic<bool> s_stockTablesHeld;

template <class Row>
static void ReadInto(RecordTable<Row>& table, TableReading& reading) {
    reading.file = Row::STOCK_FILE;

    if (table.Read(reading.fault)) {
        reading.strayTexts = table.GetStrayTexts();
        reading.table = DescribeStock(std::as_const(table).Rows(), table.Index());
    }
}

template <auto& TABLE>
static void ReadTable(TableReading& reading) {
    ReadInto(TABLE, reading);
}

// A table with a user of its own, which reads it before this or at its first need, and ends the client without it.
template <auto& TABLE>
static void ReadOptional(TableReading& reading) {
    reading.isRequired = false;
    ReadInto(TABLE, reading);
}

// The 3.3.5 tables that are not in HeldRows.
static constexpr void (*STOCK_TABLES[])(TableReading& reading) = {
    &ReadTable<g_areaGroupDB>,
    &ReadTable<g_areaPOIDB>,
    &ReadTable<g_areaTableDB>,
    &ReadTable<g_areaTriggerDB>,
    &ReadTable<g_attackAnimKitsDB>,
    &ReadTable<g_attackAnimTypesDB>,
    &ReadTable<g_bankBagSlotPricesDB>,
    &ReadTable<g_barberShopStyleDB>,
    &ReadTable<g_cameraShakesDB>,
    &ReadTable<g_charBaseInfoDB>,
    &ReadTable<g_charHairGeosetsDB>,
    &ReadTable<g_charSectionsDB>,
    &ReadTable<g_charStartOutfitDB>,
    &ReadTable<g_charTitlesDB>,
    &ReadTable<g_characterFacialHairStylesDB>,
    &ReadTable<g_chrClassesDB>,
    &ReadTable<g_chrRacesDB>,
    &ReadTable<g_cinematicCameraDB>,
    &ReadTable<g_cinematicSequencesDB>,
    &ReadTable<g_creatureFamilyDB>,
    &ReadTable<g_creatureMovementInfoDB>,
    &ReadTable<g_creatureSpellDataDB>,
    &ReadTable<g_creatureTypeDB>,
    &ReadTable<g_danceMovesDB>,
    &ReadTable<g_destructibleModelDataDB>,
    &ReadTable<g_dungeonEncounterDB>,
    &ReadTable<g_dungeonMapDB>,
    &ReadTable<g_dungeonMapChunkDB>,
    &ReadTable<g_durabilityCostsDB>,
    &ReadTable<g_durabilityQualityDB>,
    &ReadTable<g_exhaustionDB>,
    &ReadTable<g_factionDB>,
    &ReadTable<g_factionGroupDB>,
    &ReadTable<g_factionTemplateDB>,
    &ReadTable<g_fileDataDB>,
    &ReadTable<g_gameObjectArtKitDB>,
    &ReadTable<g_gameObjectDisplayInfoDB>,
    &ReadTable<g_gemPropertiesDB>,
    &ReadTable<g_glyphPropertiesDB>,
    &ReadTable<g_glyphSlotDB>,
    &ReadTable<g_helmetGeosetVisDataDB>,
    &ReadTable<g_itemDB>,
    &ReadTable<g_itemBagFamilyDB>,
    &ReadTable<g_itemClassDB>,
    &ReadTable<g_itemCondExtCostsDB>,
    &ReadTable<g_itemDisplayInfoDB>,
    &ReadTable<g_itemExtendedCostDB>,
    &ReadTable<g_itemLimitCategoryDB>,
    &ReadTable<g_itemPetFoodDB>,
    &ReadTable<g_itemPurchaseGroupDB>,
    &ReadTable<g_itemRandomPropertiesDB>,
    &ReadTable<g_itemRandomSuffixDB>,
    &ReadTable<g_itemSetDB>,
    &ReadTable<g_itemSubClassDB>,
    &ReadTable<g_itemSubClassMaskDB>,
    &ReadTable<g_itemVisualEffectsDB>,
    &ReadTable<g_itemVisualsDB>,
    &ReadTable<g_lightFloatBandDB>,
    &ReadTable<g_lightIntBandDB>,
    &ReadTable<g_loadingScreensDB>,
    &ReadTable<g_loadingScreenTaxiSplinesDB>,
    &ReadTable<g_lockDB>,
    &ReadTable<g_lockTypeDB>,
    &ReadTable<g_mapDB>,
    &ReadTable<g_mapDifficultyDB>,
    &ReadTable<g_movieDB>,
    &ReadTable<g_movieFileDataDB>,
    &ReadTable<g_movieVariationDB>,
    &ReadTable<g_nameGenDB>,
    &ReadTable<g_overrideSpellDataDB>,
    &ReadTable<g_paperDollItemFrameDB>,
    &ReadTable<g_particleColorDB>,
    &ReadTable<g_petPersonalityDB>,
    &ReadTable<g_resistancesDB>,
    &ReadTable<g_randPropPointsDB>,
    &ReadTable<g_scalingStatDistributionDB>,
    &ReadTable<g_scalingStatValuesDB>,
    &ReadTable<g_screenEffectDB>,
    &ReadTable<g_skillCostsDataDB>,
    &ReadTable<g_skillLineAbilityDB>,
    &ReadTable<g_skillLineCategoryDB>,
    &ReadTable<g_skillLineDB>,
    &ReadTable<g_skillRaceClassInfoDB>,
    &ReadTable<g_skillTiersDB>,
    &ReadTable<g_spellCastTimesDB>,
    &ReadTable<g_spellCategoryDB>,
    &ReadTable<g_spellChainEffectsDB>,
    &ReadTable<g_spellDB>,
    &ReadTable<g_spellDescriptionVariablesDB>,
    &ReadTable<g_spellDifficultyDB>,
    &ReadTable<g_spellDispelTypeDB>,
    &ReadTable<g_spellDurationDB>,
    &ReadTable<g_spellEffectCameraShakesDB>,
    &ReadTable<g_spellFocusObjectDB>,
    &ReadTable<g_spellIconDB>,
    &ReadTable<g_spellItemEnchantmentDB>,
    &ReadTable<g_spellItemEnchantmentConditionDB>,
    &ReadTable<g_spellMechanicDB>,
    &ReadTable<g_spellMissileDB>,
    &ReadTable<g_spellMissileMotionDB>,
    &ReadTable<g_spellRadiusDB>,
    &ReadTable<g_spellRangeDB>,
    &ReadTable<g_spellRuneCostDB>,
    &ReadTable<g_spellShapeshiftFormDB>,
    &ReadTable<g_spellVisualDB>,
    &ReadTable<g_spellVisualEffectNameDB>,
    &ReadTable<g_spellVisualKitDB>,
    &ReadTable<g_spellVisualKitAreaModelDB>,
    &ReadTable<g_spellVisualKitModelAttachDB>,
    &ReadTable<g_stableSlotPricesDB>,
    &ReadTable<g_summonPropertiesDB>,
    &ReadTable<g_talentDB>,
    &ReadTable<g_talentTabDB>,
    &ReadTable<g_taxiNodesDB>,
    &ReadTable<g_taxiPathDB>,
    &ReadTable<g_taxiPathNodeDB>,
    &ReadTable<g_totemCategoryDB>,
    &ReadTable<g_transportAnimationDB>,
    &ReadTable<g_transportPhysicsDB>,
    &ReadTable<g_transportRotationDB>,
    &ReadTable<g_unitBloodDB>,
    &ReadTable<g_unitBloodLevelsDB>,
    &ReadTable<g_vehicleDB>,
    &ReadTable<g_vehicleSeatDB>,
    &ReadTable<g_vehicleUIIndicatorDB>,
    &ReadTable<g_vehicleUIIndSeatDB>,
    &ReadTable<g_wmoAreaTableDB>,
    &ReadTable<g_weatherDB>,
    &ReadTable<g_worldMapAreaDB>,
    &ReadTable<g_worldMapTransformsDB>,
    &ReadTable<g_worldMapContinentDB>,
    &ReadTable<g_worldMapOverlayDB>,
    &ReadTable<g_worldSafeLocsDB>,
    &ReadOptional<g_startup_StringsDB>,
    &ReadOptional<g_videoHardwareDB>,
};

template <class... Rows>
static consteval size_t CountStock(Formats::RowTypes<Rows...>) {
    return (size_t{ Rows::FILES.stock != nullptr && !Rows::FILES.isWithheld } + ... + 0);
}

static_assert(CountStock(HeldRows()) + std::size(STOCK_TABLES) <= StockTables::MOST, "the extensions have no mark for some of the tables");

int32_t GetPhysicalDamageClassID() {
    STORM_ASSERT(s_physicalDamageClassID != 0xffffffff);

    return s_physicalDamageClassID;
}

uint32_t GetPhysicalDamageClassMask() {
    return 1 << s_physicalDamageClassID;
}

int32_t ClientDBGetUnarmedWeapon() {
    STORM_ASSERT(s_unarmedWeaponSubclass);

    return s_unarmedWeaponSubclass->m_subClassID;
}

static void LocateWeaponSubclass() {
    s_weaponClassRecPtr = nullptr;

    for (int32_t i = g_itemClassDB.GetNumRecords() - 1; i >= 0; i--) {
        const ItemClassRec* rec = g_itemClassDB.GetRecordByIndex(i);

        if (rec->m_flags & ITEM_CLASS_FLAG_WEAPON) {
#if defined(WOWDECOMP_ASSERTIONS)
            if (s_weaponClassRecPtr) {
                STORM_ASSERT(!"Error, only one entry in the ItemClass can be a weapon!");
            }
#endif
            s_weaponClassRecPtr = rec;
        }
    }

#if defined(WOWDECOMP_ASSERTIONS)
    if (!s_weaponClassRecPtr) {
        STORM_ASSERT(!"Error, at least one entry in the ItemClass has to be a weapon!");
    }
#endif
}

uint32_t ClientDBGetNumWeaponSubclasses() {
    return s_weaponSubclasses.Count();
}

int32_t GetMapResetTime(int32_t mapId, uint32_t difficulty) {
    MapDifficultyRec* entry = GetMapDifficultyEntryByMapIdAndDifficulty(mapId, difficulty, nullptr);

    if (entry) {
        return entry->m_raidDuration;
    }

    return 0;
}

void InitResistances() {
    uint32_t count = g_resistancesDB.GetNumRecords();
    s_physicalDamageClassID = -1;

    if (count != 7) {
        ConsolePrintf("Warning: The Resistances table has the wrong number of entries");

        if (count > 7) {
            count = 7;
        }
    }

    s_resistances.SetCount(count);

    for (int32_t i = 0; static_cast<uint32_t>(i) < count; i++) {
        const ResistancesRec* rec = g_resistancesDB.GetRecordByIndex(i);

        if (rec->m_flags & RESISTANCE_FLAG_PHYSICAL) {
            s_physicalDamageClassID = i;
        }

        s_resistances[i] = rec;
    }
}

void InitTerrainTypeFlags() {
    uint32_t count = g_table<TerrainTypeRec>.MaxId() + 1;
    s_terrainTypeSoundIDs.SetCount(count);

    for (uint32_t i = 0; i < count; i++) {
        s_terrainTypeSoundIDs[i] = 0;

        const TerrainTypeRec* rec = g_table<TerrainTypeRec>.Find(i);

        if (rec) {
            s_terrainTypeSoundIDs[i] = rec->m_SoundID;
        }
    }
}

std::span<const StockTable> StockTables::Held() {
    return s_stockTablesHeld.load(std::memory_order_acquire) ? std::span<const StockTable>(s_stockTables) : std::span<const StockTable>();
}

void ClientDBShutdown() {
    s_stockTablesHeld.store(false);
    s_resistances.Clear();
    s_terrainTypeSoundIDs.Clear();
}

static void InitWeaponSubclasses() {
    s_weaponSubclasses.SetCount(0);
    s_unarmedWeaponSubclass = nullptr;
    LocateWeaponSubclass();

    STORM_ASSERT(s_weaponClassRecPtr);
    ITEM_CLASS weaponClass = s_weaponClassRecPtr->m_classID;
    int32_t count = 0;

    for (int32_t i = g_itemSubClassDB.GetNumRecords() - 1; i >= 0; i--) {
        const ItemSubClassRec* rec = g_itemSubClassDB.GetRecordByIndex(i);

        if (rec->m_subClassID < 0 || rec->m_subClassID == INT32_MAX) {
            continue;
        }

        if (rec->m_classID == weaponClass && count <= rec->m_subClassID + 1) {
            count = rec->m_subClassID + 1;
        }
    }

    s_weaponSubclasses.SetCount(count);

    for (int32_t i = g_itemSubClassDB.GetNumRecords() - 1; i >= 0; i--) {
        const ItemSubClassRec* rec = g_itemSubClassDB.GetRecordByIndex(i);

        if (rec->m_classID == weaponClass) {
            if (static_cast<uint32_t>(rec->m_subClassID) >= s_weaponSubclasses.Count()) {
                continue;
            }

            s_weaponSubclasses[rec->m_subClassID] = rec;

            if (rec->m_flags & ITEM_SUBCLASS_FLAG_UNARMED) {
#if defined(WOWDECOMP_ASSERTIONS)
                if (s_unarmedWeaponSubclass) {
                    STORM_ASSERT(!"Error, only one weapon subclass can be unarmed!");
                }
#endif
                s_unarmedWeaponSubclass = rec;
            }
        }
    }

#if defined(WOWDECOMP_ASSERTIONS)
    if (!s_unarmedWeaponSubclass) {
        STORM_ASSERT(!"Error, there has to be one weapon subclass that's marked as unarmed!");
    }

    for (uint32_t i = s_weaponSubclasses.Count(); i > 0; --i) {
        if (!s_weaponSubclasses[i - 1]) {
            STORM_ASSERT(!"Error, weapon subclasses in the ItemSubClass table have to be contiguous!");
        }
    }
#endif
}

void ClientDBInitialize() {
    s_stockTablesHeld.store(false, std::memory_order_release);
    s_stockTables = Tables::ReadAll(STOCK_TABLES);
    CreatureLooks::Load();
    Animations::Load();
    AnimationReplacements::Load();
    GameTablesInitialize();
    InitResistances();
    InitTerrainTypeFlags();
    InitWeaponSubclasses();
    SDBItemSubclassInitialize();
    InitLights(true);

    for (StockTable& table : s_stockTables) {
        table.newer = Tables::TookNewer(table.name);
    }

    s_stockTablesHeld.store(true, std::memory_order_release);
}

DB_LOCALE_INDEX LocaleNameToIndex(const char* locale) {
    for (int32_t i = 0; i < NUM_DB_LOCALES; i++) {
        if (!SStrCmpI(locale, g_localeNames[i], 4)) {
            return static_cast<DB_LOCALE_INDEX>(i);
        }
    }

    return DB_LOCALE_enUS;
}

const char* ClientDBStringLookup(STRINGLOOKUP lookup) {
    STORM_ASSERT(lookup < NUM_STRINGLOOKUPS);

    const StringLookupsRec* rec = g_table<StringLookupsRec>.Find(lookup);
    return rec ? rec->m_String : nullptr;
}

MapDifficultyRec* GetMapDifficultyEntryByMapIdAndDifficulty(int32_t mapId, uint32_t difficulty, int32_t* index) {
    for (int32_t i = 0; i < g_mapDifficultyDB.GetNumRecords(); i++) {
        MapDifficultyRec* rec = g_mapDifficultyDB.GetRecordByIndex(i);

        if (rec->m_mapID != mapId) {
            continue;
        }

        for (int32_t j = i; j < g_mapDifficultyDB.GetNumRecords(); j++) {
            MapDifficultyRec* entry = g_mapDifficultyDB.GetRecordByIndex(j);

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
    MapDifficultyRec* entry = GetMapDifficultyEntryByMapIdAndDifficulty(map->m_ID, difficulty, nullptr);

    if (!entry || !entry->m_maxPlayers) {
        return map->m_maxPlayers;
    }

    return entry->m_maxPlayers;
}
