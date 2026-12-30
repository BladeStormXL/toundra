#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/formats/tables/NewerRows.h"
#include "engine/formats/tables/StockRows.h"
#include "engine/formats/tables/TableFiles.h"

/**
 * The rows of the tables of liquids, as the client holds them: one type a table, with the columns of the newer file.
 * A row is filled from the 3.3.5 file (.dbc) or from the newer one (.db2), each from its own fields. When both
 * have its id each row stays as its file has it; Tables.h says which one the id finds.
 * A member neither gives keeps the value given here.
 */

/// The flags of a LiquidType row.
enum LIQUID_TYPE_FLAGS : int32_t {
    LIQUID_TYPE_FLAG_NONE                    = 0x00000000,
    LIQUID_TYPE_FLAG_RIPPLE                  = 0x00000001,
    LIQUID_TYPE_FLAG_SPLASH                  = 0x00000002,
    /// Walkable surface: kept by walk-on-liquid queries; entities ripple even above it.
    LIQUID_TYPE_FLAG_WATER_WALKING           = 0x00000004,
    LIQUID_TYPE_FLAG_PARTICLES               = 0x00000008,
    LIQUID_TYPE_FLAG_PARTICLE_FOG            = 0x00000010,
    /// Underwater fog only applies when the fog of the building has SMOFog::F_ALLOW_UNDERWATER_FOG.
    LIQUID_TYPE_FLAG_WMO_FOG_CONTROL         = 0x00000020,
    /// Underwater fog copies the fog of the group instead of blending.
    LIQUID_TYPE_FLAG_NO_INTERIOR_FOG_BLEND   = 0x00000040,
    /// No water sound while the listener is inside.
    LIQUID_TYPE_FLAG_OUTDOOR_AMBIENCE_ONLY   = 0x00000080,
    /// Fog is only applied when the fog of the building has SMOFog::F_ALLOW_SLIME_FOG.
    LIQUID_TYPE_FLAG_WMO_FOG_CONTROL_SLIME   = 0x00000100,
    LIQUID_TYPE_FLAG_FORCE_EXTERIOR_LIGHTING = 0x00000200,
};

/// The basic kind of a liquid, LiquidTypeRow::soundBank. The rows below NUM_BASIC_LIQUID_TYPES go through these in turn, so
/// (id - 1) & 3 is the kind; the liquids of an area are listed by it.
enum LIQUID_BASIC_TYPE : int32_t {
    LIQUID_BASIC_TYPE_WATER = 0,
    LIQUID_BASIC_TYPE_OCEAN = 1,
    LIQUID_BASIC_TYPE_MAGMA = 2,
    LIQUID_BASIC_TYPE_SLIME = 3,
    NUM_LIQUID_BASIC_TYPES  = 4,
};

/// The LiquidType rows the client asks for by id.
enum LIQUID_TYPE_ID : int32_t {
    LIQUID_TYPE_WATER              = 1,
    LIQUID_TYPE_OCEAN              = 2,
    LIQUID_TYPE_MAGMA              = 3,
    LIQUID_TYPE_SLIME              = 4,
    LIQUID_TYPE_WMO_WATER          = 13,
    LIQUID_TYPE_WMO_OCEAN          = 14,
    LIQUID_TYPE_GREEN_LAVA         = 15,
    LIQUID_TYPE_WMO_WATER_INTERIOR = 17,
    LIQUID_TYPE_WMO_MAGMA          = 19,
    LIQUID_TYPE_WMO_SLIME          = 20,
    NUM_BASIC_LIQUID_TYPES         = 21,
};

/// How the particles of a liquid move, LiquidTypeRow::particleMovement: on their own wave, down, up. Any other value holds
/// them still. The 3.3.5 file has the first (water, slime) and the second (magma).
enum LIQUID_PARTICLE_MOVEMENT : int32_t {
    LIQUID_PARTICLE_MOVEMENT_DEFAULT = 0,
    LIQUID_PARTICLE_MOVEMENT_SINK = 1,
    LIQUID_PARTICLE_MOVEMENT_RISE = 2,
};

/// The flags of a LiquidMaterial row.
enum LIQUID_MATERIAL_FLAGS : int32_t {
    LIQUID_MATERIAL_FLAG_NONE = 0x0,
    /// Goes into Liquid::CMaterialSettings::m_transparent.
    LIQUID_MATERIAL_FLAG_TRANSPARENT = 0x1,
};

/// The LiquidMaterial rows, by the class of material Liquid::CMaterialBank makes for each.
enum LIQUID_MATERIAL_ID : int32_t {
    LIQUID_MATERIAL_WATER = 1,
    LIQUID_MATERIAL_MAGMA = 2,
    LIQUID_MATERIAL_PROCEDURAL_WATER = 3,
};

/** A kind of liquid: its look, its sound and what it does to the light of who is in it. */
struct LiquidTypeRow {
    static constexpr Formats::TableFiles FILES = { .stock = "LiquidType", .newer = "LiquidType" };

    uint32_t id = 0;
    const char* name = "";
    const char* texture[6] = { "", "", "", "", "", "" };
    uint32_t flags = 0; ///< of LIQUID_TYPE_FLAGS
    /// Water, ocean, magma or slime: a LIQUID_BASIC_TYPE.
    uint32_t soundBank = 0;
    uint32_t soundId = 0;
    uint32_t spellId = 0;
    float maxDarkenDepth = 0.0f;
    float fogDarkenIntensity = 0.0f;
    float ambDarkenIntensity = 0.0f;
    float dirDarkenIntensity = 0.0f;
    /// The LightParams row of who is under its surface; 0: the light of the place.
    uint32_t lightId = 0;
    float particleScale = 0.0f;
    uint32_t particleMovement = 0;
    uint32_t particleTexSlots = 0;
    uint32_t materialId = 0;
    uint32_t minimapColor = 0;
    uint32_t frameCount[6] = {};
    /// The 3.3.5 file has the first two.
    uint32_t color[3] = {};
    /// The 3.3.5 file has the first eighteen.
    float floats[38] = {};
    uint32_t ints[4] = {};
    float coefficients[4] = {};

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(LiquidTypeRow, id), 1, U32 },
            { "Name", offsetof(LiquidTypeRow, name), 1, Text },
            { "Texture", offsetof(LiquidTypeRow, texture), 6, Text },
            { "Flags", offsetof(LiquidTypeRow, flags), 1, U32 },
            { "SoundBank", offsetof(LiquidTypeRow, soundBank), 1, U32 },
            { "SoundID", offsetof(LiquidTypeRow, soundId), 1, U32 },
            { "SpellID", offsetof(LiquidTypeRow, spellId), 1, U32 },
            { "MaxDarkenDepth", offsetof(LiquidTypeRow, maxDarkenDepth), 1, F32 },
            { "FogDarkenIntensity", offsetof(LiquidTypeRow, fogDarkenIntensity), 1, F32 },
            { "AmbDarkenIntensity", offsetof(LiquidTypeRow, ambDarkenIntensity), 1, F32 },
            { "DirDarkenIntensity", offsetof(LiquidTypeRow, dirDarkenIntensity), 1, F32 },
            { "LightID", offsetof(LiquidTypeRow, lightId), 1, U32 },
            { "ParticleScale", offsetof(LiquidTypeRow, particleScale), 1, F32 },
            { "ParticleMovement", offsetof(LiquidTypeRow, particleMovement), 1, U32 },
            { "ParticleTexSlots", offsetof(LiquidTypeRow, particleTexSlots), 1, U32 },
            { "MaterialID", offsetof(LiquidTypeRow, materialId), 1, U32 },
            { "MinimapStaticCol", offsetof(LiquidTypeRow, minimapColor), 1, U32 },
            { "FrameCountTexture", offsetof(LiquidTypeRow, frameCount), 6, U32 },
            { "Color", offsetof(LiquidTypeRow, color), 3, U32 },
            { "Float", offsetof(LiquidTypeRow, floats), 38, F32 },
            { "Int", offsetof(LiquidTypeRow, ints), 4, U32 },
            { "Coefficient", offsetof(LiquidTypeRow, coefficients), 4, F32 },
        };
        return COLUMNS;
    }

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&LiquidTypeRow::id),
            &LiquidTypeRow::name,
            &LiquidTypeRow::flags,
            &LiquidTypeRow::soundBank,
            &LiquidTypeRow::soundId,
            &LiquidTypeRow::spellId,
            &LiquidTypeRow::maxDarkenDepth,
            &LiquidTypeRow::fogDarkenIntensity,
            &LiquidTypeRow::ambDarkenIntensity,
            &LiquidTypeRow::dirDarkenIntensity,
            &LiquidTypeRow::lightId,
            &LiquidTypeRow::particleScale,
            &LiquidTypeRow::particleMovement,
            &LiquidTypeRow::particleTexSlots,
            &LiquidTypeRow::materialId,
            &LiquidTypeRow::texture,
            Formats::FirstOf<2>(&LiquidTypeRow::color),
            Formats::FirstOf<18>(&LiquidTypeRow::floats),
            &LiquidTypeRow::ints);
    }
};

/** A liquid as a tile of the newer maps names it: a kind of liquid and how it flows. The 3.3.5 client has no such table. */
struct LiquidObjectRow {
    static constexpr Formats::TableFiles FILES = { .newer = "LiquidObject", .with = "LiquidType" };

    uint32_t id = 0;
    float flowDirection = 0.0f;
    float flowSpeed = 0.0f;
    uint32_t liquidTypeId = 0;
    uint32_t fishable = 0;
    uint32_t reflection = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(LiquidObjectRow, id), 1, U32 },
            { "FlowDirection", offsetof(LiquidObjectRow, flowDirection), 1, F32 },
            { "FlowSpeed", offsetof(LiquidObjectRow, flowSpeed), 1, F32 },
            { "LiquidTypeID", offsetof(LiquidObjectRow, liquidTypeId), 1, U32 },
            { "Fishable", offsetof(LiquidObjectRow, fishable), 1, U32 },
            { "Reflection", offsetof(LiquidObjectRow, reflection), 1, U32 },
        };
        return COLUMNS;
    }
};

/** How the surface of a kind of liquid is drawn: what its vertices hold. */
struct LiquidMaterialRow {
    static constexpr Formats::TableFiles FILES = { .stock = "LiquidMaterial", .newer = "LiquidMaterial", .with = "LiquidType", .neededBy = "LiquidType" };

    /// Of flags: the liquid is there for the eye alone, as a fog is. No row of the 3.3.5 file has it.
    static constexpr uint32_t FLAG_SEEN_ONLY = 0x2;

    uint32_t id = 0;
    uint32_t flags = 0;
    int32_t vertexFormat = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(LiquidMaterialRow, id), 1, U32 },
            { "Flags", offsetof(LiquidMaterialRow, flags), 1, U32 },
            { "LVF", offsetof(LiquidMaterialRow, vertexFormat), 1, I32 },
        };
        return COLUMNS;
    }

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&LiquidMaterialRow::id),
            &LiquidMaterialRow::vertexFormat,
            &LiquidMaterialRow::flags);
    }
};
