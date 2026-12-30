#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/core/files/FileKey.h"
#include "engine/formats/tables/NewerRows.h"
#include "engine/formats/tables/StockRows.h"
#include "engine/formats/tables/TableFiles.h"

/**
 * The rows of the tables of creatures, each filled from the 3.3.5 file (.dbc) or from the newer one (.db2), from its
 * own fields. A row is as its file has it: a member its file has no column for keeps the value written below, and
 * nothing of a row of the other file is put into it. CreatureLooks.h says which row an id means and how the game
 * reads these rows.
 *
 * Two members can say one thing in two ways: a file by its path in the 3.3.5 row, by its number in the newer one.
 *
 * A column of the newer file that names a row of a newer table the data does not have is not read: the blood, the
 * footprints and the camera shakes of a model, the blood and the particle colours of a display. Their ids are those
 * of the newer tables, and mean something else in the 3.3.5 ones; the members here are those of the 3.3.5 file, and
 * stay 0 in a newer row. The sounds are read apart (newerSoundId).
 */

/** A model of creature: its file, its size and what it collides with. */
struct CreatureModelRow {
    static constexpr Formats::TableFiles FILES = { .stock = "CreatureModelData", .newer = "CreatureModelData", .with = "CreatureDisplayInfo", .neededBy = "CreatureDisplayInfo" };

    enum MODEL_FLAGS : uint32_t {
        NO_FOOTPRINT_PARTICLES = 0x1,
        NO_BREATH_PARTICLES = 0x2,
        IS_PLAYER_MODEL = 0x4,
        NO_TORSO_SPLIT = 0x8,
        /// It hides the effects of spells bound to a hand too.
        NO_ATTACHED_WEAPONS = 0x10,
        NO_FOOTPRINT_TRAIL_TEXTURES = 0x20,
        DISABLE_HIGHLIGHT = 0x40,
        CAN_MOUNT_WHILE_TRANSFORMED = 0x80,
        FORCE_PROJECTED_TEXTURES = 0x200,
        CAN_JUMP_IN_PLACE_AS_MOUNT = 0x400,
    };

    uint32_t id = 0;
    /// The box of the model: the least x, y and z, then the greatest.
    float geoBox[6] = {};
    uint32_t flags = 0; ///< of MODEL_FLAGS
    /// The model, by FileDataID, in a newer file; 0 in a 3.3.5 one, which names it by `modelName`. CreatureLooks::Load writes 0 for a
    /// file that is not there.
    uint32_t file = 0;
    /// The path of the model in a 3.3.5 file, 259 bytes at most; empty in a newer one.
    const char* modelName = "";
    float footprintTextureLength = 0.0f;
    float footprintTextureWidth = 0.0f;
    float footprintParticleScale = 0.0f;
    int32_t sizeClass = 0;
    float collisionWidth = 0.0f;
    float collisionHeight = 0.0f;
    float worldEffectScale = 0.0f;
    float attachedEffectScale = 0.0f;
    float modelScale = 0.0f;
    float missileCollisionRadius = 0.0f;
    float missileCollisionPush = 0.0f;
    float missileCollisionRaise = 0.0f;
    float mountHeight = 0.0f;
    /// A factor for the size of the model as a tamed pet. Only a newer file has it, and some of its rows say 0.
    float tamedPetScale = 1.0f;
    /// Rows of the 3.3.5 tables, which the 3.3.5 file alone gives.
    int32_t bloodId = 0;
    int32_t footprintTextureId = 0;
    int32_t foleyMaterialId = 0;
    int32_t footstepShakeSize = 0;
    int32_t deathThudShakeSize = 0;
    int32_t soundId = 0;
    /// The sounds of the model as a newer file names them: a row of its own table of sounds, which keeps the ids of
    /// the rows the 3.3.5 table has. 0 in a 3.3.5 file.
    uint32_t newerSoundId = 0;

    /** What to open for the model, whichever file the row is of. */
    FileKey File() const { return this->file ? FileKey(this->file) : FileKey(this->modelName); }

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CreatureModelRow, id), 1, U32 },
            { "GeoBox", offsetof(CreatureModelRow, geoBox), 6, F32 },
            { "Flags", offsetof(CreatureModelRow, flags), 1, U32 },
            { "FileDataID", offsetof(CreatureModelRow, file), 1, U32 },
            { "FootprintTextureLength", offsetof(CreatureModelRow, footprintTextureLength), 1, F32 },
            { "FootprintTextureWidth", offsetof(CreatureModelRow, footprintTextureWidth), 1, F32 },
            { "FootprintParticleScale", offsetof(CreatureModelRow, footprintParticleScale), 1, F32 },
            { "SoundID", offsetof(CreatureModelRow, newerSoundId), 1, U32 },
            { "SizeClass", offsetof(CreatureModelRow, sizeClass), 1, I32 },
            { "CollisionWidth", offsetof(CreatureModelRow, collisionWidth), 1, F32 },
            { "CollisionHeight", offsetof(CreatureModelRow, collisionHeight), 1, F32 },
            { "WorldEffectScale", offsetof(CreatureModelRow, worldEffectScale), 1, F32 },
            { "AttachedEffectScale", offsetof(CreatureModelRow, attachedEffectScale), 1, F32 },
            { "ModelScale", offsetof(CreatureModelRow, modelScale), 1, F32 },
            { "MissileCollisionRadius", offsetof(CreatureModelRow, missileCollisionRadius), 1, F32 },
            { "MissileCollisionPush", offsetof(CreatureModelRow, missileCollisionPush), 1, F32 },
            { "MissileCollisionRaise", offsetof(CreatureModelRow, missileCollisionRaise), 1, F32 },
            { "MountHeight", offsetof(CreatureModelRow, mountHeight), 1, F32 },
            { "TamedPetBaseScale", offsetof(CreatureModelRow, tamedPetScale), 1, F32 },
        };
        return COLUMNS;
    }

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&CreatureModelRow::id),
            &CreatureModelRow::flags,
            &CreatureModelRow::modelName,
            &CreatureModelRow::sizeClass,
            &CreatureModelRow::modelScale,
            &CreatureModelRow::bloodId,
            &CreatureModelRow::footprintTextureId,
            &CreatureModelRow::footprintTextureLength,
            &CreatureModelRow::footprintTextureWidth,
            &CreatureModelRow::footprintParticleScale,
            &CreatureModelRow::foleyMaterialId,
            &CreatureModelRow::footstepShakeSize,
            &CreatureModelRow::deathThudShakeSize,
            &CreatureModelRow::soundId,
            &CreatureModelRow::collisionWidth,
            &CreatureModelRow::collisionHeight,
            &CreatureModelRow::mountHeight,
            &CreatureModelRow::geoBox,
            &CreatureModelRow::worldEffectScale,
            &CreatureModelRow::attachedEffectScale,
            &CreatureModelRow::missileCollisionRadius,
            &CreatureModelRow::missileCollisionPush,
            &CreatureModelRow::missileCollisionRaise);
    }
};

/** A look of creature: a model, its textures, its size. */
struct CreatureDisplayRow {
    static constexpr Formats::TableFiles FILES = { .stock = "CreatureDisplayInfo", .newer = "CreatureDisplayInfo" };
    static constexpr uint32_t TEXTURES = 4;
    static constexpr uint32_t STOCK_TEXTURES = 3;

    uint32_t id = 0;
    /// A CreatureModelData row.
    uint32_t modelId = 0;
    int32_t sizeClass = 0;
    float modelScale = 0.0f;
    uint32_t modelAlpha = 0;
    /// A CreatureDisplayInfoExtra row, of the tables of the file the row comes from: a creature made like the character
    /// of a player.
    int32_t extendedDisplayInfoId = 0;
    /// The picture of the portrait, by FileDataID, in a newer file; 0: none, or CreatureLooks::Load found that it is not there.
    uint32_t portraitTextureFile = 0;
    /// The textures the model leaves to its display, by FileDataID, in a newer file; 0: none.
    uint32_t textureFile[TEXTURES] = {};
    /// The same textures in a 3.3.5 file: the name of a file in the folder of the model, without its extension.
    const char* textureVariation[STOCK_TEXTURES] = { "", "", "" };
    /// The portrait in a 3.3.5 file: the name of a picture of the folder of the icons, without its extension.
    const char* portraitTextureName = "";
    /// The groups of meshes shown, four bits for each of the first eight, in a 3.3.5 file. The newer file has a table
    /// for it (CreatureDisplayGeosetRow).
    int32_t creatureGeosetData = 0;
    /// Rows of the 3.3.5 tables, which the 3.3.5 file alone gives.
    int32_t soundId = 0;
    int32_t bloodId = 0;
    int32_t npcSoundId = 0;
    int32_t particleColorId = 0;
    int32_t objectEffectPackageId = 0;
    /// The sounds of the look as a newer file names them, as CreatureModelRow::newerSoundId. 0: those of the model.
    uint32_t newerSoundId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CreatureDisplayRow, id), 1, U32 },
            { "ModelID", offsetof(CreatureDisplayRow, modelId), 1, U32 },
            { "SoundID", offsetof(CreatureDisplayRow, newerSoundId), 1, U32 },
            { "SizeClass", offsetof(CreatureDisplayRow, sizeClass), 1, I32 },
            { "CreatureModelScale", offsetof(CreatureDisplayRow, modelScale), 1, F32 },
            { "CreatureModelAlpha", offsetof(CreatureDisplayRow, modelAlpha), 1, U32 },
            { "ExtendedDisplayInfoID", offsetof(CreatureDisplayRow, extendedDisplayInfoId), 1, I32 },
            { "PortraitTextureFileDataID", offsetof(CreatureDisplayRow, portraitTextureFile), 1, U32 },
            { "TextureVariationFileDataID", offsetof(CreatureDisplayRow, textureFile), TEXTURES, U32 },
        };
        return COLUMNS;
    }

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&CreatureDisplayRow::id),
            &CreatureDisplayRow::modelId,
            &CreatureDisplayRow::soundId,
            &CreatureDisplayRow::extendedDisplayInfoId,
            &CreatureDisplayRow::modelScale,
            &CreatureDisplayRow::modelAlpha,
            &CreatureDisplayRow::textureVariation,
            &CreatureDisplayRow::portraitTextureName,
            &CreatureDisplayRow::sizeClass,
            &CreatureDisplayRow::bloodId,
            &CreatureDisplayRow::npcSoundId,
            &CreatureDisplayRow::particleColorId,
            &CreatureDisplayRow::creatureGeosetData,
            &CreatureDisplayRow::objectEffectPackageId);
    }
};

/** One group of meshes a display shows of its model: the group (index + 1) * 100, and which mesh of it. */
struct CreatureDisplayGeosetRow {
    static constexpr Formats::TableFiles FILES = { .newer = "CreatureDisplayInfoGeosetData", .with = "CreatureDisplayInfo", .neededBy = "CreatureDisplayInfo" };

    uint32_t id = 0;
    /// The CreatureDisplayInfo row it belongs to.
    uint32_t displayId = 0;
    uint32_t index = 0;
    uint32_t value = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CreatureDisplayGeosetRow, id), 1, U32 },
            { "CreatureDisplayInfoID", offsetof(CreatureDisplayGeosetRow, displayId), 1, U32 },
            { "GeosetIndex", offsetof(CreatureDisplayGeosetRow, index), 1, U32 },
            { "GeosetValue", offsetof(CreatureDisplayGeosetRow, value), 1, U32 },
        };
        return COLUMNS;
    }
};
