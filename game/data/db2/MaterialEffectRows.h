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
    static constexpr Formats::TableFiles FILES = { .newer = "EdgeGlowEffect", .with = "SpellVisual" };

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
            { "ID", offsetof(EdgeGlowEffectRow, id), 1, U32 },
            { "Duration", offsetof(EdgeGlowEffectRow, duration), 1, F32 },
            { "FadeIn", offsetof(EdgeGlowEffectRow, fadeIn), 1, F32 },
            { "FadeOut", offsetof(EdgeGlowEffectRow, fadeOut), 1, F32 },
            { "FresnelCoefficient", offsetof(EdgeGlowEffectRow, fresnelCoefficient), 1, F32 },
            { "GlowRed", offsetof(EdgeGlowEffectRow, glowRed), 1, F32 },
            { "GlowGreen", offsetof(EdgeGlowEffectRow, glowGreen), 1, F32 },
            { "GlowBlue", offsetof(EdgeGlowEffectRow, glowBlue), 1, F32 },
            { "GlowAlpha", offsetof(EdgeGlowEffectRow, glowAlpha), 1, F32 },
            { "GlowMultiplier", offsetof(EdgeGlowEffectRow, glowMultiplier), 1, F32 },
            { "Flags", offsetof(EdgeGlowEffectRow, flags), 1, U32 },
            { "InitialDelay", offsetof(EdgeGlowEffectRow, initialDelay), 1, F32 },
            { "CurveID", offsetof(EdgeGlowEffectRow, curveId), 1, U32 },
            { "Priority", offsetof(EdgeGlowEffectRow, priority), 1, U32 },
        };
        return COLUMNS;
    }
};

/** A look of shadow: one colour over the parts that face the eye, one over the edge. */
struct ShadowyEffectRow {
    static constexpr Formats::TableFiles FILES = { .newer = "ShadowyEffect", .with = "SpellVisual" };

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
            { "ID", offsetof(ShadowyEffectRow, id), 1, U32 },
            { "PrimaryColor", offsetof(ShadowyEffectRow, primaryColor), 1, U32 },
            { "SecondaryColor", offsetof(ShadowyEffectRow, secondaryColor), 1, U32 },
            { "Duration", offsetof(ShadowyEffectRow, duration), 1, F32 },
            { "Value", offsetof(ShadowyEffectRow, value), 1, F32 },
            { "FadeInTime", offsetof(ShadowyEffectRow, fadeInTime), 1, F32 },
            { "FadeOutTime", offsetof(ShadowyEffectRow, fadeOutTime), 1, F32 },
            { "AttachPos", offsetof(ShadowyEffectRow, attachPos), 1, I32 },
            { "Flags", offsetof(ShadowyEffectRow, flags), 1, U32 },
            { "InnerStrength", offsetof(ShadowyEffectRow, innerStrength), 1, F32 },
            { "OuterStrength", offsetof(ShadowyEffectRow, outerStrength), 1, F32 },
            { "InitialDelay", offsetof(ShadowyEffectRow, initialDelay), 1, F32 },
            { "CurveID", offsetof(ShadowyEffectRow, curveId), 1, U32 },
            { "Priority", offsetof(ShadowyEffectRow, priority), 1, U32 },
        };
        return COLUMNS;
    }
};

/** A picture laid over a model, or one that cuts the model away. */
struct DissolveEffectRow {
    static constexpr Formats::TableFiles FILES = { .newer = "DissolveEffect", .with = "SpellVisual" };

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
            { "ID", offsetof(DissolveEffectRow, id), 1, U32 },
            { "Ramp", offsetof(DissolveEffectRow, ramp), 1, F32 },
            { "StartValue", offsetof(DissolveEffectRow, startValue), 1, F32 },
            { "EndValue", offsetof(DissolveEffectRow, endValue), 1, F32 },
            { "FadeInTime", offsetof(DissolveEffectRow, fadeInTime), 1, F32 },
            { "FadeOutTime", offsetof(DissolveEffectRow, fadeOutTime), 1, F32 },
            { "Duration", offsetof(DissolveEffectRow, duration), 1, F32 },
            { "AttachID", offsetof(DissolveEffectRow, attachId), 1, I32 },
            { "ProjectionType", offsetof(DissolveEffectRow, projectionType), 1, U32 },
            { "TextureBlendSetID", offsetof(DissolveEffectRow, textureBlendSetId), 1, U32 },
            { "Scale", offsetof(DissolveEffectRow, scale), 1, F32 },
            { "Flags", offsetof(DissolveEffectRow, flags), 1, U32 },
            { "CurveID", offsetof(DissolveEffectRow, curveId), 1, U32 },
            { "Priority", offsetof(DissolveEffectRow, priority), 1, U32 },
            { "FresnelIntensity", offsetof(DissolveEffectRow, fresnelIntensity), 1, F32 },
            { "Field_9_1_5_40496_014", offsetof(DissolveEffectRow, edgeRed), 1, F32 },
            { "Field_9_1_5_40496_015", offsetof(DissolveEffectRow, edgeGreen), 1, F32 },
            { "Field_9_1_5_40496_016", offsetof(DissolveEffectRow, edgeBlue), 1, F32 },
            { "Field_9_1_5_40496_017", offsetof(DissolveEffectRow, edgeAlpha), 1, F32 },
            { "Field_9_1_5_40496_018", offsetof(DissolveEffectRow, edgeMultiplier), 1, F32 },
        };
        return COLUMNS;
    }
};

/** The three pictures of a dissolve, a mask first, and how they move and mix. */
struct TextureBlendSetRow {
    static constexpr Formats::TableFiles FILES = { .newer = "TextureBlendSet", .with = "DissolveEffect", .neededBy = "DissolveEffect" };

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
            { "ID", offsetof(TextureBlendSetRow, id), 1, U32 },
            { "TextureFileDataID", offsetof(TextureBlendSetRow, textureFile), NUM_TEXTURES, U32 },
            { "SwizzleRed", offsetof(TextureBlendSetRow, swizzle), 1, U32 },
            { "SwizzleGreen", offsetof(TextureBlendSetRow, swizzle) + 1 * sizeof(uint32_t), 1, U32 },
            { "SwizzleBlue", offsetof(TextureBlendSetRow, swizzle) + 2 * sizeof(uint32_t), 1, U32 },
            { "SwizzleAlpha", offsetof(TextureBlendSetRow, swizzle) + 3 * sizeof(uint32_t), 1, U32 },
            { "Flags", offsetof(TextureBlendSetRow, flags), 1, U32 },
            { "TextureScrollRateU", offsetof(TextureBlendSetRow, scrollU), NUM_TEXTURES, F32 },
            { "TextureScrollRateV", offsetof(TextureBlendSetRow, scrollV), NUM_TEXTURES, F32 },
            { "TextureScaleU", offsetof(TextureBlendSetRow, scaleU), NUM_TEXTURES, F32 },
            { "TextureScaleV", offsetof(TextureBlendSetRow, scaleV), NUM_TEXTURES, F32 },
            { "ModX", offsetof(TextureBlendSetRow, modX), 4, F32 },
        };
        return COLUMNS;
    }
};
