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
    static constexpr Formats::TableFiles FILES = { .newer = "WeaponTrail", .layout = 0x334DF54B, .with = "SpellVisual" };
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
            { offsetof(WeaponTrailRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(WeaponTrailRow, modelFile), 0, 1, U32 },
            { offsetof(WeaponTrailRow, roll), 1, 1, F32 },
            { offsetof(WeaponTrailRow, pitch), 2, 1, F32 },
            { offsetof(WeaponTrailRow, yaw), 3, 1, F32 },
            { offsetof(WeaponTrailRow, textureFile), 4, TEXTURES, U32 },
            { offsetof(WeaponTrailRow, scrollU), 5, TEXTURES, F32 },
            { offsetof(WeaponTrailRow, scrollV), 6, TEXTURES, F32 },
            { offsetof(WeaponTrailRow, scaleU), 7, TEXTURES, F32 },
            { offsetof(WeaponTrailRow, scaleV), 8, TEXTURES, F32 },
        };
        return COLUMNS;
    }
};

/** How a trail is drawn on one hand. */
struct WeaponTrailParamRow {
    static constexpr Formats::TableFiles FILES = { .newer = "WeaponTrailParam", .layout = 0x17D0C0A3, .with = "SpellVisual" };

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
            { offsetof(WeaponTrailParamRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(WeaponTrailParamRow, trailId), Formats::COLUMN_PARENT, 1, U32 },
            { offsetof(WeaponTrailParamRow, hand), 0, 1, U32, 8 },
            { offsetof(WeaponTrailParamRow, duration), 1, 1, F32 },
            { offsetof(WeaponTrailParamRow, fadeOutTime), 2, 1, F32 },
            { offsetof(WeaponTrailParamRow, edgeLifeSpan), 3, 1, F32 },
            { offsetof(WeaponTrailParamRow, initialDelay), 4, 1, F32 },
            { offsetof(WeaponTrailParamRow, smoothSampleAngle), 5, 1, F32 },
            { offsetof(WeaponTrailParamRow, topAttachment), 6, 1, I32, 8 },
            { offsetof(WeaponTrailParamRow, bottomAttachment), 7, 1, I32, 8 },
            { offsetof(WeaponTrailParamRow, flags), 8, 1, U32 },
        };
        return COLUMNS;
    }
};

/** The trail of an animation, for the model that plays it. */
struct WeaponTrailModelRow {
    static constexpr Formats::TableFiles FILES = { .newer = "WeaponTrailModelDef", .layout = 0x0E7C9A0C, .with = "SpellVisual" };

    uint32_t id = 0;
    /// The file number of the model of the unit; 0: any other.
    uint32_t modelFile = 0;
    uint32_t trailId = 0;
    uint32_t animationId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(WeaponTrailModelRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(WeaponTrailModelRow, animationId), Formats::COLUMN_PARENT, 1, U32 },
            { offsetof(WeaponTrailModelRow, modelFile), 0, 1, U32 },
            { offsetof(WeaponTrailModelRow, trailId), 1, 1, U32, 16 },
        };
        return COLUMNS;
    }
};
