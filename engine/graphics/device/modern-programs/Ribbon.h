#pragma once

// The ribbons of the newer models: the trail a point of a model leaves behind it. What a draw needs, its programs, what they read,
// and how the points of a trail become the curves the vertex program follows. Nothing here knows a graphics device: the caller owns
// the pictures, the memory and the draws.
//
// What the programs do:
//
//     the vertices  no vertex holds a place: a vertex is a number, whose lowest bit is the side of the ribbon and whose rest is
//                   the step along it. Each side is a cubic between two points of the trail, cut in even steps. The age, the first
//                   coordinate and a drop in height go straight from one point to the next. The colour goes straight from the one at birth
//                   to the one at the end of the life, by the age, for a whole draw: neither is held to 0 to 1.
//     the pixels    one texture: texture * colour, alpha = the two alphas multiplied.
//                   three textures: 4 * the three textures * colour, and the same with the alphas. Two of them at half show the
//                   third as it is.
//                   In linear light each texture and the colour are brought to it, the 4 is not.
//                   With the soft edge, both the colour and the alpha times (yards to what is behind, 0 to 1) to the power 0.7: the yard
//                   and the power are in the program, and no block changes them.
//                   No fog and no light.
//
// The colour of a trail: each point keeps the colour and the alpha it was born with. The ribbons of the stock files do so: a new edge takes
// the colour of the moment, and what ages it after that changes its height, its age and its coordinate alone. A draw has one line of
// colours, so it holds the pieces whose colours lie on one, and its two colours are that line at the birth and at the end of the life. Where
// the colours leave the line, another draw begins (MakeRibbonParts): of the same curve, whose block does not hold the colours, from another
// vertex on. A trail of one colour is not cut for it. The fading of the whole model
// is of the moment and no colour of a birth: it multiplies all of them alike.
//
// What the programs do not say, and what is done here in its place:
//
//   - which cubic the newer clients make: they make it before the program runs. Here it goes through every point, its slope at a point is
//     that of the line between the two neighbours over their ages, and at the two ends that of the last piece.
//   - in how many steps a piece is cut: RIBBON_STEPS, or as many as the caller asks for between RIBBON_STEPS_BOUNDS.
//   - the first coordinate: the caller gives it apart from the age, by a rule the program does not show. Here it is the share of the life,
//     as in the ribbons of the stock files. So a trail younger than its life ends in the middle of its textures, and one that fades out
//     toward its end is cut in a straight line there.
//   - the end of the life: the last piece is cut there, before it is handed over. The program can cut it itself, but not the point it ends in.
//   - how a trail with more points than a block holds is drawn: here with several blocks, whose draws share the point they meet in.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>
#include "engine/graphics/device/modern-programs/Frame.h"
#include "engine/graphics/device/modern-programs/Scene.h"

namespace ModernPrograms {

/// A block has room for one piece more, which holds the point the last one ends in.
constexpr uint32_t RIBBON_MOST_PIECES = 22;
constexpr uint32_t RIBBON_STEPS = 4;
/// With one step a piece is straight; the more steps, the rounder and the more vertices. What is outside is held to the nearer one.
constexpr Bounds<uint32_t> RIBBON_STEPS_BOUNDS = { 1, 8 };
constexpr uint32_t RIBBON_MOST_TEXTURES = 3;

/// How far the line of a draw may be from the colour of a point: half a step of 8 bits.
constexpr float RIBBON_COLOUR_TOLERANCE = 0.5f / 255.0f;

constexpr size_t RIBBON_LOOK_BYTES = 13 * 16;
constexpr size_t RIBBON_CURVE_BYTES = 209 * 16;
constexpr size_t RIBBON_PIXEL_BYTES = 16;

/// Red, green, blue and alpha.
using RibbonColour = std::array<float, 4>;

/// A place of the trail, the two sides of the ribbon there. Side 0 has the second coordinate 0, side 1 has 1.
struct RibbonPoint {
    std::array<Vector3, 2> sides;
    /// In seconds.
    float age = 0.0f;
    /// That of its birth. None below 0.
    RibbonColour colour = { 1.0f, 1.0f, 1.0f, 1.0f };
};

/// Between two points: for each side the four numbers of c[0] + c[1] t + c[2] t^2 + c[3] t^3, t from 0 to 1.
struct RibbonPiece {
    std::array<std::array<Vector3, 4>, 2> sides;
    /// Where it ends: the place the next piece begins at to the last bit, so that no gap shows between two draws.
    std::array<Vector3, 2> ends;
    /// The ages at both ends, as shares of the life.
    float from = 0.0f;
    float to = 0.0f;
    RibbonColour colourFrom = { 1.0f, 1.0f, 1.0f, 1.0f };
    RibbonColour colourTo = { 1.0f, 1.0f, 1.0f, 1.0f };
};

/// What one draw holds of a ribbon: pieces of one curve block.
struct RibbonPart {
    uint32_t pieces = 0;
    /// The ends of the line its colours lie on. They may be below 0 and above 1 where the draw does not reach.
    RibbonColour colourAtBirth = { 1.0f, 1.0f, 1.0f, 1.0f };
    RibbonColour colourAtEnd = { 1.0f, 1.0f, 1.0f, 1.0f };
};

/**
 * Makes the curve of a trail and adds its pieces to a list.
 *
 * @param points  from the newest to the oldest. One past the end of the life is where the last piece leads to
 * @param life    in seconds
 * @return how many pieces: none for a trail of one point, or for one without a life
 */
uint32_t MakeRibbonCurve(std::span<const RibbonPoint> points, float life, std::vector<RibbonPiece>& to);

/// The curve blocks of a ribbon: each but the last one holds RIBBON_MOST_PIECES.
constexpr uint32_t RibbonCurves(size_t pieces) {
    return static_cast<uint32_t>((pieces + RIBBON_MOST_PIECES - 1) / RIBBON_MOST_PIECES);
}

/**
 * Cuts the pieces of a ribbon into draws and adds these to a list: a new one where a curve block is full, and where the colours leave the
 * line of the pieces before by more than RIBBON_COLOUR_TOLERANCE.
 *
 * @return how many draws
 */
uint32_t MakeRibbonParts(std::span<const RibbonPiece> pieces, std::vector<RibbonPart>& to);
/// The same with one draw for each curve block, on the line from its first colour to its last: for want of room.
uint32_t MakeCoarseRibbonParts(std::span<const RibbonPiece> pieces, std::vector<RibbonPart>& to);

/// What there is room for.
struct RibbonRoom {
    uint32_t curves = 0;
    uint32_t parts = 0;
};

/// Where a ribbon has its pieces and its draws in the lists of a pass. The draws have its pieces one after the other.
struct RibbonCut {
    uint32_t firstPiece = 0;
    uint32_t pieceCount = 0;
    uint32_t firstPart = 0;
    /// None for a ribbon without room: nothing of it is drawn.
    uint32_t partCount = 0;
};

/**
 * Cuts the ribbons of a pass into draws. Without room for all draws, the nearest ribbons have theirs, and the others one for each curve
 * block. Without room for these either, the furthest are left out.
 *
 * @param pieces   of all ribbons
 * @param ribbons  from the furthest to the nearest, with their pieces. Their draws are written
 * @param parts    the draws are added to it
 */
void CutRibbons(std::span<const RibbonPiece> pieces, std::span<RibbonCut> ribbons, RibbonRoom room, std::vector<RibbonPart>& parts);

/// How a texture lies on a ribbon: coordinates * scale + move. The first goes from 0 at the birth to 1 at the end of the life, the second
/// across the ribbon. The program has no room for a turn.
struct RibbonLayer {
    Vector2 scale = { 1.0f, 1.0f };
    Vector2 move;
    /// The slot of the picture in the shared image array.
    uint32_t picture = 0;
    bool clampU = false;
    bool clampV = false;
};

/// What a ribbon looks like, its colours aside.
struct RibbonLook {
    /// One or three.
    uint32_t textures = 1;
    std::array<RibbonLayer, RIBBON_MOST_TEXTURES> layers;
    /// Its edge fades where it comes near what is behind it. It needs SceneFrame::viewDepth.
    bool softEdge = false;
};

/// How many textures the programs take of those a file names: three, or the first alone. With two there is no program.
constexpr uint32_t RibbonTextures(size_t named) {
    return named >= RIBBON_MOST_TEXTURES ? RIBBON_MOST_TEXTURES : 1;
}

ProgramPair RibbonPrograms(uint32_t textures, bool softEdge);

/// Of a triangle strip, numbered from 0 in one attribute of 32 bits without a sign at location 0. The steps of a draw are those of its
/// curve block, here and in RibbonFirstVertex.
constexpr uint32_t RibbonVertices(uint32_t pieces, uint32_t steps = RIBBON_STEPS) {
    return pieces ? 2 * (pieces * RIBBON_STEPS_BOUNDS.Hold(steps, RIBBON_STEPS) + 1) : 0;
}

/// The vertex a draw begins with whose curve block has so many pieces before its own. The program knows a vertex by the number the draw
/// gives it alone, so a draw may begin at any piece. The last step of a draw is the first of the piece after it.
constexpr uint32_t RibbonFirstVertex(uint32_t piecesBefore, uint32_t steps = RIBBON_STEPS) {
    return 2 * piecesBefore * RIBBON_STEPS_BOUNDS.Hold(steps, RIBBON_STEPS);
}

/// Of the longest draw with the most steps.
constexpr uint32_t RIBBON_MOST_VERTICES = RibbonVertices(RIBBON_MOST_PIECES, RIBBON_STEPS_BOUNDS.most);

/**
 * Vertex stage, register 0.
 *
 * @param toView      from the space of the points to view space
 * @param viewToClip  clip space with y up, or a soft edge looks for what is behind it upside down
 */
bool FillRibbonLook(const Matrix& toView, const Matrix& viewToClip, const RibbonLook& look, const RibbonPart& part, std::span<std::byte> to);
/// Vertex stage, register 1. @param pieces  RIBBON_MOST_PIECES at most. @return false for none and for more
bool FillRibbonCurve(std::span<const RibbonPiece> pieces, std::span<std::byte> to, uint32_t steps = RIBBON_STEPS);
/// Pixel stage, register 1.
bool FillRibbonPixel(bool linear, std::span<std::byte> to);

/// The addresses of the blocks the records name.
struct RibbonBlocks {
    uint64_t look = 0;
    uint64_t curve = 0;
    uint64_t pixel = 0;
    /// Zeros. The pixel program looks there for a switch that shows the edges of the triangles.
    uint64_t unread = 0;
};

/// The records, RECORD_BYTES each.
bool FillRibbonVertexRecord(const SceneFrame& frame, const RibbonBlocks& blocks, std::span<std::byte> to);
bool FillRibbonPixelRecord(const SceneFrame& frame, const RibbonLook& look, const RibbonBlocks& blocks, std::span<std::byte> to);

} // namespace ModernPrograms
