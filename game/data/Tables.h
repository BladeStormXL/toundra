#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "engine/formats/tables/Table.h"

/**
 * The tables of the client, each named by the type of its rows:
 *
 *     const GameTablesRec* row = g_table<GameTablesRec>.Find(id);
 *
 * Find answers with the row of the newer file (.db2) when there is one, else with that of the 3.3.5 file (.dbc). Each is as its
 * file has it: FindStock and FindNewer ask one file.
 *
 * Who asks includes this file and the one of the row type. A new table is its row type, its name in HeldRows and its file in
 * TableRows.h. The rows are read when the client starts and stay where they are until it ends: a row pointer holds for the
 * session, on any thread.
 */
using HeldRows = Formats::RowTypes<
    class AchievementRec,
    class Achievement_CategoryRec,
    class Achievement_CriteriaRec,
    struct AnimKitBonesRow,
    struct AnimKitSegmentRow,
    struct AnimReplacementRow,
    struct AnimReplacementSetRow,
    struct AnimationRow,
    class AreaGroupRec,
    class AreaPOIRec,
    class AreaTableRec,
    class AreaTriggerRec,
    class AttackAnimKitsRec,
    class AttackAnimTypesRec,
    class AuctionHouseRec,
    class BannedAddOnsRec,
    class BarberShopStyleRec,
    class BattlemasterListRec,
    struct CameraEffectEntryRow,
    struct CameraEffectRow,
    class Cfg_CategoriesRec,
    class Cfg_ConfigsRec,
    class CharBaseInfoRec,
    class CharHairGeosetsRec,
    class CharSectionsRec,
    class CharStartOutfitRec,
    class CharTitlesRec,
    struct CharacterBodyRow,
    struct CharacterBoneSetRow,
    struct CharacterChoiceRow,
    struct CharacterConversionRow,
    struct CharacterElementRow,
    class CharacterFacialHairStylesRec,
    struct CharacterGeosetRow,
    struct CharacterItemGeosetRow,
    struct CharacterLayerRow,
    struct CharacterLayoutRow,
    struct CharacterMaterialRow,
    struct CharacterModelRow,
    struct CharacterOptionRow,
    struct CharacterRaceModelRow,
    struct CharacterRectangleRow,
    struct CharacterRequiredChoiceRow,
    struct CharacterRequirementRow,
    struct CharacterSkinnedModelRow,
    class ChatChannelsRec,
    class ChatProfanityRec,
    class ChrClassesRec,
    class ChrRacesRec,
    class CinematicCameraRec,
    class CinematicSequencesRec,
    struct CreatureChoiceRow,
    struct CreatureDisplayGeosetRow,
    struct CreatureDisplayRow,
    struct CreatureExtraRow,
    class CreatureFamilyRec,
    struct CreatureItemRow,
    struct CreatureModelRow,
    class CreatureMovementInfoRec,
    class CreatureSoundDataRec,
    class CreatureSpellDataRec,
    class CreatureTypeRec,
    class CurrencyCategoryRec,
    class CurrencyTypesRec,
    struct CurvePointRow,
    struct CurveRow,
    class DanceMovesRec,
    class DeathThudLookupsRec,
    class DeclinedWordCasesRec,
    class DeclinedWordRec,
    class DestructibleModelDataRec,
    class DungeonEncounterRec,
    class DungeonMapChunkRec,
    class DungeonMapRec,
    struct EmoteRow,
    class EmotesTextDataRec,
    class EmotesTextRec,
    class EmotesTextSoundRec,
    class EnvironmentalDamageRec,
    class ExhaustionRec,
    class FactionGroupRec,
    class FactionRec,
    class FactionTemplateRec,
    class FileDataRec,
    class FootprintTexturesRec,
    class FootstepTerrainLookupRec,
    class GMSurveyAnswersRec,
    class GMSurveyCurrentSurveyRec,
    class GMSurveyQuestionsRec,
    class GMSurveySurveysRec,
    class GMTicketCategoryRec,
    class GameObjectArtKitRec,
    class GameObjectDisplayInfoRec,
    class GameTablesRec,
    class GameTipsRec,
    struct GroundEffectDoodadRow,
    struct GroundEffectTextureRow,
    struct HelmetGeosetRow,
    class HelmetGeosetVisDataRec,
    class HolidayDescriptionsRec,
    class HolidayNamesRec,
    class HolidaysRec,
    struct ItemAppearanceRow,
    struct ItemBodyTextureRow,
    struct ItemDisplayRow,
    class ItemGroupSoundsRec,
    struct ItemModelTextureRow,
    struct ItemModelWearerRow,
    struct ItemModifiedAppearanceRow,
    struct ItemRaceRow,
    struct ItemTextureWearerRow,
    class LanguageWordsRec,
    class LanguagesRec,
    class LfgDungeonExpansionRec,
    class LfgDungeonGroupRec,
    class LfgDungeonsRec,
    struct LightDataRow,
    class LightFloatBandRec,
    class LightIntBandRec,
    struct LightParamsLightShaftRow,
    struct LightParamsRow,
    struct LightRow,
    struct LightShaftRow,
    struct LightSkyboxRow,
    struct LiquidMaterialRow,
    struct LiquidObjectRow,
    struct LiquidTypeRow,
    class LoadingScreenTaxiSplinesRec,
    class LoadingScreensRec,
    class MailTemplateRec,
    class MapDifficultyRec,
    class MapRec,
    class MaterialRec,
    struct MissileMotionRow,
    struct ModelFileRow,
    class MovieFileDataRec,
    class MovieRec,
    class MovieVariationRec,
    class NPCSoundsRec,
    class NameGenRec,
    class NamesProfanityRec,
    class NamesReservedRec,
    class ObjectEffectGroupRec,
    class ObjectEffectModifierRec,
    class ObjectEffectPackageElemRec,
    class ObjectEffectPackageRec,
    class ObjectEffectRec,
    class PackageRec,
    class PageTextMaterialRec,
    class ParticleColorRec,
    class PetPersonalityRec,
    struct PlacedObjectDisplayRow,
    struct PlacedObjectRow,
    struct PositionerEntryRow,
    struct PositionerRow,
    struct PositionerStateRow,
    class PowerDisplayRec,
    class PvpDifficultyRec,
    class QuestFactionRewardRec,
    class QuestInfoRec,
    class QuestSortRec,
    class QuestXPRec,
    class ScreenEffectRec,
    class ServerMessagesRec,
    class SheatheSoundLookupsRec,
    class SoundAmbienceRec,
    class SoundEmittersRec,
    class SoundEntriesAdvancedRec,
    class SoundEntriesRec,
    class SoundFilterElemRec,
    class SoundFilterRec,
    struct SoundKitEntryRow,
    struct SoundKitRow,
    class SoundProviderPreferencesRec,
    class SoundSamplePreferencesRec,
    class SoundWaterTypeRec,
    class SpamMessagesRec,
    struct SpellProceduralEffectRow,
    struct SpellVisualAnimRow,
    struct SpellVisualEffectNameRow,
    struct SpellVisualEventRow,
    struct SpellVisualKitEffectRow,
    struct SpellVisualKitModelAttachRow,
    struct SpellVisualKitRow,
    struct SpellVisualMissileRow,
    struct SpellVisualRow,
    class StableSlotPricesRec,
    class StationeryRec,
    class StringLookupsRec,
    class TaxiNodesRec,
    class TaxiPathNodeRec,
    class TaxiPathRec,
    class TeamContributionPointsRec,
    class TerrainTypeRec,
    class TerrainTypeSoundsRec,
    struct TextureFileRow,
    class TransportAnimationRec,
    class TransportPhysicsRec,
    class TransportRotationRec,
    class UISoundLookupsRec,
    class UnitBloodLevelsRec,
    class UnitBloodRec,
    class VehicleRec,
    class VehicleSeatRec,
    class VehicleUIIndSeatRec,
    class VehicleUIIndicatorRec,
    class VocalUISoundsRec,
    class WMOAreaTableRec,
    class WeaponImpactSoundsRec,
    class WeaponSwingSounds2Rec,
    class WeatherRec,
    class WorldChunkSoundsRec,
    class WorldMapAreaRec,
    class WorldMapContinentRec,
    class WorldMapOverlayRec,
    class WorldMapTransformsRec,
    class WorldSafeLocsRec,
    class WorldStateUIRec,
    class WorldStateZoneSoundsRec,
    class ZoneIntroMusicTableRec,
    class ZoneMusicRec,
    class gtBarberShopCostBaseRec,
    class gtChanceToMeleeCritBaseRec,
    class gtChanceToMeleeCritRec,
    class gtChanceToSpellCritBaseRec,
    class gtChanceToSpellCritRec,
    class gtCombatRatingsRec,
    class gtNPCManaCostScalerRec,
    class gtOCTClassCombatRatingScalarRec,
    class gtOCTRegenHPRec,
    class gtOCTRegenMPRec,
    class gtRegenHPPerSptRec,
    class gtRegenMPPerSptRec>;

/// A row type that is not in HeldRows has no table: this does not compile for it.
template <class Row>
    requires HeldRows::HAS<Row>
inline Formats::Table<Row> g_table;

struct StockTable;
struct TableReading;

namespace Tables {

/**
 * Reads the files of HeldRows from the open archives, and with them the tables `others` read, on several threads. Once: the
 * rows somebody holds are not read again.
 *
 * A 3.3.5 file the client needs and that cannot be read ends it; one it can do without gets a line in the console, and so does
 * a newer file that is damaged, has another layout than its row type, or holds rows the client has no key for. Returns the
 * 3.3.5 tables that were read, for who does not know the types of their rows.
 */
std::vector<StockTable> ReadAll(std::span<void (*const)(TableReading& reading)> others);

/// Whether a table of HeldRows has rows of a newer file of this name, "ChrRaces", in any case.
bool TookNewer(std::string_view name);

/// A file of the archives, whole.
struct NewerFile {
    std::string name;
    std::vector<std::byte> bytes;
};

/**
 * The newer files of a name the open archives hold, in the order they are read: that of the language of the client, then the
 * one without a language. Each is looked for in DB2FilesClient, then in DBFilesClient.
 */
std::vector<NewerFile> ReadNewerFiles(const char* name);

/// The four letters of the language of the client, or an empty text when it has none yet.
std::string Language();

} // namespace Tables
