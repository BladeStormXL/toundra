#pragma once

// What the effects on models (ModelEffect.cpp) take of the batches of models (Model.cpp). Only for the sources of this library.

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/graphics/device/modern-programs/Layout.h"
#include "engine/graphics/device/modern-programs/Model.h"
#include "engine/graphics/device/modern-programs/SceneBlocks.h"

namespace ModernPrograms {

/// Vertex stage, register 0: this, then for each copy its placement and its bones, three rows each.
struct PlacesStart {
    Row clipPlane;
    /// x: how much of the light is that of a room; z: how the pictures of an effect are laid (ModelCover::lay); w not 0: from the
    /// place the bones give, through toAttachment, and not from the place of the file.
    Row room;
    Row unread0;
    /// Two rows a set of coordinates: x and y multiply it, w is added.
    Row firstSet[2];
    Row secondSet[2];
    /// The two are added and held between 0 and 1.
    Row colour;
    Row addedColour;
    /// Read by the programs of an effect alone: ModelEffectDraw::toAttachment.
    Row toAttachment[3];
    /// x: the matrices of a copy.
    Words matrices;
    Row unread1[2];
};

static_assert(sizeof(PlacesStart) == MODEL_PLACES_START_BYTES);
static_assert(offsetof(PlacesStart, firstSet) == 3 * ROW_BYTES);
static_assert(offsetof(PlacesStart, colour) == 7 * ROW_BYTES);
static_assert(offsetof(PlacesStart, toAttachment) == 9 * ROW_BYTES);
static_assert(offsetof(PlacesStart, matrices) == 12 * ROW_BYTES);
static_assert(MODEL_PLACES_START_BYTES == MODEL_PLACES_HEADER_ROWS * ROW_BYTES);
static_assert(offsetof(PlacesStart, matrices) == MODEL_MATRICES_ROW * ROW_BYTES);

/// How the second texture of a batch acts on the first.
enum class SecondPicture : uint8_t {
    /// There is none, or it is not simply multiplied.
    Other,
    Multiplied,
    MultipliedTwice,
};

/// What is drawn of a batch, the quality counted in.
struct DrawnBatch {
    /// How many of its textures are read; 0 for a refused kind.
    uint32_t pictures = 0;
    SecondPicture second = SecondPicture::Other;
    /// The set of coordinates of the first texture, from 0, and of the second one.
    uint8_t firstSet = 0;
    uint8_t secondSet = 0;
    /// Its vertices have a normal, and no edge of it fades by the eye: another vertex program may take its place.
    bool isPlain = false;
};

DrawnBatch DescribeDrawnBatch(const ModelKind& kind);

/// How a pixel program takes the alpha of a batch: SurfaceBlock::modes.x.
uint32_t AlphaMode(ModelBlend blend);

/// Row @p row of a block that a fill wrote.
inline void WriteRow(const Row& value, size_t row, std::span<std::byte> to) {
    Give(value, to.subspan(row * ROW_BYTES));
}

} // namespace ModernPrograms
