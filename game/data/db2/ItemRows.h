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
    static constexpr Formats::TableFiles FILES = { .newer = "ItemDisplayInfo", .layout = 0x9F3AB8A9, .with = "ChrModel" };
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
            { offsetof(ItemDisplayRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(ItemDisplayRow, geosetOverride), 0, 1, I32, 0, 1 },
            { offsetof(ItemDisplayRow, flags), 9, 1, U32 },
            { offsetof(ItemDisplayRow, models), 10, MODELS, U32 },
            { offsetof(ItemDisplayRow, materials), 11, MODELS, U32 },
            { offsetof(ItemDisplayRow, modelTypes), 12, MODELS, I32, 0, 1 },
            { offsetof(ItemDisplayRow, groups), 13, GROUPS, I32, 0, 1 },
            { offsetof(ItemDisplayRow, attachmentGroups), 14, GROUPS, I32, 0, 1 },
            { offsetof(ItemDisplayRow, helmetHides), 15, 2, U32 },
        };
        return COLUMNS;
    }
};

/** A texture a look paints on a part of the body. */
struct ItemBodyTextureRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ItemDisplayInfoMaterialRes", .layout = 0xAA462C0E, .with = "ItemDisplayInfo" };

    uint32_t id = 0;
    uint32_t displayId = 0;
    /// COMPONENT_SECTIONS, without its two parts of the head: 0 to 7, in the order of the textures of a 3.3.5 look.
    uint32_t section = 0;
    /// TextureFileRow::material.
    uint32_t material = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(ItemBodyTextureRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(ItemBodyTextureRow, displayId), Formats::COLUMN_PARENT, 1, U32 },
            { offsetof(ItemBodyTextureRow, section), 0, 1, U32, 8 },
            { offsetof(ItemBodyTextureRow, material), 1, 1, U32 },
        };
        return COLUMNS;
    }
};

/** A texture a look gives one of its models. */
struct ItemModelTextureRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ItemDisplayInfoModelMatRes", .layout = 0x52510D63, .with = "ItemDisplayInfo" };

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
            { offsetof(ItemModelTextureRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(ItemModelTextureRow, displayId), Formats::COLUMN_PARENT, 1, U32 },
            { offsetof(ItemModelTextureRow, material), 0, 1, U32 },
            { offsetof(ItemModelTextureRow, type), 1, 1, U32, 0, 2 },
            { offsetof(ItemModelTextureRow, model), 2, 1, U32, 0, 2 },
        };
        return COLUMNS;
    }
};

/** Who a file of a model of items is made for. */
struct ItemModelWearerRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ComponentModelFileData", .layout = 0xAD90D87A, .with = "ItemDisplayInfo" };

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
            { offsetof(ItemModelWearerRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(ItemModelWearerRow, sexId), 0, 1, U32 },
            { offsetof(ItemModelWearerRow, classId), 1, 1, U32 },
            { offsetof(ItemModelWearerRow, raceId), 2, 1, U32 },
            { offsetof(ItemModelWearerRow, place), 3, 1, I32 },
        };
        return COLUMNS;
    }
};

/** Who a file of a texture of items is made for. */
struct ItemTextureWearerRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ComponentTextureFileData", .layout = 0xB32B030A, .with = "ItemDisplayInfo" };

    /// The file.
    uint32_t id = 0;
    /// As those of ItemModelWearerRow.
    uint32_t sexId = 0;
    uint32_t classId = 0;
    uint32_t raceId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(ItemTextureWearerRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(ItemTextureWearerRow, sexId), 0, 1, U32 },
            { offsetof(ItemTextureWearerRow, classId), 1, 1, U32 },
            { offsetof(ItemTextureWearerRow, raceId), 2, 1, U32 },
        };
        return COLUMNS;
    }
};

/** A file of a model. */
struct ModelFileRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ModelFileData", .layout = 0x2AE4E788, .with = "ItemDisplayInfo" };

    uint32_t id = 0;
    /// The box of the model: the least x, y and z, then the greatest.
    float box[6] = {};
    uint32_t file = 0;
    /// The number the looks of items name.
    uint32_t model = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(ModelFileRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(ModelFileRow, box), 0, 6, F32 },
            { offsetof(ModelFileRow, file), 1, 1, U32 },
            { offsetof(ModelFileRow, model), 4, 1, U32 },
        };
        return COLUMNS;
    }
};

/** An appearance an item may have: what a player collects. */
struct ItemAppearanceRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ItemAppearance", .layout = 0x481C4281, .with = "ItemDisplayInfo" };

    uint32_t id = 0;
    /// ItemDisplayRow.
    uint32_t displayId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(ItemAppearanceRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(ItemAppearanceRow, displayId), 1, 1, U32 },
        };
        return COLUMNS;
    }
};

/** One of the appearances of an item. */
struct ItemModifiedAppearanceRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ItemModifiedAppearance", .layout = 0x03A6C979, .with = "ItemDisplayInfo" };

    uint32_t id = 0;
    uint32_t itemId = 0;
    /// 0: the plain one. The others are those of the harder dungeons and of what an artisan makes of it.
    uint32_t modifier = 0;
    uint32_t appearanceId = 0;
    uint32_t order = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(ItemModifiedAppearanceRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(ItemModifiedAppearanceRow, itemId), 1, 1, U32 },
            { offsetof(ItemModifiedAppearanceRow, modifier), 2, 1, U32 },
            { offsetof(ItemModifiedAppearanceRow, appearanceId), 3, 1, U32 },
            { offsetof(ItemModifiedAppearanceRow, order), 4, 1, U32 },
        };
        return COLUMNS;
    }
};

/** A race whose items are those of another one when it has none of its own. */
struct ItemRaceRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ChrRaces", .layout = 0x4F44C796, .with = "ItemDisplayInfo" };

    uint32_t id = 0;
    /// The race whose models and whose textures it takes, for a man and for a woman. 0 or less: none.
    int32_t maleModelRace = 0;
    int32_t femaleModelRace = 0;
    int32_t maleTextureRace = 0;
    int32_t femaleTextureRace = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(ItemRaceRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(ItemRaceRow, maleModelRace), 41, 1, I32, 8 },
            { offsetof(ItemRaceRow, femaleModelRace), 43, 1, I32, 8 },
            { offsetof(ItemRaceRow, maleTextureRace), 45, 1, I32, 8 },
            { offsetof(ItemRaceRow, femaleTextureRace), 47, 1, I32, 8 },
        };
        return COLUMNS;
    }
};
