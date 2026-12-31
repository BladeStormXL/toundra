#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/formats/tables/NewerRows.h"

/**
 * The rows of the tables that say what an item looks like on a newer body, each as its newer file (.db2) has it.
 * ItemLooks.h follows them. The 3.3.5 file of the same name (ItemDisplayInfo) is read by itself, for the 3.3.5 bodies:
 * nothing goes from one to the other. What is held in a hand is the same on every body, and has its newer model on all.
 *
 * What these tables say of the glow of weapons, of the way they are carried and of the interface has no reader and is not
 * read. Nor is the colour of the particles: it is a row of a newer table the data does not have, and its number means something
 * else in the 3.3.5 one.
 */

/** A look of an item. */
struct ItemDisplayRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ItemDisplayInfo", .with = "ChrModel" };
    static constexpr uint32_t MODELS = 2;
    static constexpr uint32_t GROUPS = 6;

    /// ModelType of a model that is worn as a piece of the body and moves with its bones.
    static constexpr int32_t PIECE = 1;

    uint32_t id = 0;
    /// The bits of ItemDisplayInfoRec::DISPLAY_FLAGS.
    uint32_t flags = 0;
    /// The files ModelFileRow gives these numbers. Shoulders: the left one, then the right one.
    uint32_t models[MODELS] = {};
    /// The texture of each model. Of a cape, which has no model: its own.
    uint32_t materials[MODELS] = {};
    /// HelmetGeosetRow::helmetId, for a man and for a woman.
    uint32_t helmetHides[2] = {};
    int8_t modelTypes[MODELS] = {};
    // Meshes: a group has less than 100 of them.
    /// The meshes the body shows. Which group each number is of depends on the slot.
    int8_t groups[GROUPS] = {};
    /// The meshes the models show.
    int8_t attachmentGroups[GROUPS] = {};
    /// The mesh of the buckle of a belt; 0: attachmentGroups says it.
    int8_t geosetOverride = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(ItemDisplayRow, id), 1, U32 },
            { "GeosetGroupOverride", offsetof(ItemDisplayRow, geosetOverride), 1, I32, 1 },
            { "Flags", offsetof(ItemDisplayRow, flags), 1, U32 },
            { "ModelResourcesID", offsetof(ItemDisplayRow, models), MODELS, U32 },
            { "ModelMaterialResourcesID", offsetof(ItemDisplayRow, materials), MODELS, U32 },
            { "ModelType", offsetof(ItemDisplayRow, modelTypes), MODELS, I32, 1 },
            { "GeosetGroup", offsetof(ItemDisplayRow, groups), GROUPS, I32, 1 },
            { "AttachmentGeosetGroup", offsetof(ItemDisplayRow, attachmentGroups), GROUPS, I32, 1 },
            { "HelmetGeosetVis", offsetof(ItemDisplayRow, helmetHides), 2, U32 },
        };
        return COLUMNS;
    }
};

/** A texture a look paints on a part of the body. */
struct ItemBodyTextureRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ItemDisplayInfoMaterialRes", .with = "ItemDisplayInfo", .neededBy = "ItemDisplayInfo" };

    uint32_t id = 0;
    uint32_t displayId = 0;
    /// COMPONENT_SECTIONS, without its two parts of the head: 0 to 7, in the order of the textures of a 3.3.5 look.
    uint32_t section = 0;
    /// TextureFileRow::material.
    uint32_t material = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(ItemBodyTextureRow, id), 1, U32 },
            { "ItemDisplayInfoID", offsetof(ItemBodyTextureRow, displayId), 1, U32 },
            { "ComponentSection", offsetof(ItemBodyTextureRow, section), 1, U32 },
            { "MaterialResourcesID", offsetof(ItemBodyTextureRow, material), 1, U32 },
        };
        return COLUMNS;
    }
};

/** A texture a look gives one of its models. */
struct ItemModelTextureRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ItemDisplayInfoModelMatRes", .with = "ItemDisplayInfo", .neededBy = "ItemDisplayInfo" };

    uint32_t id = 0;
    uint32_t displayId = 0;
    /// TextureFileRow::material.
    uint32_t material = 0;
    /// The kind of texture of the model.
    uint16_t type = 0;
    /// Which of ItemDisplayRow::models.
    uint16_t model = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(ItemModelTextureRow, id), 1, U32 },
            { "ItemDisplayInfoID", offsetof(ItemModelTextureRow, displayId), 1, U32 },
            { "MaterialResourcesID", offsetof(ItemModelTextureRow, material), 1, U32 },
            { "TextureType", offsetof(ItemModelTextureRow, type), 1, U32, 2 },
            { "ModelIndex", offsetof(ItemModelTextureRow, model), 1, U32, 2 },
        };
        return COLUMNS;
    }
};

/** Who a file of a model of items is made for. */
struct ItemModelWearerRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ComponentModelFileData", .with = "ItemDisplayInfo", .neededBy = "ItemDisplayInfo" };

    /// The file.
    uint32_t id = 0;
    /// 0 a man, 1 a woman, any other number both.
    uint32_t sexId = 0;
    /// 0: every one.
    uint32_t classId = 0;
    uint32_t raceId = 0;
    /// Of shoulders: 0 the left one, 1 the right one. -1: it does not matter.
    int32_t place = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(ItemModelWearerRow, id), 1, U32 },
            { "GenderIndex", offsetof(ItemModelWearerRow, sexId), 1, U32 },
            { "ClassID", offsetof(ItemModelWearerRow, classId), 1, U32 },
            { "RaceID", offsetof(ItemModelWearerRow, raceId), 1, U32 },
            { "PositionIndex", offsetof(ItemModelWearerRow, place), 1, I32 },
        };
        return COLUMNS;
    }
};

/** Who a file of a texture of items is made for. */
struct ItemTextureWearerRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ComponentTextureFileData", .with = "ItemDisplayInfo", .neededBy = "ItemDisplayInfo" };

    /// The file.
    uint32_t id = 0;
    /// As those of ItemModelWearerRow.
    uint32_t sexId = 0;
    uint32_t classId = 0;
    uint32_t raceId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(ItemTextureWearerRow, id), 1, U32 },
            { "GenderIndex", offsetof(ItemTextureWearerRow, sexId), 1, U32 },
            { "ClassID", offsetof(ItemTextureWearerRow, classId), 1, U32 },
            { "RaceID", offsetof(ItemTextureWearerRow, raceId), 1, U32 },
        };
        return COLUMNS;
    }
};

/** A file of a model. */
struct ModelFileRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ModelFileData", .with = "ItemDisplayInfo", .neededBy = "ItemDisplayInfo" };

    /// The number of the file.
    uint32_t id = 0;
    /// The box of the model: the least x, y and z, then the greatest.
    float box[6] = {};
    /// The number the looks of items name.
    uint32_t model = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "FileDataID", offsetof(ModelFileRow, id), 1, U32 },
            { "GeoBox", offsetof(ModelFileRow, box), 6, F32 },
            { "ModelResourcesID", offsetof(ModelFileRow, model), 1, U32 },
        };
        return COLUMNS;
    }
};

/** An appearance an item may have: what a player collects. */
struct ItemAppearanceRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ItemAppearance", .with = "ItemDisplayInfo" };

    uint32_t id = 0;
    /// ItemDisplayRow.
    uint32_t displayId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(ItemAppearanceRow, id), 1, U32 },
            { "ItemDisplayInfoID", offsetof(ItemAppearanceRow, displayId), 1, U32 },
        };
        return COLUMNS;
    }
};

/** One of the appearances of an item. */
struct ItemModifiedAppearanceRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ItemModifiedAppearance", .with = "ItemAppearance" };

    uint32_t id = 0;
    uint32_t itemId = 0;
    /// 0: the plain one. The others are those of the harder dungeons and of what an artisan makes of it.
    uint32_t modifier = 0;
    uint32_t appearanceId = 0;
    uint32_t order = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(ItemModifiedAppearanceRow, id), 1, U32 },
            { "ItemID", offsetof(ItemModifiedAppearanceRow, itemId), 1, U32 },
            { "ItemAppearanceModifierID", offsetof(ItemModifiedAppearanceRow, modifier), 1, U32 },
            { "ItemAppearanceID", offsetof(ItemModifiedAppearanceRow, appearanceId), 1, U32 },
            { "OrderIndex", offsetof(ItemModifiedAppearanceRow, order), 1, U32 },
        };
        return COLUMNS;
    }
};

/** A race whose items are those of another one when it has none of its own. */
struct ItemRaceRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ChrRaces", .with = "ItemDisplayInfo", .neededBy = "ItemDisplayInfo" };

    uint32_t id = 0;
    /// The race whose models and whose textures it takes, for a man and for a woman. 0 or less: none.
    int32_t maleModelRace = 0;
    int32_t femaleModelRace = 0;
    int32_t maleTextureRace = 0;
    int32_t femaleTextureRace = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(ItemRaceRow, id), 1, U32 },
            { "MaleModelFallbackRaceID", offsetof(ItemRaceRow, maleModelRace), 1, I32 },
            { "FemaleModelFallbackRaceID", offsetof(ItemRaceRow, femaleModelRace), 1, I32 },
            { "MaleTextureFallbackRaceID", offsetof(ItemRaceRow, maleTextureRace), 1, I32 },
            { "FemaleTextureFallbackRaceID", offsetof(ItemRaceRow, femaleTextureRace), 1, I32 },
        };
        return COLUMNS;
    }
};
