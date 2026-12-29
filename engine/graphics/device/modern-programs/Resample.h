#pragma once

// One picture drawn into another of another size: the world drawn smaller or larger than the screen, brought to its size. The
// caller says how it wants it and both sizes; this says which programs draw it and with which sampler, and fills what they read.
// Nothing here knows a graphics device: the caller owns the pictures, the memory and the draw.
//
// The draw: three vertices, no vertex buffer and no indices (the program makes its corners from the number of the vertex), both
// faces, no depth, no blending. The caller must give
//
//  - a viewport over what is drawn to, with clip space as Direct3D has it, y up: on a device where y goes down, a viewport of
//    negative height (Passes.h). The triangle covers it whatever its size;
//  - a view of the source with one level, of any format a sampler filters: 8 bits, 10 bits, half floats;
//  - views that convert nothing (UNORM) of a source and of a target that hold what is shown.
//
// What the programs do to a colour: they mix the numbers the source holds, bring what is under 0 and what is no number to 0, then
// raise the colour to the power 1 / gamma (FillResamplePixel). The alpha is mixed alone and never held. So
//
//  - the mix is in linear light only where the source holds linear light;
//  - nothing holds a colour from above. A half float over 1 is mixed as it is: it whitens the pixels around it and, with the
//    cubic, whose weights go under 0 between one and two texels away, darkens those there, down to black. A target of 8 or 10
//    bits then cuts at 1. A source of half floats that is to be shown is held from 0 to 1 before it comes here.

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/graphics/device/modern-programs/Frame.h"

namespace ModernPrograms {

/// How the picture is brought to its new size. A number past the last is held to it.
enum class ResampleWay : uint8_t {
    /// The nearest texel: squares. Only to enlarge.
    Point,
    /// The mix of the four nearest, by the sampler.
    Smooth,
    /// The mix of the sixteen nearest by a cubic that goes through them (Catmull-Rom): edges stay sharper.
    Cubic,
};

struct ResampleSize {
    uint32_t width = 0;
    uint32_t height = 0;

    bool operator==(const ResampleSize&) const = default;
};

/// What is read: a rectangle of a picture, in texels, y down. The mixes also read around the rectangle, half a texel with Smooth and
/// two with Cubic: beyond the sides of the picture its last texels go on, but beside a smaller rectangle there is what the picture holds.
struct ResampleSource {
    ResampleSize picture;
    uint32_t left = 0;
    uint32_t top = 0;
    /// A side of 0: the whole picture.
    ResampleSize part = {};

    bool operator==(const ResampleSource&) const = default;
};

/// The rectangle that is read of @p given: cut at the sides of the picture, and the whole picture when nothing is left of it.
ResampleSource SettledResampleSource(const ResampleSource& given);

struct ResampleChoice {
    /// Not where a side of the picture or of the target is 0. What follows then counts for nothing.
    bool drawn = false;
    /// What is drawn, which may not be what was asked.
    ResampleWay way = ResampleWay::Point;
    ProgramPair programs;
    /// The sampler mixes four texels, else it takes the nearest. Both clamp. The cubic reads the middle of its texels.
    bool mixes = false;
};

/**
 * The programs for a way and two sizes.
 *
 * Where a side gets smaller, Point would leave out whole texels: Cubic takes its place. Smooth and Cubic stay what they are down to
 * half the size: every texel counts, all the same at exactly half, and unevenly in between with both. Under half the size Smooth
 * leaves some out and Cubic takes some away from the others.
 * Where both sides keep their size, one read gives each texel as it is, whatever was asked.
 */
ResampleChoice ChooseResample(ResampleWay wanted, const ResampleSource& source, const ResampleSize& target);

/// Each function writes one thing and returns false, with nothing written, when the memory is too small.
/// Vertex stage: by source alone. False as well for a picture without a size.
constexpr size_t RESAMPLE_VERTEX_BYTES = 16;
bool FillResampleVertex(const ResampleSource& source, std::span<std::byte> to);

/// The gamma of a source that holds what is shown: its colours stay as they are.
constexpr float RESAMPLE_SHOWN = 1.0f;
/// That of a source in linear light whose target holds what is shown: a power close to the curve of a screen, not that curve.
constexpr float RESAMPLE_LINEAR = 2.2f;

/// Pixel stage.
///
/// @param gamma  held between 0.1 and 10; RESAMPLE_SHOWN for 0, for less and for what is no number
constexpr size_t RESAMPLE_PIXEL_BYTES = 16;
bool FillResamplePixel(float gamma, std::span<std::byte> to);

/// Slots in the shared arrays.
struct ResampleSlots {
    uint32_t picture = 0;
    /// Takes the nearest texel and clamps, as SceneFrame::nearestSampler.
    uint32_t nearestSampler = 0;
    /// Mixes four texels and clamps, as Frame::clampSampler.
    uint32_t clampSampler = 0;
};

/// Where the caller has put the blocks: addresses the graphics card reads, multiples of 16.
struct ResampleBlocks {
    uint64_t vertex = 0;
    uint64_t pixel = 0;
};

/// The records, RECORD_BYTES each. The registers nobody reads name the same block, picture and sampler.
bool FillResamplePixelRecord(const ResampleChoice& choice, const ResampleSlots& slots, const ResampleBlocks& blocks, std::span<std::byte> to);
bool FillResampleVertexRecord(const ResampleBlocks& blocks, std::span<std::byte> to);

} // namespace ModernPrograms
