#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/formats/tables/NewerRows.h"
#include "engine/formats/tables/StockRows.h"

/**
 * The rows of the tables of light, as the client holds them: one type a table, with the columns of the newer file.
 * A row is filled from the 3.3.5 file (.dbc) or from the newer one (.db2), each from its own fields. When both
 * have its id each row stays as its file has it; Tables.h says which one the id finds.
 * A member neither gives keeps the value given here.
 */

/// Light rows the client asks for by id. Row 1 is the light of map 0 at 0, 0, 0: the light of a map that has none for
/// the whole of it.
enum LIGHT_ID : int32_t {
    LIGHT_ID_DEFAULT = 1,
};

/// LightParams rows the client asks for by id: the one that lights a ghost on the screen of the characters.
enum LIGHT_PARAMS_ID : int32_t {
    LIGHT_PARAMS_ID_GHOST = 3,
};

/// The flags of a LightSkybox row the client tests.
enum LIGHT_SKYBOX_FLAGS : int32_t {
    LIGHT_SKYBOX_FLAG_NONE                          = 0x00000000,
    /// The animation of the skybox follows the time of day.
    LIGHT_SKYBOX_FLAG_FULL_DAY                      = 0x00000001,
    /// Kept blended with the skyboxes under it even at full weight.
    LIGHT_SKYBOX_FLAG_COMBINE_PROCEDURAL_AND_SKYBOX = 0x00000002,
};

/** A light of a map: a sphere, or the light of the whole map when its place is 0, 0, 0. */
struct LightRow {
    static constexpr Formats::TableFiles FILES = { .stock = "Light", .newer = "Light", .layout = 0x5F16BC84, .isWithheld = true };
    /// The sets of a light: clear, clear under water, storm, storm under water, death, and three more.
    static constexpr uint32_t SETS = 8;

    uint32_t id = 0;
    /// In yards, in the coordinates of the game. The 3.3.5 file has them in another unit and other axes: its rows
    /// are changed once, when the tables are loaded.
    float position[3] = {};
    float falloffStart = 0.0f;
    float falloffEnd = 0.0f;
    int32_t map = 0;
    /// LightParams rows; 0 for none.
    uint32_t params[SETS] = {};

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(LightRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(LightRow, position), 0, 3, F32 },
            { offsetof(LightRow, falloffStart), 1, 1, F32 },
            { offsetof(LightRow, falloffEnd), 2, 1, F32 },
            { offsetof(LightRow, map), 3, 1, I32 },
            { offsetof(LightRow, params), 4, SETS, U32 },
        };
        return COLUMNS;
    }

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&LightRow::id),
            &LightRow::map,
            &LightRow::position,
            &LightRow::falloffStart,
            &LightRow::falloffEnd,
            &LightRow::params);
    }
};

/** One set of a light: what does not change with the hour. The colours of the hours are LightData rows, or the bands of the 3.3.5 files. */
struct LightParamsRow {
    static constexpr Formats::TableFiles FILES = { .stock = "LightParams", .newer = "LightParams", .layout = 0xA7F31923, .isWithheld = true };

    uint32_t id = 0;
    float overrideCelestialSphere[3] = {};
    float overrideSunPosition[3] = {};
    int32_t highlightSky = 0;
    uint32_t lightSkyboxId = 0;
    uint32_t cloudTypeId = 0;
    float glow = 0.0f;
    float waterShallowAlpha = 0.0f;
    float waterDeepAlpha = 0.0f;
    float oceanShallowAlpha = 0.0f;
    float oceanDeepAlpha = 0.0f;
    uint32_t flags = 0;
    uint32_t ssaoSettingsId = 0;
    float sunPolar = 0.0f;
    float sunAzimuth = 0.0f;
    float sunAttenuationStart = 0.0f;
    float sunAttenuationEnd = 0.0f;
    /// The fields after these, as the file stores them: nothing reads them yet.
    uint32_t later[23] = {};

    static std::span<const Formats::RowColumn> NewerColumns() {
        static constexpr auto COLUMNS = [] {
            using enum Formats::ColumnKind;
            std::array<Formats::RowColumn, 17 + 23> columns = { {
                { offsetof(LightParamsRow, id), Formats::COLUMN_ID, 1, U32 },
                { offsetof(LightParamsRow, overrideCelestialSphere), 0, 3, F32 },
                { offsetof(LightParamsRow, overrideSunPosition), 1, 3, F32 },
                { offsetof(LightParamsRow, highlightSky), 2, 1, U32 },
                { offsetof(LightParamsRow, lightSkyboxId), 3, 1, U32 },
                { offsetof(LightParamsRow, cloudTypeId), 4, 1, U32 },
                { offsetof(LightParamsRow, glow), 5, 1, F32 },
                { offsetof(LightParamsRow, waterShallowAlpha), 6, 1, F32 },
                { offsetof(LightParamsRow, waterDeepAlpha), 7, 1, F32 },
                { offsetof(LightParamsRow, oceanShallowAlpha), 8, 1, F32 },
                { offsetof(LightParamsRow, oceanDeepAlpha), 9, 1, F32 },
                { offsetof(LightParamsRow, flags), 10, 1, U32 },
                { offsetof(LightParamsRow, ssaoSettingsId), 11, 1, U32 },
                { offsetof(LightParamsRow, sunPolar), 12, 1, F32 },
                { offsetof(LightParamsRow, sunAzimuth), 13, 1, F32 },
                { offsetof(LightParamsRow, sunAttenuationStart), 14, 1, F32 },
                { offsetof(LightParamsRow, sunAttenuationEnd), 15, 1, F32 },
            } };
            for (size_t i = 0; i < 23; ++i) {
                columns[17 + i] = { offsetof(LightParamsRow, later) + i * sizeof(uint32_t), static_cast<int32_t>(16 + i), 1, U32 };
            }
            return columns;
        }();
        return COLUMNS;
    }

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&LightParamsRow::id),
            &LightParamsRow::highlightSky,
            &LightParamsRow::lightSkyboxId,
            &LightParamsRow::cloudTypeId,
            &LightParamsRow::glow,
            &LightParamsRow::waterShallowAlpha,
            &LightParamsRow::waterDeepAlpha,
            &LightParamsRow::oceanShallowAlpha,
            &LightParamsRow::oceanDeepAlpha);
    }
};

/**
 * The light of one set at one time of the day. The rows of a set, in the order of their times, are the keys the
 * light of the hours between is worked out from. A colour is 0xRRGGBB. The 3.3.5 client has no such table: its
 * colours are the bands of LightIntBand and LightFloatBand.
 */
struct LightDataRow {
    static constexpr Formats::TableFiles FILES = { .newer = "LightData", .layout = 0x360DA016 };

    uint32_t id = 0;
    uint32_t paramsId = 0;
    /// In half minutes from midnight, 0 to 2879, in the low half of the number: the files have one more bit set above it.
    uint32_t time = 0;
    uint32_t direct = 0;
    uint32_t ambient = 0;
    uint32_t skyTop = 0;
    uint32_t skyMiddle = 0;
    uint32_t skyBand1 = 0;
    uint32_t skyBand2 = 0;
    uint32_t skySmog = 0;
    uint32_t skyFog = 0;
    uint32_t sun = 0;
    uint32_t cloudSun = 0;
    uint32_t cloudEmissive = 0;
    uint32_t cloudLayer1Ambient = 0;
    uint32_t cloudLayer2Ambient = 0;
    uint32_t oceanClose = 0;
    uint32_t oceanFar = 0;
    uint32_t riverClose = 0;
    uint32_t riverFar = 0;
    /// 0 in many rows, whose light still casts shadows at full strength in the client the file is made for: what the
    /// column means there is not known, and 0 is not "no shadow".
    uint32_t shadowOpacity = 0;
    float fogEnd = 0.0f;
    float fogScaler = 0.0f;
    float fogDensity = 0.0f;
    float fogHeight = 0.0f;
    float fogHeightScaler = 0.0f;
    float fogHeightDensity = 0.0f;
    float fogZScalar = 0.0f;
    float mainFogStartDist = 0.0f;
    float mainFogEndDist = 0.0f;
    float sunFogAngle = 0.0f;
    float cloudDensity = 0.0f;
    uint32_t colorGradingFile = 0;
    uint32_t darkerColorGradingFile = 0;
    uint32_t horizonAmbient = 0;
    uint32_t groundAmbient = 0;
    uint32_t endFog = 0;
    float endFogDistance = 0.0f;
    float fogStartOffset = 0.0f;
    uint32_t sunFog = 0;
    float sunFogStrength = 0.0f;
    uint32_t fogHeightColor = 0;
    uint32_t endFogHeightColor = 0;
    /// The fields after these, as the file stores them: nothing reads them yet.
    uint32_t later[17] = {};
    /// The constant is first and the third power last. Supposed of the two curves after it, which have too few rows to tell.
    float fogHeightCoefficients[4] = {};
    float mainFogCoefficients[4] = {};
    float heightDensityFogCoefficients[4] = {};

    static std::span<const Formats::RowColumn> NewerColumns() {
        static constexpr auto COLUMNS = [] {
            using enum Formats::ColumnKind;
            // The id is the first field of the row; the members from paramsId to endFogHeightColor are the fields 1 to 42, in order.
            constexpr Formats::ColumnKind KINDS[42] = {
                U32, U32, U32, U32, U32, U32, U32, U32, U32, U32, U32, U32, U32, U32, U32, U32, U32, U32, U32, U32,
                F32, F32, F32, F32, F32, F32, F32, F32, F32, F32, F32, U32, U32, U32, U32, U32, F32, F32, U32, F32, U32, U32,
            };
            std::array<Formats::RowColumn, 1 + 42 + 17 + 3> columns{};
            columns[0] = { offsetof(LightDataRow, id), Formats::COLUMN_ID, 1, U32 };
            for (size_t i = 0; i < 42; ++i) {
                columns[1 + i] = { offsetof(LightDataRow, paramsId) + i * sizeof(uint32_t), static_cast<int32_t>(1 + i), 1, KINDS[i] };
            }
            for (size_t i = 0; i < 17; ++i) {
                columns[43 + i] = { offsetof(LightDataRow, later) + i * sizeof(uint32_t), static_cast<int32_t>(43 + i), 1, U32 };
            }
            columns[60] = { offsetof(LightDataRow, fogHeightCoefficients), 60, 4, F32 };
            columns[61] = { offsetof(LightDataRow, mainFogCoefficients), 61, 4, F32 };
            columns[62] = { offsetof(LightDataRow, heightDensityFogCoefficients), 62, 4, F32 };
            return columns;
        }();
        return COLUMNS;
    }
};

/** A model drawn as the sky of a set. */
struct LightSkyboxRow {
    static constexpr Formats::TableFiles FILES = { .stock = "LightSkybox", .newer = "LightSkybox", .layout = 0x9D4956FF, .isWithheld = true };

    uint32_t id = 0;
    /// In a 3.3.5 file the path of the model. In a newer one often a label: the model is then the file of `model`.
    const char* name = "";
    uint32_t flags = 0;
    /// FileDataID of the model, and of the one that holds the sun and the moons; 0 for none.
    uint32_t model = 0;
    uint32_t celestialModel = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(LightSkyboxRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(LightSkyboxRow, name), 0, 1, Text },
            { offsetof(LightSkyboxRow, flags), 1, 1, U32 },
            { offsetof(LightSkyboxRow, model), 2, 1, U32 },
            { offsetof(LightSkyboxRow, celestialModel), 3, 1, U32 },
        };
        return COLUMNS;
    }

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&LightSkyboxRow::id),
            &LightSkyboxRow::name,
            &LightSkyboxRow::flags);
    }
};

/** The rays of the sun at one hour of a light: LightParamsLightShaftRow says which. The 3.3.5 files have no such table. */
struct LightShaftRow {
    static constexpr Formats::TableFiles FILES = { .newer = "LightShaft", .layout = 0xC22F4FD9 };

    uint32_t id = 0;
    /// 0x00RRGGBB, 0 in most rows.
    uint32_t color = 0;
    /// Two numbers whose meaning is supposed: 32 and 0.75 in most rows, both 0 in others.
    float length = 0.0f;
    float strength = 0.0f;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(LightShaftRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(LightShaftRow, color), 0, 1, U32 },
            { offsetof(LightShaftRow, length), 1, 1, F32 },
            { offsetof(LightShaftRow, strength), 2, 1, F32 },
        };
        return COLUMNS;
    }
};

/** Gives a LightData row, which is a set of light at one hour, its rays. */
struct LightParamsLightShaftRow {
    static constexpr Formats::TableFiles FILES = { .newer = "LightParamsLightShaft", .layout = 0xFBB113FA };

    uint32_t id = 0;
    uint32_t lightShaftId = 0;
    uint32_t lightDataId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(LightParamsLightShaftRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(LightParamsLightShaftRow, lightShaftId), 0, 1, U32 },
            { offsetof(LightParamsLightShaftRow, lightDataId), 1, 1, U32 },
        };
        return COLUMNS;
    }
};

/**
 * A light of a part of a map: the part has a line around it, its ZoneLightPointRow rows, and lies between two heights. The 3.3.5 files have
 * no such table: that client has a few such parts of one map in its code. The light may be a row of another map.
 */
struct ZoneLightRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ZoneLight", .layout = 0x94CE95E0, .with = "Light" };

    uint32_t id = 0;
    const char* name = "";
    int32_t map = 0;
    int32_t lightId = 0;
    /// 0 or 1, and 2 in one row: the meaning is not known.
    uint32_t flags = 0;
    /// In yards; -64000 and 64000 in most rows.
    float low = 0.0f;
    float high = 0.0f;
    /// 0 to 3, nearly always 0: the meaning is not known.
    int32_t transitionType = 0;
    /// A PlayerCondition row; 0 for a light that is always there.
    uint32_t playerConditionId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(ZoneLightRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(ZoneLightRow, name), 0, 1, Text },
            { offsetof(ZoneLightRow, map), 1, 1, I32 },
            { offsetof(ZoneLightRow, lightId), 2, 1, I32 },
            { offsetof(ZoneLightRow, flags), 3, 1, U32 },
            { offsetof(ZoneLightRow, low), 4, 1, F32 },
            { offsetof(ZoneLightRow, high), 5, 1, F32 },
            { offsetof(ZoneLightRow, transitionType), 6, 1, I32 },
            { offsetof(ZoneLightRow, playerConditionId), 7, 1, U32 },
        };
        return COLUMNS;
    }
};

/** One point of the line around a ZoneLightRow. */
struct ZoneLightPointRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ZoneLightPoint", .layout = 0xDE2377FB, .with = "ZoneLight" };

    uint32_t id = 0;
    /// x and y in the coordinates of the game, in yards.
    float position[2] = {};
    /// The place of the point in the line.
    uint32_t order = 0;
    uint32_t zoneLightId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(ZoneLightPointRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(ZoneLightPointRow, position), 0, 2, F32 },
            { offsetof(ZoneLightPointRow, order), 1, 1, U32 },
            { offsetof(ZoneLightPointRow, zoneLightId), Formats::COLUMN_PARENT, 1, U32 },
        };
        return COLUMNS;
    }
};
