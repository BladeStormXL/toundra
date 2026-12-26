#pragma once

// The last copy of a frame, from the picture everything was drawn into to the image of the window, drawn so that a picture
// with more than 8 bits a colour shows no steps in a window of 8 bits. The program of the clouds is that copy once its sun is
// off: a picture times the colour of the corners, plus a noise. Nothing here knows a graphics device: the caller owns the
// pictures, the memory and the draw.
//
// The draw: a list of one triangle, three vertices without indices, both faces, no depth, no blending, into the image of the
// window, after everything that is seen, the interface too. The caller must give
//
//  - a viewport over the whole image, not moved by a part of a pixel, with clip space as Direct3D has it, y up: on a device
//    where y goes down, a viewport of negative height (Passes.h). The corners cover it whatever its size;
//  - a view of the window's image, and one of the scene, that convert nothing (UNORM). The colours are copied as they are
//    kept: a view that brings them out of linear light or into it changes them all.
//
// Without the program the caller keeps its plain copy, which rounds.

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/graphics/device/modern-programs/Program.h"
#include "engine/graphics/device/modern-programs/Sky.h"

namespace ModernPrograms {

/// The strength of the noise, by what the window keeps of a colour.
enum class LastCopyNoise : uint8_t {
    /// A plain copy: a window of 10 bits, a scene of 8 bits of the size of the window, or no noise wanted.
    None,
    /// One unit of 8 bits from end to end, half of it to each side.
    Byte,
};

/// The two programs, both of the clouds.
ProgramPair LastCopyPrograms();

/// The two streams of the three corners, one after the other, laid as those of the clouds: the places, three floats each; from
/// LAST_COPY_SECOND_STREAM on, the colour, white, and the coordinates, SKY_CLOUD_VERTEX_BYTES each. The same for every size of
/// window: filled once.
constexpr uint32_t LAST_COPY_VERTICES = 3;
constexpr size_t LAST_COPY_SECOND_STREAM = LAST_COPY_VERTICES * sizeof(Vector3);
constexpr size_t LAST_COPY_VERTEX_BYTES = LAST_COPY_SECOND_STREAM + LAST_COPY_VERTICES * SKY_CLOUD_VERTEX_BYTES;

/// Each function writes one thing and returns false, with nothing written, when the memory is too small.
bool FillLastCopyVertices(std::span<std::byte> to);

/// Vertex stage: the corners are given in clip space already. Never changes.
constexpr size_t LAST_COPY_VIEW_BYTES = 64;
bool FillLastCopyView(std::span<std::byte> to);

/// Pixel stage: changes with the noise alone.
constexpr size_t LAST_COPY_PIXEL_BYTES = SKY_CLOUD_PIXEL_BYTES;
bool FillLastCopyPixel(LastCopyNoise noise, std::span<std::byte> to);

/**
 * The pattern of the noise: a picture of 128 by 128, four numbers of 8 bits a texel, UNORM, one level.
 *
 * It is not the pattern of the sky. The program bends what it reads so that an even pattern gives a noise in a triangle, two
 * units wide: on black, which cannot go down, one pixel in eight would then rise by a unit, and on white one in eight would
 * fall. This one is bent the other way first. The noise comes out even and one unit wide, which is all it takes for the mean
 * of a flat colour to be that colour. Black stays black and white stays white: seen on two cards, which round exactly at both
 * ends. Between them they round up to a tenth of a unit early or late, so a scene of 8 bits does not pass as it is: a few pixels
 * in a hundred move by one unit. So do those of what has 8 bits itself, as the interface, in a scene of 10 bits.
 */
constexpr uint32_t LAST_COPY_PATTERN_SIDE = 128;
constexpr size_t LAST_COPY_PATTERN_BYTES = size_t{ LAST_COPY_PATTERN_SIDE } * LAST_COPY_PATTERN_SIDE * 4;
bool FillLastCopyPattern(std::span<std::byte> to);

/// Slots in the shared arrays.
struct LastCopySlots {
    /// The picture everything was drawn into.
    uint32_t scene = 0;
    /// The picture of FillLastCopyPattern. With LastCopyNoise::None it is read and not used: any picture of that size or more.
    uint32_t pattern = 0;
    /// Clamps. Where the scene and the window have one size, the nearest texel and the mix of four both give the pixel itself;
    /// where they differ, the mix scales the picture as a plain copy with a filter does.
    uint32_t sampler = 0;
    /// A flat black picture, for what is not read.
    uint32_t black = 0;
};

/// Where the caller has put the blocks: addresses the graphics card reads, multiples of 16.
struct LastCopyBlocks {
    uint64_t view = 0;
    uint64_t pixel = 0;
    /// SKY_ZERO_BYTES of zeros: the pixel program reads one of them, and they stand for the registers nobody reads.
    uint64_t zeros = 0;
};

/// The records, RECORD_BYTES each.
bool FillLastCopyPixelRecord(const LastCopySlots& slots, const LastCopyBlocks& blocks, std::span<std::byte> to);
bool FillLastCopyVertexRecord(const LastCopyBlocks& blocks, std::span<std::byte> to);

} // namespace ModernPrograms
