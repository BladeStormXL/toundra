#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include "engine/formats/tables/Table.h"

/**
 * The tables of the client, from the 3.3.5 files (.dbc) and the newer ones (.db2). A table is named by the type of its rows.
 *
 * To ask, include this file and the one of the row type:
 *
 *     const SpellIconRec* icon = g_table<SpellIconRec>.Find(id);             // null: no file has this number
 *     for (const SpellIconRec& icon : g_table<SpellIconRec>.Rows()) { }      // every row
 *     const SpellIconRec* icon = g_table<SpellIconRec>.At(place);            // by place, 0 to Size() - 1; null outside
 *
 * A row is read only and is as one file has it, never made of both. Find gives the row of the newer file when it has the
 * number, else that of the 3.3.5 file. FindStock and FindNewer ask one kind of file, StockRows and NewerRows go over it.
 * The class is Formats::Table (engine/formats/tables/Table.h).
 *
 * A table whose FILES say takesGiven also takes rows from an extension, whole ones that stand in the place of those of the 3.3.5
 * file (Table::TakeGiven). They are given right after Load, before anything asks.
 *
 * To add a table:
 *
 *  1. Write its row type, in game/data/records or game/data/db2: the members, the files in one line, and the columns of each
 *     file, StockColumns for a .dbc and NewerColumns for a .db2 (StockRows.h and NewerRows.h say how). A table may have both.
 *
 *         static constexpr Formats::TableFiles FILES = { .stock = "SpellIcon" };
 *
 *  2. Add its name to HeldRows below, and its file to TableRows.h. Nothing else: it is read with the others.
 *
 * The client does not start without the 3.3.5 file of a table, unless FILES says isOptional. Startup_Strings and VideoHardware
 * say it and are needed all the same: the client asks for them with ReadEarly, which ends it without them. A newer file is
 * always optional: one that is absent, damaged or of another layout leaves the 3.3.5 rows. The other marks of FILES are in
 * TableFiles.h.
 *
 * Threads and life: Tables::Load fills the tables once, when the client starts; before it they are empty, but for those of
 * ReadEarly. After it nothing writes to a row, so any thread asks without a lock, and a pointer to a row holds until the
 * program ends. Only the functions Load calls, on the main thread, may work a row out (FinishStock, FinishNewer).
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
    class BankBagSlotPricesRec,
    class BannedAddOnsRec,
    class BarberShopStyleRec,
    class BattlemasterListRec,
    struct BeamEffectRow,
    struct CameraEffectEntryRow,
    struct CameraEffectRow,
    class CameraShakesRec,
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
    struct DissolveEffectRow,
    class DungeonEncounterRec,
    class DungeonMapChunkRec,
    class DungeonMapRec,
    class DurabilityCostsRec,
    class DurabilityQualityRec,
    struct EdgeGlowEffectRow,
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
    class GemPropertiesRec,
    class GlyphPropertiesRec,
    class GlyphSlotRec,
    struct GroundEffectDoodadRow,
    struct GroundEffectTextureRow,
    struct HelmetGeosetRow,
    class HelmetGeosetVisDataRec,
    class HolidayDescriptionsRec,
    class HolidayNamesRec,
    class HolidaysRec,
    struct ItemAppearanceRow,
    class ItemBagFamilyRec,
    struct ItemBodyTextureRow,
    class ItemClassRec,
    class ItemCondExtCostsRec,
    class ItemDisplayInfoRec,
    struct ItemDisplayRow,
    class ItemExtendedCostRec,
    class ItemGroupSoundsRec,
    class ItemLimitCategoryRec,
    struct ItemModelTextureRow,
    struct ItemModelWearerRow,
    struct ItemModifiedAppearanceRow,
    class ItemPetFoodRec,
    class ItemPurchaseGroupRec,
    struct ItemRaceRow,
    class ItemRandomPropertiesRec,
    class ItemRandomSuffixRec,
    class ItemRec,
    class ItemSetRec,
    class ItemSubClassMaskRec,
    class ItemSubClassRec,
    struct ItemTextureWearerRow,
    class ItemVisualEffectsRec,
    class ItemVisualsRec,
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
    class LockRec,
    class LockTypeRec,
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
    class OverrideSpellDataRec,
    class PackageRec,
    class PageTextMaterialRec,
    class PaperDollItemFrameRec,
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
    class RandPropPointsRec,
    class ResistancesRec,
    class ScalingStatDistributionRec,
    class ScalingStatValuesRec,
    class ScreenEffectRec,
    class ServerMessagesRec,
    struct ShadowyEffectRow,
    class SheatheSoundLookupsRec,
    class SkillCostsDataRec,
    class SkillLineAbilityRec,
    class SkillLineCategoryRec,
    class SkillLineRec,
    class SkillRaceClassInfoRec,
    class SkillTiersRec,
    class SoundAmbienceRec,
    class SoundEmittersRec,
    class SoundEntriesAdvancedRec,
    class SoundEntriesRec,
    class SoundFilterElemRec,
    class SoundFilterRec,
    struct SoundKitAdvancedRow,
    struct SoundKitEntryRow,
    struct SoundKitRow,
    class SoundProviderPreferencesRec,
    class SoundSamplePreferencesRec,
    class SoundWaterTypeRec,
    class SpamMessagesRec,
    class SpellCastTimesRec,
    class SpellCategoryRec,
    struct SpellChainRow,
    class SpellDescriptionVariablesRec,
    class SpellDifficultyRec,
    class SpellDispelTypeRec,
    class SpellDurationRec,
    class SpellEffectCameraShakesRec,
    class SpellFocusObjectRec,
    class SpellIconRec,
    class SpellItemEnchantmentConditionRec,
    class SpellItemEnchantmentRec,
    class SpellMechanicRec,
    class SpellMissileMotionRec,
    class SpellMissileRec,
    struct SpellProceduralEffectRow,
    class SpellRadiusRec,
    class SpellRangeRec,
    class SpellRec,
    class SpellRuneCostRec,
    class SpellShapeshiftFormRec,
    struct SpellVisualAnimRow,
    class SpellVisualEffectNameRec,
    struct SpellVisualEffectNameRow,
    struct SpellVisualEventRow,
    class SpellVisualKitAreaModelRec,
    struct SpellVisualKitAreaModelRow,
    struct SpellVisualKitEffectRow,
    class SpellVisualKitModelAttachRec,
    struct SpellVisualKitModelAttachRow,
    class SpellVisualKitRec,
    struct SpellVisualKitRow,
    struct SpellVisualMissileRow,
    class SpellVisualRec,
    struct SpellVisualRow,
    class StableSlotPricesRec,
    class Startup_StringsRec,
    class StationeryRec,
    class StringLookupsRec,
    class SummonPropertiesRec,
    class TalentRec,
    class TalentTabRec,
    class TaxiNodesRec,
    class TaxiPathNodeRec,
    class TaxiPathRec,
    class TeamContributionPointsRec,
    class TerrainTypeRec,
    class TerrainTypeSoundsRec,
    struct TextureBlendSetRow,
    struct TextureFileRow,
    class TotemCategoryRec,
    struct TransformMatrixRow,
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
    class VideoHardwareRec,
    class VocalUISoundsRec,
    class WMOAreaTableRec,
    class WeaponImpactSoundsRec,
    class WeaponSwingSounds2Rec,
    struct WeaponTrailModelRow,
    struct WeaponTrailParamRow,
    struct WeaponTrailRow,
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
    struct ZoneLightPointRow,
    struct ZoneLightRow,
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

namespace Tables {

/**
 * Reads the files of HeldRows from the open archives, on several threads, then works out what the client asks of several rows
 * at once. Once in the life of the program: some rows are worked on after they are read, the places of the 3.3.5 lights among
 * them, and a second call would do that to them again.
 *
 * A 3.3.5 file the client needs and that cannot be read ends it. One it can do without gets a line in the console, and so does
 * a newer file that is damaged, has another layout than its row type, or holds rows the client has no key for.
 */
void Load();

/// The extensions are given no table from here on. The rows stay.
void Close();

/// Whether Load was called: the files it reads are settled.
bool HasBegun();

/**
 * Whether Load reads the newer files of this name, as it does unless it is told not to; with false they count as absent. The name
 * is without folder and ending, in any case. False when no table has such a file, and once Load was called. Main thread.
 */
bool UseNewer(std::string_view name, bool isUsed);
/// Before Load, all of them are read again.
void UseEveryNewer();

/**
 * Reads one table before the others, on the main thread, for who needs its rows before Load: the client ends when its 3.3.5
 * file cannot be read, optional or not. Tables.cpp lists the row types it is made for.
 */
template <class Row>
void ReadEarly();

/// Reads a file of the open archives whole. False, with the reason, when there is none.
bool ReadFile(const char* name, std::vector<std::byte>& bytes, Formats::ReadReport& fault);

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

/// The column of the language of the client in a localised text of a 3.3.5 file.
uint32_t StockLanguage();

} // namespace Tables
