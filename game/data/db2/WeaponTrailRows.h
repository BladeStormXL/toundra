#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/formats/tables/NewerRows.h"

/**
 * The rows of the newer tables of weapon trails. A trail (WeaponTrailRow) is a look: a model and up to three textures. How long it is
 * drawn, on which hand and between which places is a row of its own that names the trail (WeaponTrailParamRow), and a trail may have one
 * for each hand. A model may have a trail for each animation it strikes with (WeaponTrailModelRow). There are newer
 * files alone. NewerTrails.h says how they are drawn.
 */

/** The look of a trail. */
struct WeaponTrailRow {
    static constexpr Formats::TableFiles FILES = { .newer = "WeaponTrail", .with = "SpellVisual" };
    static constexpr uint32_t TEXTURES = 3;

    uint32_t id = 0;
    /// A file number; 0: none.
    uint32_t modelFile = 0;
    float roll = 0.0f;
    float pitch = 0.0f;
    float yaw = 0.0f;
    /// File numbers; 0: none.
    uint32_t textureFile[TEXTURES] = {};
    float scrollU[TEXTURES] = {};
    float scrollV[TEXTURES] = {};
    float scaleU[TEXTURES] = {};
    float scaleV[TEXTURES] = {};

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(WeaponTrailRow, id), 1, U32 },
            { "FileDataID", offsetof(WeaponTrailRow, modelFile), 1, U32 },
            { "Roll", offsetof(WeaponTrailRow, roll), 1, F32 },
            { "Pitch", offsetof(WeaponTrailRow, pitch), 1, F32 },
            { "Yaw", offsetof(WeaponTrailRow, yaw), 1, F32 },
            { "TextureFileDataID", offsetof(WeaponTrailRow, textureFile), TEXTURES, U32 },
            { "TextureScrollRateU", offsetof(WeaponTrailRow, scrollU), TEXTURES, F32 },
            { "TextureScrollRateV", offsetof(WeaponTrailRow, scrollV), TEXTURES, F32 },
            { "TextureScaleU", offsetof(WeaponTrailRow, scaleU), TEXTURES, F32 },
            { "TextureScaleV", offsetof(WeaponTrailRow, scaleV), TEXTURES, F32 },
        };
        return COLUMNS;
    }
};

/** How a trail is drawn on one hand. */
struct WeaponTrailParamRow {
    static constexpr Formats::TableFiles FILES = { .newer = "WeaponTrailParam", .with = "WeaponTrail", .neededBy = "WeaponTrail" };

    uint32_t id = 0;
    /// The WeaponTrailRow it belongs to.
    uint32_t trailId = 0;
    /// 0: the main hand, 1: the off hand, 2: both.
    uint32_t hand = 0;
    /// In seconds, as the other times.
    float duration = 0.0f;
    float fadeOutTime = 0.0f;
    float edgeLifeSpan = 0.0f;
    float initialDelay = 0.0f;
    float smoothSampleAngle = 0.0f;
    /// Attachments of the unit in place of the two ends of the weapon; 0: the end itself.
    int32_t topAttachment = 0;
    int32_t bottomAttachment = 0;
    uint32_t flags = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(WeaponTrailParamRow, id), 1, U32 },
            { "WeaponTrailID", offsetof(WeaponTrailParamRow, trailId), 1, U32 },
            { "Hand", offsetof(WeaponTrailParamRow, hand), 1, U32 },
            { "Duration", offsetof(WeaponTrailParamRow, duration), 1, F32 },
            { "FadeOutTime", offsetof(WeaponTrailParamRow, fadeOutTime), 1, F32 },
            { "EdgeLifeSpan", offsetof(WeaponTrailParamRow, edgeLifeSpan), 1, F32 },
            { "InitialDelay", offsetof(WeaponTrailParamRow, initialDelay), 1, F32 },
            { "SmoothSampleAngle", offsetof(WeaponTrailParamRow, smoothSampleAngle), 1, F32 },
            { "OverrideAttachTop", offsetof(WeaponTrailParamRow, topAttachment), 1, I32 },
            { "OverrideAttachBot", offsetof(WeaponTrailParamRow, bottomAttachment), 1, I32 },
            { "Flags", offsetof(WeaponTrailParamRow, flags), 1, U32 },
        };
        return COLUMNS;
    }
};

/** The trail of an animation, for the model that plays it. */
struct WeaponTrailModelRow {
    static constexpr Formats::TableFiles FILES = { .newer = "WeaponTrailModelDef", .with = "WeaponTrail" };

    uint32_t id = 0;
    /// The file number of the model of the unit; 0: any other.
    uint32_t modelFile = 0;
    uint32_t trailId = 0;
    uint32_t animationId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(WeaponTrailModelRow, id), 1, U32 },
            { "AnimEnumID", offsetof(WeaponTrailModelRow, animationId), 1, U32 },
            { "ModelFileDataID", offsetof(WeaponTrailModelRow, modelFile), 1, U32 },
            { "WeaponTrailID", offsetof(WeaponTrailModelRow, trailId), 1, U32 },
        };
        return COLUMNS;
    }
};
