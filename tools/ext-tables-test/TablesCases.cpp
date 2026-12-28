// --tables: what every table of the client answers over a Data folder of the game, one line for each. Two programs whose
// lines are the same read the same rows and find the same ones. Two sums tell a value by its column in the file: a row type
// that keeps it elsewhere has the same. As the place to read comes from the list that filled the row, they do not see two
// members swapped in that list; the last sum does: it tells each value by the bytes that keep it.
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <concepts>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "engine/formats/tables/StockPlaces.h"
#include "game/app/Client.h"
#include "game/app/Hardware.h"
#include "game/data/TableRows.h"
#include "game/data/Tables.h"
#include "game/data/db2/ClientTables.h"
#include "game/data/dbc/DBClient.h"
#include "game/data/dbc/StockTables.h"
#include "tools/ext-tables-test/Checks.h"

namespace {

/// A sum of numbers and texts that depends on their order.
class Sum {
    public:
    void Add(uint32_t number) { this->Take(std::as_bytes(std::span(&number, 1))); }
    void Add(const char* text) {
        const std::string_view told = text ? text : "no text";
        this->Add(static_cast<uint32_t>(told.size()));
        this->Take(std::as_bytes(std::span(told)));
    }
    uint64_t Value() const { return this->m_value; }

    private:
    void Take(std::span<const std::byte> bytes) {
        for (const std::byte one : bytes) {
            this->m_value = (this->m_value ^ static_cast<uint64_t>(one)) * 1099511628211u;
        }
    }

    uint64_t m_value = 14695981039346656037u;
};

/// A value of a row: what it is told by, its column in the file or its own place, and where the row keeps it.
struct Place {
    uint32_t column;
    Formats::StockPlace at;
};

template <class Row>
concept HasFieldList = requires { { Row::Columns() } -> std::convertible_to<std::span<const Formats::RowColumn>>; };
template <class Row>
concept HasStockFieldList = requires { { Row::StockColumns() } -> std::convertible_to<std::span<const Formats::RowColumn>>; };

/// The members the newer file of a row type fills.
template <class Row>
std::span<const Formats::RowColumn> NewerColumnsOf() {
    if constexpr (Formats::NewerRow<Row>) {
        return Row::NewerColumns();
    } else if constexpr (HasFieldList<Row>) {
        return Row::Columns();
    } else {
        return {};
    }
}

/// The number the column of a newer file is told by, above those of the 3.3.5 file.
constexpr uint32_t NEWER_COLUMNS = 0x10000;

void AddPlaces(std::span<const Formats::RowColumn> members, uint32_t first, std::vector<Place>& places) {
    for (const Formats::RowColumn& member : members) {
        const bool isText = member.kind == Formats::ColumnKind::Text;

        for (uint32_t element = 0; element < member.elements; element++) {
            const size_t offset = member.offset + element * (isText ? sizeof(const char*) : sizeof(uint32_t));
            places.push_back({ first + member.field + element, { static_cast<uint32_t>(offset), isText ? Formats::StockPlace::Kind::Text : Formats::StockPlace::Kind::Word } });
        }
    }
}

/// Every value the files of a row type fill, those of the 3.3.5 file first, in the order of its columns.
template <class Row>
std::vector<Place> PlacesOf() {
    std::vector<Place> places;

    if constexpr (HasStockFieldList<Row>) {
        AddPlaces(Row::StockColumns(), 0, places);
        std::ranges::sort(places, {}, &Place::column);
    } else if constexpr (Formats::StockRow<Row>) {
        for (const Formats::StockPlace& place : Formats::StockPlaces<Row>()) {
            // The columns of a localised text lead to one text.
            if (places.empty() || places.back().at.offset != place.offset) {
                places.push_back({ static_cast<uint32_t>(places.size()), place });
            }
        }
    }

    AddPlaces(NewerColumnsOf<Row>(), NEWER_COLUMNS, places);
    return places;
}

/// Whether each byte of a row belongs to a member, and not to the room between two.
template <class Row>
std::array<bool, sizeof(Row)> MembersOf() {
    std::array<std::byte, sizeof(Row)> bytes;
    bytes.fill(std::byte{ 0xFF });
    Row row = std::bit_cast<Row>(bytes);
    __builtin_clear_padding(&row);
    bytes = std::bit_cast<decltype(bytes)>(row);
    std::array<bool, sizeof(Row)> members;
    std::ranges::transform(bytes, members.begin(), [](std::byte one) { return one != std::byte{ 0 }; });
    return members;
}

/// The same values told by where the row keeps them, in that order, and with them every byte of a member no list fills.
std::vector<Place> ByOffset(std::vector<Place> places, std::span<const bool> members) {
    std::vector<bool> isTold(members.size());

    for (Place& place : places) {
        place.column = place.at.offset;
        const size_t size = place.at.kind == Formats::StockPlace::Kind::Text ? sizeof(const char*) : place.at.kind == Formats::StockPlace::Kind::Byte ? 1 : sizeof(uint32_t);
        std::fill_n(isTold.begin() + place.at.offset, size, true);
    }

    for (uint32_t byte = 0; byte < members.size(); byte++) {
        if (members[byte] && !isTold[byte]) {
            places.push_back({ byte, { byte, Formats::StockPlace::Kind::Byte } });
        }
    }

    std::ranges::stable_sort(places, {}, &Place::column);
    // A member both files fill is told once.
    places.erase(std::ranges::unique(places, {}, &Place::column).begin(), places.end());
    return places;
}

/// A row as its bytes; the checks of 300 types of rows are then made once.
using Bytes = const std::byte*;

template <class Row>
Bytes BytesOf(const Row& row) {
    return std::as_bytes(std::span(&row, 1)).data();
}

template <class Value>
Value Kept(Bytes row, uint32_t offset) {
    Value value;
    memcpy(&value, row + offset, sizeof(value));
    return value;
}

void Add(Sum& sum, Bytes row, const std::vector<Place>& places) {
    for (const auto& [column, at] : places) {
        sum.Add(column);

        switch (at.kind) {
            case Formats::StockPlace::Kind::Text: sum.Add(Kept<const char*>(row, at.offset)); break;
            case Formats::StockPlace::Kind::Byte: sum.Add(uint32_t{ Kept<uint8_t>(row, at.offset) }); break;
            case Formats::StockPlace::Kind::Word: sum.Add(Kept<uint32_t>(row, at.offset)); break;
        }
    }
}

/// The number a row is found by; -1 for the one row type that does not keep it.
template <class Row>
int32_t IdOf(const Row& row) {
    if constexpr (Formats::StockRow<Row>) {
        return Formats::StockIdOf(row);
    } else {
        for (const Formats::RowColumn& member : NewerColumnsOf<Row>()) {
            if (member.field == Formats::COLUMN_ID) {
                return Kept<int32_t>(BytesOf(row), static_cast<uint32_t>(member.offset));
            }
        }

        return -1;
    }
}

/// What a table answers, whatever its type.
struct Answers {
    std::string name; ///< of the file, with the endings it may have
    std::vector<Place> places;   ///< by column
    std::vector<Place> byOffset;
    std::vector<Bytes> rows;     ///< by place
    size_t stock = 0, newer = 0; ///< how many rows each kind of file has
    std::vector<int32_t> ids; ///< of the rows of both
    int32_t mostId = -1;
    /// The row of a number, then the one of each kind of file; null without one.
    std::function<std::array<Bytes, 3>(int32_t id)> find;

    template <class Row>
    void Describe() {
        this->places = PlacesOf<Row>();
        this->byOffset = ByOffset(this->places, MembersOf<Row>());
    }

    template <class Row>
    void Count(const Row& row, bool isStock) {
        (isStock ? this->stock : this->newer)++;
        this->ids.push_back(IdOf(row));
    }
};

template <class Row>
std::array<Bytes, 3> Found(const Row* row, const Row* stock, const Row* newer) {
    const auto bytes = [](const Row* one) { return one ? BytesOf(*one) : nullptr; };
    return { bytes(row), bytes(stock), bytes(newer) };
}

std::string Line(const Answers& table) {
    Sum rows, found, kept;

    for (const Bytes row : table.rows) {
        Add(rows, row, table.places);
    }

    std::vector<int32_t> ids = table.ids;
    std::ranges::sort(ids);
    ids.erase(std::ranges::unique(ids).begin(), ids.end());

    // One past each end.
    if (!ids.empty()) {
        ids.insert(ids.begin(), static_cast<int32_t>(static_cast<uint32_t>(ids.front()) - 1));
        ids.push_back(static_cast<int32_t>(static_cast<uint32_t>(ids.back()) + 1));
    }

    for (const int32_t id : ids) {
        found.Add(static_cast<uint32_t>(id));

        for (const Bytes row : table.find(id)) {
            found.Add(uint32_t{ row != nullptr });

            if (row) {
                Add(found, row, table.places);
                Add(kept, row, table.byOffset);
            }
        }
    }

    char text[288];
    snprintf(text, sizeof(text), "%-40s stock %6zu newer %7zu rows %7zu most %10d sum %016llx found %016llx kept %016llx", table.name.c_str(), table.stock, table.newer, table.rows.size(), table.mostId, static_cast<unsigned long long>(rows.Value()), static_cast<unsigned long long>(found.Value()), static_cast<unsigned long long>(kept.Value()));
    return text;
}

template <class Row>
std::string Tell(const RecordTable<Row>& table) {
    Answers answers;
    answers.name = std::string_view(Row::STOCK_FILE).substr(strlen("DBFilesClient\\"));
    answers.Describe<Row>();
    answers.mostId = table.GetMaxID();
    answers.find = [&](int32_t id) { return Found<Row>(table.GetRecord(id), table.GetRecord(id), nullptr); };

    for (int32_t place = 0; place < table.GetNumRecords(); place++) {
        answers.rows.push_back(BytesOf(*table.GetRecordByIndex(place)));
    }

    for (const Row& row : table.Rows()) {
        answers.Count(row, true);
    }

    return Line(answers);
}

template <class Row>
std::string Tell(const Formats::Table<Row>& table) {
    using enum Formats::SourceKind;
    Answers answers;
    answers.name = std::string(Row::LAYOUT.name) + (Formats::ReadsStock<Row> ? ".dbc.db2" : ".db2");
    answers.Describe<Row>();
    answers.find = [&](int32_t id) { return Found<Row>(table.Find(id), table.FindOf(Stock, id), table.FindOf(Modern, id)); };

    for (const auto& rows : { table.Rows(), table.Shadowed() }) {
        for (const Row& row : rows) {
            answers.Count(row, table.KindOf(row) == Stock);
            answers.mostId = std::max({ answers.mostId, 0, IdOf(row) });
        }
    }

    for (const Row& row : table.Rows()) {
        answers.rows.push_back(BytesOf(row));
    }

    return Line(answers);
}

template <class Row>
std::string Tell(const Formats::RowTable<Row>& table) {
    static constexpr Formats::TableFiles FILES = Row::FILES;
    Answers answers;
    answers.name = std::string(FILES.stock ? FILES.stock : FILES.newer) + (FILES.stock ? ".dbc" : "") + (FILES.newer ? ".db2" : "");
    answers.Describe<Row>();
    answers.mostId = table.MaxId();
    answers.find = [&](int32_t id) { return Found<Row>(table.Find(id), table.FindStock(id), table.FindNewer(id)); };

    for (int32_t place = 0; place < table.Size(); place++) {
        answers.rows.push_back(BytesOf(*table.At(place)));
    }

    // The same rows one after another.
    size_t place = 0;

    for (const Row& row : table.Rows()) {
        CHECK(place < answers.rows.size() && answers.rows[place++] == BytesOf(row));
    }

    for (const Row& row : table.StockRows()) {
        answers.Count(row, true);
    }

    for (const Row& row : table.NewerRows()) {
        answers.Count(row, false);
    }

    return Line(answers);
}

template <class... Rows>
void TellHeld(std::vector<std::string>& lines, Formats::RowTypes<Rows...>) {
    (lines.push_back(Tell(g_table<Rows>)), ...);
}

template <class... Tables>
void TellAll(std::vector<std::string>& lines, const Tables&... tables) {
    (lines.push_back(Tell(tables)), ...);
}

std::vector<std::string> LinesOfAll() {
    std::vector<std::string> lines;
    TellHeld(lines, HeldRows());
    TellAll(
        lines,
        g_achievementDB, g_achievement_CategoryDB, g_achievement_CriteriaDB, g_areaGroupDB, g_areaPOIDB, g_areaTableDB, g_areaTriggerDB,
        g_attackAnimKitsDB, g_attackAnimTypesDB, g_auctionHouseDB, g_bankBagSlotPricesDB, g_bannedAddOnsDB, g_barberShopStyleDB,
        g_battlemasterListDB, g_cameraShakesDB, g_cfg_CategoriesDB, g_cfg_ConfigsDB, g_characterFacialHairStylesDB, g_charBaseInfoDB,
        g_charHairGeosetsDB, g_charSectionsDB, g_charStartOutfitDB, g_charTitlesDB, g_chatChannelsDB, g_chatProfanityDB, g_chrClassesDB,
        g_chrRacesDB, g_cinematicCameraDB, g_cinematicSequencesDB, g_creatureDisplayInfoDB, g_creatureDisplayInfoExtraDB,
        g_creatureFamilyDB, g_creatureModelDataDB, g_creatureMovementInfoDB, g_creatureSoundDataDB, g_creatureSpellDataDB, g_creatureTypeDB,
        g_currencyCategoryDB, g_currencyTypesDB, g_danceMovesDB, g_deathThudLookupsDB, g_declinedWordCasesDB, g_declinedWordDB,
        g_destructibleModelDataDB, g_dungeonEncounterDB, g_dungeonMapChunkDB, g_dungeonMapDB, g_durabilityCostsDB, g_durabilityQualityDB,
        g_emotesTextDataDB, g_emotesTextDB, g_emotesTextSoundDB, g_environmentalDamageDB, g_exhaustionDB, g_factionDB, g_factionGroupDB,
        g_factionTemplateDB, g_fileDataDB, g_footprintTexturesDB, g_footstepTerrainLookupDB, g_gameObjectArtKitDB,
        g_gameObjectDisplayInfoDB, g_gameTipsDB, g_gemPropertiesDB, g_glyphPropertiesDB, g_glyphSlotDB, g_gmSurveyAnswersDB,
        g_gmSurveyCurrentSurveyDB, g_gmSurveyQuestionsDB, g_gmSurveySurveysDB, g_gmTicketCategoryDB, g_groundEffectDoodadDB,
        g_groundEffectTextureDB,
        g_helmetGeosetVisDataDB, g_holidayDescriptionsDB, g_holidayNamesDB, g_holidaysDB, g_itemBagFamilyDB, g_itemClassDB,
        g_itemCondExtCostsDB, g_itemDB, g_itemDisplayInfoDB, g_itemExtendedCostDB, g_itemGroupSoundsDB, g_itemLimitCategoryDB,
        g_itemPetFoodDB, g_itemPurchaseGroupDB, g_itemRandomPropertiesDB, g_itemRandomSuffixDB, g_itemSetDB, g_itemSubClassDB,
        g_itemSubClassMaskDB, g_itemVisualEffectsDB, g_itemVisualsDB, g_languagesDB, g_languageWordsDB, g_lfgDungeonExpansionDB,
        g_lfgDungeonGroupDB, g_lfgDungeonsDB, g_lightFloatBandDB, g_lightIntBandDB, g_liquidMaterialDB, g_liquidTypeDB, g_loadingScreensDB,
        g_loadingScreenTaxiSplinesDB, g_lockDB, g_lockTypeDB, g_mailTemplateDB, g_mapDB, g_mapDifficultyDB, g_materialDB, g_movieDB,
        g_movieFileDataDB, g_movieVariationDB, g_nameGenDB, g_namesProfanityDB, g_namesReservedDB, g_npcSoundsDB, g_objectEffectDB,
        g_objectEffectGroupDB, g_objectEffectModifierDB, g_objectEffectPackageDB, g_objectEffectPackageElemDB, g_overrideSpellDataDB,
        g_packageDB, g_pageTextMaterialDB, g_paperDollItemFrameDB, g_particleColorDB, g_petPersonalityDB, g_powerDisplayDB,
        g_pvpDifficultyDB, g_questFactionRewardDB, g_questInfoDB, g_questSortDB, g_questXPDB, g_randPropPointsDB, g_resistancesDB,
        g_scalingStatDistributionDB, g_scalingStatValuesDB, g_screenEffectDB, g_serverMessagesDB, g_sheatheSoundLookupsDB,
        g_skillCostsDataDB, g_skillLineAbilityDB, g_skillLineCategoryDB, g_skillLineDB, g_skillRaceClassInfoDB, g_skillTiersDB,
        g_soundAmbienceDB, g_soundEmittersDB, g_soundEntriesAdvancedDB, g_soundEntriesDB, g_soundFilterDB, g_soundFilterElemDB,
        g_soundProviderPreferencesDB, g_soundSamplePreferencesDB, g_soundWaterTypeDB, g_spamMessagesDB, g_spellCastTimesDB,
        g_spellCategoryDB, g_spellChainEffectsDB, g_spellDB, g_spellDescriptionVariablesDB, g_spellDifficultyDB, g_spellDispelTypeDB,
        g_spellDurationDB, g_spellEffectCameraShakesDB, g_spellFocusObjectDB, g_spellIconDB, g_spellItemEnchantmentConditionDB,
        g_spellItemEnchantmentDB, g_spellMechanicDB, g_spellMissileDB, g_spellMissileMotionDB, g_spellRadiusDB, g_spellRangeDB,
        g_spellRuneCostDB, g_spellShapeshiftFormDB, g_spellVisualDB, g_spellVisualEffectNameDB, g_spellVisualKitAreaModelDB,
        g_spellVisualKitDB, g_spellVisualKitModelAttachDB, g_stableSlotPricesDB, g_startup_StringsDB, g_stationeryDB, g_stringLookupsDB,
        g_summonPropertiesDB, g_talentDB, g_talentTabDB, g_taxiNodesDB, g_taxiPathDB, g_taxiPathNodeDB, g_teamContributionPointsDB,
        g_terrainTypeDB, g_terrainTypeSoundsDB, g_totemCategoryDB, g_transportAnimationDB, g_transportPhysicsDB, g_transportRotationDB,
        g_uiSoundLookupsDB, g_unitBloodDB, g_unitBloodLevelsDB, g_vehicleDB, g_vehicleSeatDB, g_vehicleUIIndicatorDB, g_vehicleUIIndSeatDB,
        g_videoHardwareDB, g_vocalUISoundsDB, g_weaponImpactSoundsDB, g_weaponSwingSounds2DB, g_weatherDB, g_wmoAreaTableDB,
        g_worldChunkSoundsDB, g_worldMapAreaDB, g_worldMapContinentDB, g_worldMapOverlayDB, g_worldMapTransformsDB, g_worldSafeLocsDB,
        g_worldStateUIDB, g_worldStateZoneSoundsDB, g_zoneIntroMusicTableDB, g_zoneMusicDB);
    TellAll(
        lines,
        g_animationTable, g_animKitBonesTable, g_animKitSegmentTable, g_animReplacementSetTable, g_animReplacementTable,
        g_cameraCurvePointTable, g_cameraCurveTable, g_cameraEffectEntryTable, g_cameraEffectTable, g_characterBodyTable,
        g_characterBoneSetTable, g_characterChoiceTable, g_characterConversionTable, g_characterElementTable, g_characterGeosetTable,
        g_characterItemGeosetTable, g_characterLayerTable, g_characterLayoutTable, g_characterMaterialTable, g_characterModelTable,
        g_characterOptionTable, g_characterRaceModelTable, g_characterRectangleTable, g_characterRequiredChoiceTable,
        g_characterRequirementTable, g_characterSkinnedModelTable, g_creatureChoiceTable, g_creatureDisplayGeosetTable,
        g_creatureDisplayTable, g_creatureExtraTable, g_creatureItemTable, g_creatureModelTable, g_emoteTable, g_groundEffectDoodadTable,
        g_groundEffectTextureTable, g_helmetGeosetTable, g_itemAppearanceTable, g_itemBodyTextureTable, g_itemDisplayTable,
        g_itemModelTextureTable, g_itemModelWearerTable, g_itemModifiedAppearanceTable, g_itemRaceTable, g_itemTextureWearerTable,
        g_lightDataTable, g_lightParamsLightShaftTable, g_lightParamsTable, g_lightShaftTable, g_lightSkyboxTable, g_lightTable,
        g_liquidMaterialTable, g_liquidObjectTable, g_liquidTypeTable, g_missileMotionTable, g_modelFileTable, g_placedObjectDisplayTable,
        g_placedObjectTable, g_positionerEntryTable, g_positionerStateTable, g_positionerTable, g_soundKitEntryTable, g_soundKitTable,
        g_spellProceduralEffectTable, g_spellVisualAnimTable, g_spellVisualEffectNameTable, g_spellVisualEventTable,
        g_spellVisualKitEffectTable, g_spellVisualKitModelAttachTable, g_spellVisualKitTable, g_spellVisualMissileTable, g_spellVisualTable,
        g_textureFileTable);
    std::ranges::sort(lines);
    return lines;
}

} // namespace

void TablesOfData(const std::wstring& data) {
    if (!OpenData(data)) {
        CHECK(!"no game data in the folder");
        return;
    }

    const auto start = std::chrono::steady_clock::now();
    ClientDBInitialize();
    const double time = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    const std::vector<std::string> lines = LinesOfAll();

    for (const std::string& line : lines) {
        printf("%s\n", line.c_str());
    }

    // Every table the extensions are given has its line.
    CHECK(std::ranges::all_of(StockTables::Held(), [&](const StockTable& table) {
        return std::ranges::any_of(lines, [name = std::string(table.name) + ".dbc"](const std::string& line) { return line.starts_with(name); });
    }));
    printf("%zu tables, read in %.1f ms\n", lines.size(), time);
}
