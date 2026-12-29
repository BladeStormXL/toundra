#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/formats/tables/NewerRows.h"

/**
 * The rows of the newer tables of what a kit of a spell does to the surface of a model: a glow at its edge, a look of
 * shadow, a picture laid over it or one that cuts it away. The 3.3.5 client has no file for them. What a meaning rests
 * on is said where it is not the plain name of the column; game/spells/MaterialEffects.h says how they run.
 *
 * Times are in seconds. A row without a duration lasts until the kit it belongs to ends.
 */

/** A glow at the edge of a model. */
struct EdgeGlowEffectRow {
    static constexpr Formats::TableFiles FILES = { .newer = "EdgeGlowEffect", .layout = 0xED9B01C2, .with = "SpellVisual" };

    uint32_t id = 0;
    float duration = 0.0f;
    float fadeIn = 0.0f;
    float fadeOut = 0.0f;
    /// The power of the glow: the larger, the closer to the edge.
    float fresnelCoefficient = 0.0f;
    float glowRed = 0.0f;
    float glowGreen = 0.0f;
    float glowBlue = 0.0f;
    float glowAlpha = 0.0f;
    float glowMultiplier = 0.0f;
    /// None has a meaning known.
    uint32_t flags = 0;
    float initialDelay = 0.0f;
    /// A Curve row; 0: none.
    uint32_t curveId = 0;
    uint32_t priority = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(EdgeGlowEffectRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(EdgeGlowEffectRow, duration), 0, 1, F32 },
            { offsetof(EdgeGlowEffectRow, fadeIn), 1, 1, F32 },
            { offsetof(EdgeGlowEffectRow, fadeOut), 2, 1, F32 },
            { offsetof(EdgeGlowEffectRow, fresnelCoefficient), 3, 1, F32 },
            { offsetof(EdgeGlowEffectRow, glowRed), 4, 1, F32 },
            { offsetof(EdgeGlowEffectRow, glowGreen), 5, 1, F32 },
            { offsetof(EdgeGlowEffectRow, glowBlue), 6, 1, F32 },
            { offsetof(EdgeGlowEffectRow, glowAlpha), 7, 1, F32 },
            { offsetof(EdgeGlowEffectRow, glowMultiplier), 8, 1, F32 },
            { offsetof(EdgeGlowEffectRow, flags), 9, 1, U32 },
            { offsetof(EdgeGlowEffectRow, initialDelay), 10, 1, F32 },
            { offsetof(EdgeGlowEffectRow, curveId), 11, 1, U32 },
            { offsetof(EdgeGlowEffectRow, priority), 12, 1, U32 },
        };
        return COLUMNS;
    }
};

/** A look of shadow: one colour over the parts that face the eye, one over the edge. */
struct ShadowyEffectRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ShadowyEffect", .layout = 0x2EC8BCB8, .with = "SpellVisual" };

    uint32_t id = 0;
    /// Red, green and blue from the third byte to the first.
    uint32_t primaryColor = 0;
    uint32_t secondaryColor = 0;
    float duration = 0.0f;
    float value = 0.0f;
    float fadeInTime = 0.0f;
    float fadeOutTime = 0.0f;
    int32_t attachPos = 0;
    /// None has a meaning known.
    uint32_t flags = 0;
    float innerStrength = 0.0f;
    float outerStrength = 0.0f;
    float initialDelay = 0.0f;
    /// A Curve row; 0: none.
    uint32_t curveId = 0;
    uint32_t priority = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(ShadowyEffectRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(ShadowyEffectRow, primaryColor), 0, 1, U32 },
            { offsetof(ShadowyEffectRow, secondaryColor), 1, 1, U32 },
            { offsetof(ShadowyEffectRow, duration), 2, 1, F32 },
            { offsetof(ShadowyEffectRow, value), 3, 1, F32 },
            { offsetof(ShadowyEffectRow, fadeInTime), 4, 1, F32 },
            { offsetof(ShadowyEffectRow, fadeOutTime), 5, 1, F32 },
            { offsetof(ShadowyEffectRow, attachPos), 6, 1, I32, 8 },
            { offsetof(ShadowyEffectRow, flags), 7, 1, U32 },
            { offsetof(ShadowyEffectRow, innerStrength), 8, 1, F32 },
            { offsetof(ShadowyEffectRow, outerStrength), 9, 1, F32 },
            { offsetof(ShadowyEffectRow, initialDelay), 10, 1, F32 },
            { offsetof(ShadowyEffectRow, curveId), 11, 1, U32 },
            { offsetof(ShadowyEffectRow, priority), 12, 1, U32 },
        };
        return COLUMNS;
    }
};

/** A picture laid over a model, or one that cuts the model away. */
struct DissolveEffectRow {
    static constexpr Formats::TableFiles FILES = { .newer = "DissolveEffect", .layout = 0x511A28B7, .with = "SpellVisual" };

    enum Flags : uint32_t {
        /// Deduced: the pictures are laid over a model that stays whole; without it they cut it away. The rows that
        /// have it have pictures of their own, and those without it the two masks of clouds.
        FLAG_LAID_OVER = 0x8,
        /// Deduced: the edge glows. Nearly all the rows that have a colour and a power for it have this flag, no other.
        FLAG_EDGE = 0x2000,
    };

    uint32_t id = 0;
    /// How wide the band is in which a cut fades.
    float ramp = 0.0f;
    float startValue = 0.0f;
    float endValue = 0.0f;
    float fadeInTime = 0.0f;
    float fadeOutTime = 0.0f;
    float duration = 0.0f;
    int32_t attachId = 0;
    /// ModelCover::lay, whose nine numbers are those of the rows: 0 to 2 by the places of the vertices, along x, y or z, 3 to 5 around these
    /// axes, 6 from a corner, 7 by the first coordinates of the vertices and 8 by the second.
    uint32_t projectionType = 0;
    /// A TextureBlendSet row.
    uint32_t textureBlendSetId = 0;
    float scale = 0.0f;
    uint32_t flags = 0;
    /// A Curve row; 0: none.
    uint32_t curveId = 0;
    uint32_t priority = 0;
    /// The power of the glow of the edge.
    float fresnelIntensity = 0.0f;
    /// Deduced from their values: red, green and blue, then the alpha, then what multiplies the colour.
    float edgeRed = 0.0f;
    float edgeGreen = 0.0f;
    float edgeBlue = 0.0f;
    float edgeAlpha = 0.0f;
    float edgeMultiplier = 0.0f;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(DissolveEffectRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(DissolveEffectRow, ramp), 0, 1, F32 },
            { offsetof(DissolveEffectRow, startValue), 1, 1, F32 },
            { offsetof(DissolveEffectRow, endValue), 2, 1, F32 },
            { offsetof(DissolveEffectRow, fadeInTime), 3, 1, F32 },
            { offsetof(DissolveEffectRow, fadeOutTime), 4, 1, F32 },
            { offsetof(DissolveEffectRow, duration), 5, 1, F32 },
            { offsetof(DissolveEffectRow, attachId), 6, 1, I32, 8 },
            { offsetof(DissolveEffectRow, projectionType), 7, 1, U32 },
            { offsetof(DissolveEffectRow, textureBlendSetId), 8, 1, U32 },
            { offsetof(DissolveEffectRow, scale), 9, 1, F32 },
            { offsetof(DissolveEffectRow, flags), 10, 1, U32 },
            { offsetof(DissolveEffectRow, curveId), 11, 1, U32 },
            { offsetof(DissolveEffectRow, priority), 12, 1, U32 },
            { offsetof(DissolveEffectRow, fresnelIntensity), 13, 1, F32 },
            { offsetof(DissolveEffectRow, edgeRed), 14, 1, F32 },
            { offsetof(DissolveEffectRow, edgeGreen), 15, 1, F32 },
            { offsetof(DissolveEffectRow, edgeBlue), 16, 1, F32 },
            { offsetof(DissolveEffectRow, edgeAlpha), 17, 1, F32 },
            { offsetof(DissolveEffectRow, edgeMultiplier), 18, 1, F32 },
        };
        return COLUMNS;
    }
};

/** The three pictures of a dissolve, a mask first, and how they move and mix. */
struct TextureBlendSetRow {
    static constexpr Formats::TableFiles FILES = { .newer = "TextureBlendSet", .layout = 0x4A955778, .with = "DissolveEffect" };

    static constexpr uint32_t NUM_TEXTURES = 3;

    uint32_t id = 0;
    /// Numbers of files; 0: none.
    uint32_t textureFile[NUM_TEXTURES] = {};
    /// Which of red, green, blue and alpha, from 0, each part of the colour is taken from.
    uint32_t swizzle[4] = {};
    /// None has a meaning known.
    uint32_t flags = 0;
    /// Whole pictures a second.
    float scrollU[NUM_TEXTURES] = {};
    float scrollV[NUM_TEXTURES] = {};
    float scaleU[NUM_TEXTURES] = {};
    float scaleV[NUM_TEXTURES] = {};
    /// What multiplies red, green, blue and alpha.
    float modX[4] = {};

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(TextureBlendSetRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(TextureBlendSetRow, textureFile), 0, NUM_TEXTURES, U32 },
            { offsetof(TextureBlendSetRow, swizzle), 1, 1, U32, 8 },
            { offsetof(TextureBlendSetRow, swizzle) + 1 * sizeof(uint32_t), 2, 1, U32, 8 },
            { offsetof(TextureBlendSetRow, swizzle) + 2 * sizeof(uint32_t), 3, 1, U32, 8 },
            { offsetof(TextureBlendSetRow, swizzle) + 3 * sizeof(uint32_t), 4, 1, U32, 8 },
            { offsetof(TextureBlendSetRow, flags), 5, 1, U32 },
            { offsetof(TextureBlendSetRow, scrollU), 6, NUM_TEXTURES, F32 },
            { offsetof(TextureBlendSetRow, scrollV), 7, NUM_TEXTURES, F32 },
            { offsetof(TextureBlendSetRow, scaleU), 8, NUM_TEXTURES, F32 },
            { offsetof(TextureBlendSetRow, scaleV), 9, NUM_TEXTURES, F32 },
            { offsetof(TextureBlendSetRow, modX), 10, 4, F32 },
        };
        return COLUMNS;
    }
};
