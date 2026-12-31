#pragma once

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
    static constexpr Formats::TableFiles FILES = { .stock = "Light", .newer = "Light", .isWithheld = true };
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
            { "ID", offsetof(LightRow, id), 1, U32 },
            { "GameCoords", offsetof(LightRow, position), 3, F32 },
            { "GameFalloffStart", offsetof(LightRow, falloffStart), 1, F32 },
            { "GameFalloffEnd", offsetof(LightRow, falloffEnd), 1, F32 },
            { "ContinentID", offsetof(LightRow, map), 1, I32 },
            { "LightParamsID", offsetof(LightRow, params), SETS, U32 },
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
    static constexpr Formats::TableFiles FILES = { .stock = "LightParams", .newer = "LightParams", .with = "Light", .neededBy = "Light", .isWithheld = true };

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

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(LightParamsRow, id), 1, U32 },
            { "OverrideCelestialSphere", offsetof(LightParamsRow, overrideCelestialSphere), 3, F32 },
            { "OverrideSunPosition", offsetof(LightParamsRow, overrideSunPosition), 3, F32 },
            { "HighlightSky", offsetof(LightParamsRow, highlightSky), 1, U32 },
            { "LightSkyboxID", offsetof(LightParamsRow, lightSkyboxId), 1, U32 },
            { "CloudTypeID", offsetof(LightParamsRow, cloudTypeId), 1, U32 },
            { "Glow", offsetof(LightParamsRow, glow), 1, F32 },
            { "WaterShallowAlpha", offsetof(LightParamsRow, waterShallowAlpha), 1, F32 },
            { "WaterDeepAlpha", offsetof(LightParamsRow, waterDeepAlpha), 1, F32 },
            { "OceanShallowAlpha", offsetof(LightParamsRow, oceanShallowAlpha), 1, F32 },
            { "OceanDeepAlpha", offsetof(LightParamsRow, oceanDeepAlpha), 1, F32 },
            { "Flags", offsetof(LightParamsRow, flags), 1, U32 },
            { "SsaoSettingsID", offsetof(LightParamsRow, ssaoSettingsId), 1, U32 },
            { "SunPolar", offsetof(LightParamsRow, sunPolar), 1, F32 },
            { "SunAzimuth", offsetof(LightParamsRow, sunAzimuth), 1, F32 },
            { "SunAttenuationStart", offsetof(LightParamsRow, sunAttenuationStart), 1, F32 },
            { "SunAttenuationEnd", offsetof(LightParamsRow, sunAttenuationEnd), 1, F32 },
        };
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
    static constexpr Formats::TableFiles FILES = { .newer = "LightData", .with = "LightParams", .neededBy = "LightParams" };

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
    /// The constant is first and the third power last. Supposed of the two curves after it, which have too few rows to tell.
    float fogHeightCoefficients[4] = {};
    float mainFogCoefficients[4] = {};
    float heightDensityFogCoefficients[4] = {};

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(LightDataRow, id), 1, U32 },
            { "LightParamID", offsetof(LightDataRow, paramsId), 1, U32 },
            { "Time", offsetof(LightDataRow, time), 1, U32 },
            { "DirectColor", offsetof(LightDataRow, direct), 1, U32 },
            { "AmbientColor", offsetof(LightDataRow, ambient), 1, U32 },
            { "SkyTopColor", offsetof(LightDataRow, skyTop), 1, U32 },
            { "SkyMiddleColor", offsetof(LightDataRow, skyMiddle), 1, U32 },
            { "SkyBand1Color", offsetof(LightDataRow, skyBand1), 1, U32 },
            { "SkyBand2Color", offsetof(LightDataRow, skyBand2), 1, U32 },
            { "SkySmogColor", offsetof(LightDataRow, skySmog), 1, U32 },
            { "SkyFogColor", offsetof(LightDataRow, skyFog), 1, U32 },
            { "SunColor", offsetof(LightDataRow, sun), 1, U32 },
            { "CloudSunColor", offsetof(LightDataRow, cloudSun), 1, U32 },
            { "CloudEmissiveColor", offsetof(LightDataRow, cloudEmissive), 1, U32 },
            { "CloudLayer1AmbientColor", offsetof(LightDataRow, cloudLayer1Ambient), 1, U32 },
            { "CloudLayer2AmbientColor", offsetof(LightDataRow, cloudLayer2Ambient), 1, U32 },
            { "OceanCloseColor", offsetof(LightDataRow, oceanClose), 1, U32 },
            { "OceanFarColor", offsetof(LightDataRow, oceanFar), 1, U32 },
            { "RiverCloseColor", offsetof(LightDataRow, riverClose), 1, U32 },
            { "RiverFarColor", offsetof(LightDataRow, riverFar), 1, U32 },
            { "ShadowOpacity", offsetof(LightDataRow, shadowOpacity), 1, U32 },
            { "FogEnd", offsetof(LightDataRow, fogEnd), 1, F32 },
            { "FogScaler", offsetof(LightDataRow, fogScaler), 1, F32 },
            { "FogDensity", offsetof(LightDataRow, fogDensity), 1, F32 },
            { "FogHeight", offsetof(LightDataRow, fogHeight), 1, F32 },
            { "FogHeightScaler", offsetof(LightDataRow, fogHeightScaler), 1, F32 },
            { "FogHeightDensity", offsetof(LightDataRow, fogHeightDensity), 1, F32 },
            { "FogZScalar", offsetof(LightDataRow, fogZScalar), 1, F32 },
            { "MainFogStartDist", offsetof(LightDataRow, mainFogStartDist), 1, F32 },
            { "MainFogEndDist", offsetof(LightDataRow, mainFogEndDist), 1, F32 },
            { "SunFogAngle", offsetof(LightDataRow, sunFogAngle), 1, F32 },
            { "CloudDensity", offsetof(LightDataRow, cloudDensity), 1, F32 },
            { "ColorGradingFileDataID", offsetof(LightDataRow, colorGradingFile), 1, U32 },
            { "DarkerColorGradingFileDataID", offsetof(LightDataRow, darkerColorGradingFile), 1, U32 },
            { "HorizonAmbientColor", offsetof(LightDataRow, horizonAmbient), 1, U32 },
            { "GroundAmbientColor", offsetof(LightDataRow, groundAmbient), 1, U32 },
            { "EndFogColor", offsetof(LightDataRow, endFog), 1, U32 },
            { "EndFogColorDistance", offsetof(LightDataRow, endFogDistance), 1, F32 },
            { "FogStartOffset", offsetof(LightDataRow, fogStartOffset), 1, F32 },
            { "SunFogColor", offsetof(LightDataRow, sunFog), 1, U32 },
            { "SunFogStrength", offsetof(LightDataRow, sunFogStrength), 1, F32 },
            { "FogHeightColor", offsetof(LightDataRow, fogHeightColor), 1, U32 },
            { "EndFogHeightColor", offsetof(LightDataRow, endFogHeightColor), 1, U32 },
            { "FogHeightCoefficients", offsetof(LightDataRow, fogHeightCoefficients), 4, F32 },
            { "MainFogCoefficients", offsetof(LightDataRow, mainFogCoefficients), 4, F32 },
            { "HeightDensityFogCoeff", offsetof(LightDataRow, heightDensityFogCoefficients), 4, F32 },
        };
        return COLUMNS;
    }
};

/** A model drawn as the sky of a set. */
struct LightSkyboxRow {
    static constexpr Formats::TableFiles FILES = { .stock = "LightSkybox", .newer = "LightSkybox", .with = "LightParams", .neededBy = "LightParams", .isWithheld = true };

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
            { "ID", offsetof(LightSkyboxRow, id), 1, U32 },
            { "Name", offsetof(LightSkyboxRow, name), 1, Text },
            { "Flags", offsetof(LightSkyboxRow, flags), 1, U32 },
            { "SkyboxFileDataID", offsetof(LightSkyboxRow, model), 1, U32 },
            { "CelestialSkyboxFileDataID", offsetof(LightSkyboxRow, celestialModel), 1, U32 },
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
    static constexpr Formats::TableFiles FILES = { .newer = "LightShaft", .with = "LightData" };

    uint32_t id = 0;
    /// 0x00RRGGBB, 0 in most rows.
    uint32_t color = 0;
    /// Two numbers whose meaning is supposed: 32 and 0.75 in most rows, both 0 in others.
    float length = 0.0f;
    float strength = 0.0f;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(LightShaftRow, id), 1, U32 },
            { "Color", offsetof(LightShaftRow, color), 1, U32 },
            { "Field_11_0_0_54210_001", offsetof(LightShaftRow, length), 1, F32 },
            { "Field_11_0_0_54210_002", offsetof(LightShaftRow, strength), 1, F32 },
        };
        return COLUMNS;
    }
};

/** Gives a LightData row, which is a set of light at one hour, its rays. */
struct LightParamsLightShaftRow {
    static constexpr Formats::TableFiles FILES = { .newer = "LightParamsLightShaft", .with = "LightShaft" };

    uint32_t id = 0;
    uint32_t lightShaftId = 0;
    uint32_t lightDataId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(LightParamsLightShaftRow, id), 1, U32 },
            { "LightShaftID", offsetof(LightParamsLightShaftRow, lightShaftId), 1, U32 },
            { "LightDataID", offsetof(LightParamsLightShaftRow, lightDataId), 1, U32 },
        };
        return COLUMNS;
    }
};

/**
 * A light of a part of a map: the part has a line around it, its ZoneLightPointRow rows, and lies between two heights. The 3.3.5 files have
 * no such table: that client has a few such parts of one map in its code. The light may be a row of another map.
 */
struct ZoneLightRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ZoneLight", .with = "Light" };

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
            { "ID", offsetof(ZoneLightRow, id), 1, U32 },
            { "Name", offsetof(ZoneLightRow, name), 1, Text },
            { "MapID", offsetof(ZoneLightRow, map), 1, I32 },
            { "LightID", offsetof(ZoneLightRow, lightId), 1, I32 },
            { "Flags", offsetof(ZoneLightRow, flags), 1, U32 },
            { "Zmin", offsetof(ZoneLightRow, low), 1, F32 },
            { "Zmax", offsetof(ZoneLightRow, high), 1, F32 },
            { "TransitionType", offsetof(ZoneLightRow, transitionType), 1, I32 },
            { "PlayerConditionID", offsetof(ZoneLightRow, playerConditionId), 1, U32 },
        };
        return COLUMNS;
    }
};

/** One point of the line around a ZoneLightRow. */
struct ZoneLightPointRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ZoneLightPoint", .with = "ZoneLight", .neededBy = "ZoneLight" };

    uint32_t id = 0;
    /// x and y in the coordinates of the game, in yards.
    float position[2] = {};
    /// The place of the point in the line.
    uint32_t order = 0;
    uint32_t zoneLightId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(ZoneLightPointRow, id), 1, U32 },
            { "Pos", offsetof(ZoneLightPointRow, position), 2, F32 },
            { "PointOrder", offsetof(ZoneLightPointRow, order), 1, U32 },
            { "ZoneLightID", offsetof(ZoneLightPointRow, zoneLightId), 1, U32 },
        };
        return COLUMNS;
    }
};
