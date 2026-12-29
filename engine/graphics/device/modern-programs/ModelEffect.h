#pragma once

// What a spell puts on the surface of a model, batch after batch: a glow at its edge, a look of shadow, pictures laid over it or that
// cut it away. The programs are those the files have for it, and the blocks are the ones of the batch (Model.h) with other rows.
// Nothing here knows a graphics device: the caller owns the memory, the addresses and the slots.
//
// A batch with an effect is drawn as PlanModelEffects says: with programs of its own, in place of itself, and once more over itself
// for what is added. What is added comes right after its batch, with the same vertices and the same state but its blending
// (ModelEffectBlending), and writes no depth.
//
// None of these programs knows a light: what they show shines in the dark, less the fog. Those that multiply what is behind
// them (ModelBlend::Multiplied, MultipliedTwice) take no effect: they have no surface of their own.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include "engine/graphics/device/modern-programs/Layout.h"
#include "engine/graphics/device/modern-programs/Model.h"

namespace ModernPrograms {

// ---------------------------------------------------------------------------------------------------------------
// The values
// ---------------------------------------------------------------------------------------------------------------

/// A glow where the surface turns away from the eye. With e the sum of two squares of 1 - the cosine between the normal and the way to the
/// eye, one of them bent toward the sides of the picture, it adds colour * e^(2 power) * strength.
struct ModelEdgeGlow {
    Vector3 colour;
    float power = 1.0f;
    float strength = 0.0f;
    /// 1 - e in place of e: the middle glows, the edge does not.
    bool isInside = false;
};

/// A look of shadow in place of the textures: most of the picture leads to the first colour, by its brightness, and the edge takes
/// light of the second one. With both strengths 0 it is nearly the picture without light.
struct ModelShadowLook {
    Vector3 middle;
    float middleStrength = 0.0f;
    Vector3 edge;
    float edgeStrength = 0.0f;
};

constexpr uint32_t MODEL_COVER_PICTURES = 3;
/// The ways the vertex program knows to lay the pictures of a cover, by number.
constexpr uint32_t MODEL_COVER_LAYS = 9;
constexpr uint32_t MODEL_COVER_LAID_BY_MODEL = 0;

/// A picture lies at the coordinates of the lay times scale, plus move.
struct ModelCoverPicture {
    Vector2 move;
    Vector2 scale = { 1.0f, 1.0f };
};

/**
 * Pictures over the surface: a mask, of which the alpha counts, and two that are multiplied.
 */
struct ModelCover {
    /// Laid over the surface, which stays whole. Without, the mask cuts the surface away, and the edge of the holes burns
    /// in the colours of the other two.
    bool isLaidOver = false;
    /// 0: nothing of it shows. 1: the pictures are whole, or the surface is gone.
    float share = 0.0f;
    /// Of a cut: how strongly the mask tells the places apart. A place of mask m stays while (ramp + 1) * share < 1 + m * ramp.
    float ramp = 1.0f;
    uint32_t lay = MODEL_COVER_LAID_BY_MODEL;
    std::array<ModelCoverPicture, MODEL_COVER_PICTURES> pictures;
    /// Of pictures laid over: what multiplies red, green, blue and alpha, then which of these four, from 0, each part of the
    /// result is taken from.
    std::array<float, 4> factors = { 1.0f, 1.0f, 1.0f, 1.0f };
    std::array<uint8_t, 4> channels = { 0, 1, 2, 3 };
    /// Of pictures laid over: the power toward the edge. Without hasEdge it is a factor of the edge on the pictures, 0 for none.
    float edgePower = 0.0f;
    bool hasEdge = false;
    Vector3 edgeColour;
    float edgeAlpha = 1.0f;
    float edgeStrength = 1.0f;
};

/// What shows on a model.
struct ModelEffects {
    std::optional<ModelEdgeGlow> glow;
    std::optional<ModelShadowLook> look;
    std::optional<ModelCover> cover;

    bool IsNone() const { return !this->glow && !this->look && !this->cover; }
};

// ---------------------------------------------------------------------------------------------------------------
// The plan of a batch
// ---------------------------------------------------------------------------------------------------------------

/// A draw of an effect.
enum class ModelEffectPart : uint8_t {
    /// ModelEffects::glow, added.
    Glow,
    /// ModelEffects::look, in place of the batch.
    Look,
    /// ModelEffects::cover laid over, added. It covers by its alpha. Only on a batch that writes its depth.
    Layer,
    /// A cut: what burns at the edge of the holes, added.
    Band,
    /// A cut of a batch that writes no depth, in place of the batch. It has no light: the files have no such program with one.
    CutBatch,
    /// A cut in the pass that writes depth and normals, in place of the programs of that pass.
    CutDepth,
};

struct ModelEffectPlan {
    /// In place of the programs of the prepass: the holes are in the depth.
    std::optional<ModelEffectPart> depth;
    /// In place of the programs of the batch.
    std::optional<ModelEffectPart> batch;
    std::array<ModelEffectPart, 2> added = {};
    uint32_t addedCount = 0;
    /// The batch and what is added to it are drawn only where the depth is theirs: with a depth compared as equal. The programs of the
    /// batch know no holes, and what is laid over a cut out batch does not know those of its texture.
    bool needsEqualDepth = false;
};

/**
 * What to draw of a batch under these effects. The kind is that of its colours.
 *
 * A batch the effects say nothing to has an empty plan, and is drawn as it was: one that ChooseModelPrograms refuses, one that multiplies
 * what is behind it, one whose edge fades by the eye, and for all but the glow one whose vertices are in view space already.
 */
ModelEffectPlan PlanModelEffects(const ModelKind& batch, const ModelEffects& effects);

/// How a part is put over what is behind it; in place of a batch, as the batch.
ModelBlend ModelEffectBlending(ModelEffectPart part, ModelBlend batch);

/// The programs of a part of the plan of a batch.
///
/// @return false for a batch that has no such part; @p programs is then empty
bool ChooseModelEffectPrograms(const ModelKind& batch, ModelEffectPart part, ProgramPair& programs);

/// What their vertex program reads at each location, as ListModelVertexInputs. Coordinates2 may come first, and twice: the programs lay
/// the first texture by their first set, and that of the batch may be on its second one.
uint32_t ListModelEffectInputs(const ModelKind& batch, ModelEffectPart part, std::array<ModelVertexData, MODEL_MAX_VERTEX_INPUTS>& inputs);

// ---------------------------------------------------------------------------------------------------------------
// The filling
// ---------------------------------------------------------------------------------------------------------------
//
// The material, the state, the quality and the copies are those of the batch, and so are all the blocks but these three. The opacity of
// the batch, ModelState::alpha, fades the effect with it.

/// What a caller says of a draw beyond the batch.
struct ModelEffectDraw {
    ModelEffectPart part = ModelEffectPart::Glow;
    /// The batch shows the back of its triangles too.
    bool isTwoSided = false;
    /// The slots of the pictures of the cover. White, which multiplies nothing and hides nothing, stands for one that is not there.
    std::array<uint32_t, MODEL_COVER_PICTURES> pictures = { MODEL_NO_PICTURE, MODEL_NO_PICTURE, MODEL_NO_PICTURE };
    /// The cover is laid from this place: three rows, from where the bones put the vertices to its space. Null: from the places
    /// of the file, and what is laid does not follow the pose.
    const ModelBone* toAttachment = nullptr;
};

/// Pixel stage: the size of the block of a cover, given as ModelPixelBlocks::glow. Glow and Look do not read it.
constexpr size_t MODEL_COVER_BYTES = 80;

/// Pixel stage: the surface block of the draw, in place of FillModelSurface and of its size.
bool FillModelEffectSurface(const SceneFrame& frame, const ModelMaterial& material, const ModelState& state, const ModelQuality& quality, std::span<const ModelPlacement> copies, const ModelEffects& effects, const ModelEffectDraw& draw, std::span<std::byte> to);

/// Vertex stage: writes the rows of the effect over the start of a block of places that FillModelPlaces, FillModelPlacesWithoutBones or
/// FillModelPlacesApart filled for the draw. Nothing is read back. A glow takes the block of its batch as it is.
bool FillModelEffectPlaces(const ModelKind& batch, const ModelState& state, const ModelEffects& effects, const ModelEffectDraw& draw, std::span<std::byte> to);

/// Pixel stage: a block for a cover.
bool FillModelCover(const ModelCover& cover, const ModelEffectDraw& draw, std::span<std::byte> to);

/// The record of the draw for the pixel stage, in place of FillModelPixelRecord. That of the vertex stage is the one of the batch.
bool FillModelEffectPixelRecord(const SceneFrame& frame, const ModelMaterial& material, const ModelQuality& quality, const ModelPixelBlocks& blocks, const ModelEffectDraw& draw, std::span<std::byte> to);

} // namespace ModernPrograms
