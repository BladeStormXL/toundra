#pragma once

// The textures of the interface that ask for more than a rectangle of a file: up to three masks, a sweep around the middle, an amount
// of grey, whole pixels, soft edges, borders that keep their size. The numbers that choose are plain ones, those of a look; this
// turns them into what the program reads. Nothing here knows a graphics device: the caller owns the memory, the addresses, the slots
// and the draw.
//
// The draw: any triangles, no depth, both faces, with
//
//  - vertices, all numbers 32-bit floats but the colour, which may be four 8-bit numbers the device brings to 0 to 1:
//      location 0  three numbers, the place, in the space InterfaceView::toClip starts from
//      location 1  four numbers, the colour, red first
//      location 2  two numbers, where the place falls on the picture: 0 and 1 are its sides, y down
//      location 3  the same on the first mask, 4 on the second, 5 on the third. The program of n masks reads n of them.
//    The clip space is that of Direct3D, y up: on a device where y goes down, a viewport of negative height;
//  - the colours as they are kept. The program changes no colour from or into linear light, in any case: it gives the colour of the
//    picture, mixed with its grey, times that of the vertex. Views of the pictures and of the target that convert nothing (UNORM)
//    give what a plain texture of the interface gives;
//  - a blend that multiplies by the alpha: the colour that comes out is NOT multiplied by it. Source alpha, one minus source alpha to
//    lay over; source alpha, one to add. Masks, sweep and soft edges are in the alpha alone: a draw that does not read it (opaque, or
//    multiplied with what is behind) shows none of them;
//  - for the cut of an alpha key, nothing: this program drops no pixel. Another file has a program for that, which reads a picture, a
//    colour and none of the numbers below, and the client's own draw does the same: no look needs it.
//
// The alpha is that of the picture, times that of the vertex, of each mask, of the four soft edges and of the sweep.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/graphics/device/modern-programs/Frame.h"
#include "engine/graphics/device/modern-programs/Program.h"

namespace ModernPrograms {

constexpr uint32_t MAX_INTERFACE_MASKS = 3;

/// The two programs for a number of masks. No names for more than MAX_INTERFACE_MASKS.
ProgramPair InterfacePrograms(uint32_t masks);

// ---------------------------------------------------------------------------------------------------------------
// A look
// ---------------------------------------------------------------------------------------------------------------

/// Four numbers, one a side. On a picture 0 and 1 are its sides, y down.
struct InterfaceSides {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;
};

constexpr InterfaceSides WHOLE_PICTURE = { 0.0f, 0.0f, 1.0f, 1.0f };

/// What a mask gives where its coordinates are outside its rectangle, along one axis. The numbers are those of the program.
enum class InterfaceOutside : uint32_t {
    /// The side goes on. The program holds the coordinates to the rectangle itself, where a filter still mixes in half of the texel next
    /// to it: for a mask cut from a sheet, give a rectangle half a texel smaller on each side.
    LastPixel = 0,
    Repeats = 1,
    AllShows = 2,
    NothingShows = 3,
    /// Every second time turned over.
    RepeatsMirrored = 5,
};

/**
 * A picture cut in nine: the corners keep their size, the sides and the middle fill what is left. The vertices are those of a plain
 * rectangle, their coordinates going over `part` from side to side.
 */
struct InterfaceSlices {
    /// 0: the picture is laid as its coordinates say, and nothing below counts.
    uint32_t on = 0;
    /// 0: sides and middle are stretched. 1: they repeat, along both axes.
    uint32_t repeats = 0;
    /// The part of the picture that is cut. Left under right and top under bottom: to mirror it, turn the coordinates of the vertices.
    InterfaceSides part = WHOLE_PICTURE;
    /// The width of the borders, in texels of the picture. The two of an axis together are under the texels of the part: past them the middle
    /// is turned over.
    InterfaceSides borders;
    /// The size of what is drawn, in texels of the borders: its size over the size one texel of a border is to have, both in one unit.
    /// Where the borders do not fit they shrink together.
    float drawnAcross = 0.0f;
    float drawnDown = 0.0f;
    /// With `repeats`: how many times the middle comes between the borders, not only whole numbers. InterfaceTimes gives what keeps its
    /// size. The program starts each piece half a texel inside its part; when that is a part of the picture it is less, half a texel times the
    /// share of the picture the part is. Where a piece starts again, a picture with levels is read in a small one: one level, or a sampler held to
    /// the first, leaves no seam.
    float timesAcross = 1.0f;
    float timesDown = 1.0f;
};

struct InterfaceMask {
    /// Where the mask is on its picture. Inside it the alpha of the mask counts, its colour never.
    InterfaceSides rectangle = WHOLE_PICTURE;
    /// At a corner, where both axes are outside: what is said across wins when it is AllShows or NothingShows, then what is said down.
    InterfaceOutside across = InterfaceOutside::LastPixel;
    InterfaceOutside down = InterfaceOutside::LastPixel;
    InterfaceSlices slices;
};

/**
 * All that is asked of a texture. The defaults are a plain texture.
 *
 * It is numbers of 32 bits without a gap. SettledInterfaceLook gives equal looks equal bytes: draws whose settled looks and
 * pictures are the same can go together.
 */
struct InterfaceLook {
    /// How many of the masks below count, from the first on.
    uint32_t masks = 0;
    std::array<InterfaceMask, MAX_INTERFACE_MASKS> mask;

    /// Of the picture itself. When any picture of a draw is sliced, whole pixels are off for it, and a sweep turns around the middle of the
    /// picture before it is cut, so it is bent: neither goes with slices.
    InterfaceSlices slices;

    /// 0: the colours of the picture, 1: its grey, 0.299 red + 0.587 green + 0.114 blue. The colour of the vertices comes after.
    float grey = 0.0f;
    /// 0: smooth. 1: each texel is a flat square. Between them a texel is smooth over 1 - sharp of its way to the next, with a step at its
    /// sides. Under -1, flat squares whose sides are smooth over 2 / (1 - sharp) of a texel: InterfaceSharp gives one pixel. Needs a sampler that
    /// mixes. A sweep takes its angle after this, so its ends follow the squares.
    float sharp = 0.0f;

    /// The sweep: what is drawn goes from one angle to the other. In turns, 0 at the top, 0.25 at the right, as the hand of a
    /// clock. From 0 to 1, and any whole turn or more: all. The same number twice: nothing. `to` under `from`: across the top, by what is
    /// left of `to` - `from` over whole turns, so a whole number of turns under it is nothing too.
    float from = 0.0f;
    float to = 1.0f;
    /// How wide the two ends fade, in turns, half of it on each side of the angle. Held to what is drawn and to what is not, so that
    /// the sweep starts from nothing and ends whole. 0: a hard end. One pixel at a distance of r pixels is 1 / (6.283 r).
    float softEnds = 0.0f;
    /// The rectangle whose middle the sweep turns around, by the coordinates of the picture at the sides of what is drawn: left above right
    /// when it is mirrored. An eighth of a turn is a corner of it, whatever its shape. A picture whose coordinates are turned by a quarter has its
    /// sweep turned with it: the two angles are then to be moved back by as much.
    InterfaceSides swept = WHOLE_PICTURE;

    /// Soft edges: the alpha goes evenly from 0 at a side to 1 this far inside, in the units of the places of the vertices. 0: a hard side.
    InterfaceSides soft;
    /// Where these sides are, in the same units, upright. Nothing may be drawn outside them: the program goes by the distance to the line, so
    /// the picture would come back there.
    InterfaceSides sides;
};

/// No gap anywhere: the numbers, counted.
static_assert(sizeof(InterfaceSlices) == 14 * 4 && sizeof(InterfaceMask) == 20 * 4 && sizeof(InterfaceLook) == 92 * 4);

/**
 * The look as it is drawn: what does not count is back to its default, what is out of its range or no number is brought back into
 * it. Two looks that draw the same by these rules have the same bytes, but for angles that differ by the last digit a number holds.
 * Settling twice changes nothing. Masks past MAX_INTERFACE_MASKS are left out here, without a word: the functions below refuse them.
 */
InterfaceLook SettledInterfaceLook(const InterfaceLook& look);

/// Whether it is a plain texture: the draw the caller has for those gives the same, and needs no program from here.
bool IsPlainInterfaceLook(const InterfaceLook& look);

/// How many times the middle of a sliced picture comes, for its texels to have the size of those of the borders.
///
/// @param drawn    InterfaceSlices::drawnAcross or drawnDown
/// @param borders  the two borders of that axis together, in texels
/// @param texels   the texels of the whole part along that axis
///
/// @return 1 when the borders leave nothing for the middle
float InterfaceTimes(float drawn, float borders, float texels);

/// InterfaceLook::sharp for flat squares with clean sides.
///
/// @param pixels  how many pixels of the screen a texel covers along one axis; 1 or less gives 0
float InterfaceSharp(float pixels);

// ---------------------------------------------------------------------------------------------------------------
// The blocks and the records
// ---------------------------------------------------------------------------------------------------------------

/// Where the draw goes.
struct InterfaceView {
    /// From the places of the vertices to clip space: no perspective, and upright when there are soft edges.
    Matrix toClip;
    /// The viewport as it is on the target: its upper left corner and its size, in pixels, y down, a part of a pixel it is moved
    /// by included. The height is above 0, whatever sign the device is given to turn the picture over.
    float left = 0.0f;
    float top = 0.0f;
    float width = 1.0f;
    float height = 1.0f;
    /// Each corner goes to the nearest corner of a pixel. Only with a viewport that is not moved by a part of a pixel.
    bool wholePixels = false;
};

/// The size of the picture, in texels of the first level its view has: what the program asks the view. With another size the coordinates are
/// off by the ratio of the two.
struct InterfacePicture {
    uint32_t width = 1;
    uint32_t height = 1;
};

/// Each function writes one thing and returns false, with nothing written, when the memory is too small.
/// Vertex stage: by view and size of the picture.
constexpr size_t INTERFACE_VERTEX_BYTES = 96;
bool FillInterfaceVertex(const InterfaceView& view, const InterfacePicture& picture, std::span<std::byte> to);

/// Pixel stage, the same size for every number of masks. The look is settled first. Without soft edges the view does not count, and without
/// slices the size of the picture does not.
///
/// @return false as well for more than MAX_INTERFACE_MASKS masks
constexpr size_t INTERFACE_PIXEL_BYTES = 432;
bool FillInterfacePixel(const InterfaceLook& look, const InterfaceView& view, const InterfacePicture& picture, std::span<std::byte> to);

/// Slots in the shared arrays.
struct InterfaceSlots {
    uint32_t picture = 0;
    uint32_t pictureSampler = 0;
    /// One a mask, from the first on. A sampler that clamps, unless the rectangle of the mask goes past its picture.
    std::array<uint32_t, MAX_INTERFACE_MASKS> masks = {};
    std::array<uint32_t, MAX_INTERFACE_MASKS> maskSamplers = {};
};

/// Where the caller has put the blocks: addresses the graphics card reads, multiples of 16.
struct InterfaceBlocks {
    uint64_t vertex = 0;
    uint64_t pixel = 0;
};

/// The records, RECORD_BYTES each. The registers nobody reads name the picture and the block.
///
/// @param masks  how many masks the draw has; false for more than MAX_INTERFACE_MASKS
bool FillInterfacePixelRecord(uint32_t masks, const InterfaceSlots& slots, const InterfaceBlocks& blocks, std::span<std::byte> to);
bool FillInterfaceVertexRecord(const InterfaceBlocks& blocks, std::span<std::byte> to);

} // namespace ModernPrograms
