#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/formats/tables/NewerRows.h"
#include "engine/formats/tables/StockRows.h"
#include "engine/formats/tables/TableFiles.h"

/**
 * The rows of the tables that say how a character looks, each as its newer file (.db2) has it. The 3.3.5 client has no
 * file for them: what CharSections, CharHairGeosets and CharacterFacialHairStyles say of a character in 3.3.5 is said
 * here by choices. A model of character has options (skin colour, hair style), an option has choices, and a choice has
 * elements: the meshes it shows, the textures it lays on the character. CharacterLooks.h follows the rows from one table to the
 * other.
 *
 * CreatureExtraRow alone is filled from both files, each row from its own file, as the rows of CreatureRows.h.
 *
 * Without the tables of its bones, of its extra models, of its other bodies, of the meshes an item changes and of what a helmet hides, a
 * character is drawn without these; without CreatureDisplayInfoOption a creature takes the first choices. Without any other it would lack
 * a part of itself, or be another one: the characters are then those of the 3.3.5 files.
 *
 * A column that no reader follows is not read.
 */

/** Which model a race has for a sex. */
struct CharacterRaceModelRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ChrRaceXChrModel", .with = "ChrModel", .neededBy = "ChrModel" };

    uint32_t id = 0;
    uint32_t raceId = 0;
    /// A ChrModel row.
    uint32_t modelId = 0;
    uint32_t sexId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CharacterRaceModelRow, id), 1, U32 },
            { "ChrRacesID", offsetof(CharacterRaceModelRow, raceId), 1, U32 },
            { "ChrModelID", offsetof(CharacterRaceModelRow, modelId), 1, U32 },
            { "Sex", offsetof(CharacterRaceModelRow, sexId), 1, U32 },
        };
        return COLUMNS;
    }
};

/** A model of character. */
struct CharacterModelRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ChrModel", .with = "CreatureDisplayInfo" };

    enum FLAGS : uint32_t {
        /// The race has feet no boot covers: its feet keep their skin.
        BARE_FEET = 0x1,
    };

    uint32_t id = 0;
    uint32_t sexId = 0;
    /// The CreatureDisplayInfo row of the model, of the newer file.
    uint32_t displayId = 0;
    /// The CharComponentTextureLayouts row of its textures.
    uint32_t layoutId = 0;
    uint32_t flags = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CharacterModelRow, id), 1, U32 },
            { "Sex", offsetof(CharacterModelRow, sexId), 1, U32 },
            { "DisplayID", offsetof(CharacterModelRow, displayId), 1, U32 },
            { "CharComponentTextureLayoutID", offsetof(CharacterModelRow, layoutId), 1, U32 },
            { "Flags", offsetof(CharacterModelRow, flags), 1, U32 },
        };
        return COLUMNS;
    }
};

/** One layer of a texture that is put together for a model, laid in the order of `layer`. */
struct CharacterLayerRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ChrModelTextureLayer", .with = "ChrModel", .neededBy = "ChrModel" };

    /// The targets that depend on what the character wears.
    enum TARGETS : uint32_t {
        UNDERWEAR_LEGS = 13,
        UNDERWEAR_TORSO = 14,
    };

    uint32_t id = 0;
    /// The layout it belongs to.
    uint32_t layoutId = 0;
    /// The kind of texture of the model it is laid on: the numbers of M2TEXTURETYPE, and those the newer models add.
    uint32_t textureType = 0;
    uint32_t layer = 0;
    /// CharacterBlend.
    uint32_t blendMode = 0;
    /// The rectangles of the layout it covers, one bit for each CharacterRectangleRow::section; -1: the whole texture.
    int32_t sections = 0;
    /// What a choice names to lay its texture here: CharacterMaterialRow::target. The second one is 0 everywhere.
    uint32_t targets[2] = {};

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CharacterLayerRow, id), 1, U32 },
            { "CharComponentTextureLayoutsID", offsetof(CharacterLayerRow, layoutId), 1, U32 },
            { "TextureType", offsetof(CharacterLayerRow, textureType), 1, U32 },
            { "Layer", offsetof(CharacterLayerRow, layer), 1, U32 },
            { "BlendMode", offsetof(CharacterLayerRow, blendMode), 1, U32 },
            { "TextureSectionTypeBitMask", offsetof(CharacterLayerRow, sections), 1, I32 },
            { "ChrModelTextureTargetID", offsetof(CharacterLayerRow, targets), 2, U32 },
        };
        return COLUMNS;
    }
};

/** The size of the skin of a model. */
struct CharacterLayoutRow {
    static constexpr Formats::TableFiles FILES = { .newer = "CharComponentTextureLayouts", .with = "ChrModel", .neededBy = "ChrModel" };

    uint32_t id = 0;
    uint32_t width = 0;
    uint32_t height = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CharacterLayoutRow, id), 1, U32 },
            { "Width", offsetof(CharacterLayoutRow, width), 1, U32 },
            { "Height", offsetof(CharacterLayoutRow, height), 1, U32 },
        };
        return COLUMNS;
    }
};

/** One rectangle of the skin of a model. */
struct CharacterRectangleRow {
    static constexpr Formats::TableFiles FILES = { .newer = "CharComponentTextureSections", .with = "ChrModel", .neededBy = "ChrModel" };

    uint32_t id = 0;
    uint32_t layoutId = 0;
    /// The part of the body: 0 to 7 are those of COMPONENT_SECTIONS, 9 and above the face and what is beside it.
    uint32_t section = 0;
    int32_t x = 0;
    int32_t y = 0;
    int32_t width = 0;
    int32_t height = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CharacterRectangleRow, id), 1, U32 },
            { "CharComponentTextureLayoutID", offsetof(CharacterRectangleRow, layoutId), 1, U32 },
            { "SectionType", offsetof(CharacterRectangleRow, section), 1, U32 },
            { "X", offsetof(CharacterRectangleRow, x), 1, I32 },
            { "Y", offsetof(CharacterRectangleRow, y), 1, I32 },
            { "Width", offsetof(CharacterRectangleRow, width), 1, I32 },
            { "Height", offsetof(CharacterRectangleRow, height), 1, I32 },
        };
        return COLUMNS;
    }
};

/** Something that can be chosen for a model: its skin, its hair, its beard. */
struct CharacterOptionRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ChrCustomizationOption", .with = "ChrModel", .neededBy = "ChrModel" };

    uint32_t id = 0;
    uint32_t modelId = 0;
    uint32_t order = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CharacterOptionRow, id), 1, U32 },
            { "ChrModelID", offsetof(CharacterOptionRow, modelId), 1, U32 },
            { "OrderIndex", offsetof(CharacterOptionRow, order), 1, U32 },
        };
        return COLUMNS;
    }
};

/** One value of an option. */
struct CharacterChoiceRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ChrCustomizationChoice", .with = "ChrModel", .neededBy = "ChrModel" };

    uint32_t id = 0;
    uint32_t optionId = 0;
    /// What it asks for: a CharacterRequirementRow; 0: nothing.
    uint32_t requirementId = 0;
    uint32_t order = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CharacterChoiceRow, id), 1, U32 },
            { "ChrCustomizationOptionID", offsetof(CharacterChoiceRow, optionId), 1, U32 },
            { "ChrCustomizationReqID", offsetof(CharacterChoiceRow, requirementId), 1, U32 },
            { "OrderIndex", offsetof(CharacterChoiceRow, order), 1, U32 },
        };
        return COLUMNS;
    }
};

/** One thing a choice does to the character. Each member but the first two names a row of a table, 0 for none. */
struct CharacterElementRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ChrCustomizationElement", .with = "ChrModel", .neededBy = "ChrModel" };

    uint32_t id = 0;
    uint32_t choiceId = 0;
    /// It is done only beside this other choice; 0: always.
    uint32_t relatedChoiceId = 0;
    uint32_t geosetId = 0;
    uint32_t skinnedModelId = 0;
    uint32_t materialId = 0;
    uint32_t boneSetId = 0;
    /// Another body in place of the one of the model: CharacterBodyRow.
    uint32_t bodyId = 0;
    /// A change of the meshes of what the character wears.
    uint32_t itemGeosetId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CharacterElementRow, id), 1, U32 },
            { "ChrCustomizationChoiceID", offsetof(CharacterElementRow, choiceId), 1, U32 },
            { "RelatedChrCustomizationChoiceID", offsetof(CharacterElementRow, relatedChoiceId), 1, U32 },
            { "ChrCustomizationGeosetID", offsetof(CharacterElementRow, geosetId), 1, U32 },
            { "ChrCustomizationSkinnedModelID", offsetof(CharacterElementRow, skinnedModelId), 1, U32 },
            { "ChrCustomizationMaterialID", offsetof(CharacterElementRow, materialId), 1, U32 },
            { "ChrCustomizationBoneSetID", offsetof(CharacterElementRow, boneSetId), 1, U32 },
            { "ChrCustomizationCondModelID", offsetof(CharacterElementRow, bodyId), 1, U32 },
            { "ChrCustItemGeoModifyID", offsetof(CharacterElementRow, itemGeosetId), 1, U32 },
        };
        return COLUMNS;
    }
};

/** A mesh a choice shows: the mesh group * 100 + mesh, alone of its group. */
struct CharacterGeosetRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ChrCustomizationGeoset", .with = "ChrModel", .neededBy = "ChrModel" };

    uint32_t id = 0;
    uint32_t group = 0;
    uint32_t mesh = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CharacterGeosetRow, id), 1, U32 },
            { "GeosetType", offsetof(CharacterGeosetRow, group), 1, U32 },
            { "GeosetID", offsetof(CharacterGeosetRow, mesh), 1, U32 },
        };
        return COLUMNS;
    }
};

/** A texture a choice lays on the character. */
struct CharacterMaterialRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ChrCustomizationMaterial", .with = "ChrModel", .neededBy = "ChrModel" };

    uint32_t id = 0;
    /// Where it is laid: the layers of the layout that have this target.
    uint32_t target = 0;
    /// What it is: the files TextureFileRow gives this number.
    uint32_t material = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CharacterMaterialRow, id), 1, U32 },
            { "ChrModelTextureTargetID", offsetof(CharacterMaterialRow, target), 1, U32 },
            { "MaterialResourcesID", offsetof(CharacterMaterialRow, material), 1, U32 },
        };
        return COLUMNS;
    }
};

/** What a choice asks of the character that takes it. */
struct CharacterRequirementRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ChrCustomizationReq", .with = "ChrModel", .neededBy = "ChrModel" };

    enum TYPE : uint32_t {
        /// A player may take it. Without this bit it is for creatures.
        PLAYER = 0x1,
    };

    uint32_t id = 0;
    uint32_t type = 0;
    /// The classes that may have it, one bit for each from the first; 0 and -1: all.
    int32_t classMask = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CharacterRequirementRow, id), 1, U32 },
            { "ReqType", offsetof(CharacterRequirementRow, type), 1, U32 },
            { "ClassMask", offsetof(CharacterRequirementRow, classMask), 1, I32 },
        };
        return COLUMNS;
    }
};

/** A choice that satisfies a requirement: one of those of the requirement is enough. */
struct CharacterRequiredChoiceRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ChrCustomizationReqChoice", .with = "ChrModel", .neededBy = "ChrModel" };

    uint32_t id = 0;
    uint32_t requirementId = 0;
    uint32_t choiceId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CharacterRequiredChoiceRow, id), 1, U32 },
            { "ChrCustomizationReqID", offsetof(CharacterRequiredChoiceRow, requirementId), 1, U32 },
            { "ChrCustomizationChoiceID", offsetof(CharacterRequiredChoiceRow, choiceId), 1, U32 },
        };
        return COLUMNS;
    }
};

/** The choice a value of a 3.3.5 character stands for. One value may stand for several choices, one row each. */
struct CharacterConversionRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ChrCustomizationConversion", .with = "ChrModel", .neededBy = "ChrModel" };

    /// The values of a 3.3.5 character, as this table numbers them.
    enum VALUE : uint32_t {
        SKIN = 1,
        FACE = 2,
        HAIR_STYLE = 3,
        HAIR_COLOR = 4,
        FACIAL_HAIR = 5,
        VALUES = 6,
    };

    uint32_t id = 0;
    uint32_t raceId = 0;
    uint32_t sexId = 0;
    /// VALUE, and what that value is.
    uint32_t value = 0;
    uint32_t number = 0;
    uint32_t choiceId = 0;
    /// The row holds only for a character whose other value is this one; 0: always.
    uint32_t otherValue = 0;
    uint32_t otherNumber = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CharacterConversionRow, id), 1, U32 },
            { "ChrRacesID", offsetof(CharacterConversionRow, raceId), 1, U32 },
            { "Sex", offsetof(CharacterConversionRow, sexId), 1, U32 },
            { "OptionID", offsetof(CharacterConversionRow, value), 1, U32 },
            { "Data", offsetof(CharacterConversionRow, number), 1, U32 },
            { "ChrCustomizationChoiceID", offsetof(CharacterConversionRow, choiceId), 1, U32 },
            { "DependentOptionID", offsetof(CharacterConversionRow, otherValue), 1, U32 },
            { "DependentData", offsetof(CharacterConversionRow, otherNumber), 1, U32 },
        };
        return COLUMNS;
    }
};

/** The places a choice gives some bones of the model: the shape of a face. */
struct CharacterBoneSetRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ChrCustomizationBoneSet", .with = "ChrModel" };

    uint32_t id = 0;
    /// The file of the places.
    uint32_t file = 0;
    /// The file of the model whose bones they are.
    uint32_t modelFile = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CharacterBoneSetRow, id), 1, U32 },
            { "BoneFileDataID", offsetof(CharacterBoneSetRow, file), 1, U32 },
            { "ModelFileDataID", offsetof(CharacterBoneSetRow, modelFile), 1, U32 },
        };
        return COLUMNS;
    }
};

/** A mesh of another model that a choice adds, which moves with the bones of the character. */
struct CharacterSkinnedModelRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ChrCustomizationSkinnedModel", .with = "ChrModel" };

    uint32_t id = 0;
    /// The file of the other model.
    uint32_t file = 0;
    /// The mesh it shows: group * 100 + mesh.
    uint32_t group = 0;
    uint32_t mesh = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CharacterSkinnedModelRow, id), 1, U32 },
            { "CollectionsFileDataID", offsetof(CharacterSkinnedModelRow, file), 1, U32 },
            { "GeosetType", offsetof(CharacterSkinnedModelRow, group), 1, U32 },
            { "GeosetID", offsetof(CharacterSkinnedModelRow, mesh), 1, U32 },
        };
        return COLUMNS;
    }
};

/** Another body a choice gives the character in place of the one of its model, as an orc that stands upright. */
struct CharacterBodyRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ChrCustomizationCondModel", .with = "ChrModel" };

    uint32_t id = 0;
    /// The CreatureModelData row of the body, of the newer file.
    uint32_t modelId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CharacterBodyRow, id), 1, U32 },
            { "CreatureModelDataID", offsetof(CharacterBodyRow, modelId), 1, U32 },
        };
        return COLUMNS;
    }
};

/** A mesh of what a character wears that another one takes the place of: the cloak that leaves room for a tail. */
struct CharacterItemGeosetRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ChrCustItemGeoModify", .with = "ChrModel" };

    uint32_t id = 0;
    uint32_t group = 0;
    uint32_t mesh = 0;
    uint32_t replacement = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CharacterItemGeosetRow, id), 1, U32 },
            { "GeosetType", offsetof(CharacterItemGeosetRow, group), 1, U32 },
            { "Original", offsetof(CharacterItemGeosetRow, mesh), 1, U32 },
            { "Override", offsetof(CharacterItemGeosetRow, replacement), 1, U32 },
        };
        return COLUMNS;
    }
};

/** A group of meshes a helmet hides on a race. */
struct HelmetGeosetRow {
    static constexpr Formats::TableFiles FILES = { .newer = "HelmetGeosetData", .with = "ChrModel" };

    uint32_t id = 0;
    /// The number items name: the same as that of a HelmetGeosetVisData row of the 3.3.5 file.
    uint32_t helmetId = 0;
    uint32_t raceId = 0;
    uint32_t group = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(HelmetGeosetRow, id), 1, U32 },
            { "HelmetGeosetVisDataID", offsetof(HelmetGeosetRow, helmetId), 1, U32 },
            { "RaceID", offsetof(HelmetGeosetRow, raceId), 1, U32 },
            { "HideGeosetGroup", offsetof(HelmetGeosetRow, group), 1, U32 },
        };
        return COLUMNS;
    }
};

/** A file of a material. CharacterLooks::Load lists them, then empties the table: FilesOfMaterial. */
struct TextureFileRow {
    static constexpr Formats::TableFiles FILES = { .newer = "TextureFileData", .with = "ChrModel", .neededBy = "ChrModel" };

    enum USAGE : uint32_t {
        COLOR = 0,
    };

    /// The FileDataID of the texture.
    uint32_t id = 0;
    /// USAGE: the colours of the material, or its shine and its glow.
    uint32_t usage = 0;
    uint32_t material = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "FileDataID", offsetof(TextureFileRow, id), 1, U32 },
            { "UsageType", offsetof(TextureFileRow, usage), 1, U32 },
            { "MaterialResourcesID", offsetof(TextureFileRow, material), 1, U32 },
        };
        return COLUMNS;
    }
};

/** A choice of a creature made like the character of a player. CharacterLooks keeps what it needs of these rows and lets the table go. */
struct CreatureChoiceRow {
    static constexpr Formats::TableFiles FILES = { .newer = "CreatureDisplayInfoOption", .with = "ChrModel" };

    uint32_t id = 0;
    /// The CreatureExtraRow it belongs to.
    uint32_t extraId = 0;
    uint32_t optionId = 0;
    uint32_t choiceId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CreatureChoiceRow, id), 1, U32 },
            { "CreatureDisplayInfoExtraID", offsetof(CreatureChoiceRow, extraId), 1, U32 },
            { "ChrCustomizationOptionID", offsetof(CreatureChoiceRow, optionId), 1, U32 },
            { "ChrCustomizationChoiceID", offsetof(CreatureChoiceRow, choiceId), 1, U32 },
        };
        return COLUMNS;
    }
};

/** One thing a creature dressed like a character wears. */
struct CreatureItemRow {
    static constexpr Formats::TableFiles FILES = { .newer = "NPCModelItemSlotDisplayInfo", .with = "ItemDisplayInfo", .neededBy = "CreatureDisplayInfoExtra" };

    uint32_t id = 0;
    /// The CreatureDisplayInfoExtra row of the creature.
    uint32_t extraId = 0;
    /// An ItemDisplayInfo row.
    int32_t itemDisplayId = 0;
    /// The slots of CreatureExtraRow::items, in the same order. A few rows have a slot past them, which nothing shows.
    uint32_t slot = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CreatureItemRow, id), 1, U32 },
            { "NpcModelID", offsetof(CreatureItemRow, extraId), 1, U32 },
            { "ItemDisplayInfoID", offsetof(CreatureItemRow, itemDisplayId), 1, I32 },
            { "ItemSlot", offsetof(CreatureItemRow, slot), 1, U32 },
        };
        return COLUMNS;
    }
};

/**
 * A creature made like the character of a player. The 3.3.5 file gives the five values of its look, what it wears and
 * the name of its skin; the newer one gives its skin by number, and its look by choices (CreatureChoiceRow).
 */
struct CreatureExtraRow {
    static constexpr Formats::TableFiles FILES = { .stock = "CreatureDisplayInfoExtra", .newer = "CreatureDisplayInfoExtra", .with = "CreatureDisplayInfo" };
    static constexpr uint32_t ITEMS = 11;

    enum FLAGS : uint32_t {
        /// Of a 3.3.5 row, for a player: it wears the skin of the row and not its own.
        HAS_BAKED_TEXTURE = 0x1,
    };

    uint32_t id = 0;
    uint32_t raceId = 0;
    uint32_t sexId = 0;
    /// In a newer file; 0: no class of its own.
    uint32_t classId = 0;
    uint32_t flags = 0;
    /// The five values of a 3.3.5 file.
    uint32_t skinId = 0;
    uint32_t faceId = 0;
    uint32_t hairStyleId = 0;
    uint32_t hairColorId = 0;
    uint32_t facialHairId = 0;
    /// The ItemDisplayInfo rows of what it wears, by ITEM_SLOT, in a 3.3.5 file. The newer files have them in rows of their
    /// own (CreatureItemRow): who dresses a creature asks CreatureLooks::ItemsOf.
    int32_t items[ITEMS] = {};
    /// Its skin with what it wears painted on it: the name of a file in a 3.3.5 row, its materials in a newer one. The
    /// second is for the model of today, the first for the one before; most rows have one of them.
    const char* bakeName = "";
    uint32_t bakeMaterial = 0;
    uint32_t bakeMaterialHD = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CreatureExtraRow, id), 1, U32 },
            { "DisplayRaceID", offsetof(CreatureExtraRow, raceId), 1, U32 },
            { "DisplaySexID", offsetof(CreatureExtraRow, sexId), 1, U32 },
            { "DisplayClassID", offsetof(CreatureExtraRow, classId), 1, U32 },
            { "BakeMaterialResourcesID", offsetof(CreatureExtraRow, bakeMaterial), 1, U32 },
            { "HDBakeMaterialResourcesID", offsetof(CreatureExtraRow, bakeMaterialHD), 1, U32 },
        };
        return COLUMNS;
    }

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&CreatureExtraRow::id),
            &CreatureExtraRow::raceId,
            &CreatureExtraRow::sexId,
            &CreatureExtraRow::skinId,
            &CreatureExtraRow::faceId,
            &CreatureExtraRow::hairStyleId,
            &CreatureExtraRow::hairColorId,
            &CreatureExtraRow::facialHairId,
            &CreatureExtraRow::items,
            &CreatureExtraRow::flags,
            &CreatureExtraRow::bakeName);
    }
};
