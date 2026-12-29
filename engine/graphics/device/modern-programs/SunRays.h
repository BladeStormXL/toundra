#pragma once

// The rays of the sun: where the sky is seen between dark things, light spreads away from the sun over what is in front of it. A
// small picture of the sky is spread a few times along the lines that meet at the sun, and the glare of the sun is multiplied by
// the result. What each step needs, its programs, what they read, and what the caller must do itself. Nothing here knows a
// graphics device: the caller owns the pictures, the memory, the draws and the waits.
//
// What the programs do:
//
//     the mask    1 where the depth along the view is past a number, 0 elsewhere: the sky. One sample a pixel, or the mean of the
//                 four around its corner, which gives soft edges.
//     a spread    0.075 * the sum of 8 samples of the picture before, at 1 to 8 steps from the pixel toward the sun. All sky gives
//                 0.6, so 0.216 after three of them. No sample is the pixel itself.
//     the glare   its texture * the colour of its corners; its alpha is that of both, and with the rays also 4 * their picture at
//                 the place of the pixel on the screen. A picture that is white everywhere gives four times the glare, one of 0.25
//                 the plain glare.
//
// Where it stands in a frame (the numbers of Passes.h):
//
//     1   depth and normals
//     .   the mask and the spreads                   any time after the depth holds all that hides the sun
//     7   blended things, liquids, particles
//         the glare                                  where the caller draws its glare without rays
//     8   what works on the finished picture: the glow, the smoothing of the edges
//
// Each step but the glare is one triangle: three vertices, no buffer of vertices or indices, both faces, no depth, no blending,
// into a picture of DescribeSunRayPictures whose old content does not matter. The glare is the draw the caller already has: its own
// corners, texture and matrix.
//
// The viewport is the whole picture with clip space as Direct3D has it, y up: on a device where y goes down, a viewport of
// negative height (Passes.h).

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/graphics/device/modern-programs/Frame.h"
#include "engine/graphics/device/modern-programs/Passes.h"
#include "engine/graphics/device/modern-programs/Scene.h"

namespace ModernPrograms {

// ---------------------------------------------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------------------------------------------

/// The quality, under the name and with the numbers of a setting of the game. The default is the best.
struct SunRaySettings {
    /// 0: the glare without rays. 1: rays from the mask of one sample. 2: rays from the mask with soft edges. Above 2: 2.
    uint32_t sunShafts = 2;

    bool operator==(const SunRaySettings&) const = default;
};

/// What the caller has, which is no quality.
struct SunRayHas {
    /// The picture of the depth along the view (SceneFrame::viewDepth), NEUTRAL_DEPTH where nothing was drawn. What the caller draws
    /// without writing it there, mountains far behind the ground for one, is sky, and the rays go through it. The mask only compares: the
    /// depth buffer does as well, once all of that is in it, with SunRayValues::skyDepth in its own numbers.
    bool viewDepth = true;
    /// Every program SunRayChoice names is in the player's files. Without one of them there are no rays.
    bool programs = true;
};

/// The light of a place, from the row its lights have for the rays at this hour. The defaults are for a place without a row, and are
/// the numbers most rows have.
struct SunRayLight {
    /// That of the row. Black for a row that has none, which means the colour of the sun itself.
    Vector3 colour;
    /// The first and the second number of the row. That they are a length and a strength is a guess. A number that is not above 0
    /// gives no rays, and the plain glare whole; the rows that want none have 0 in both. Such a row is taken or left, never blended
    /// with another: on the way to 0 the glare would go out, and come back whole at 0.
    float length = 32.0f;
    float strength = 0.75f;
    /// 1 for a row that has a colour, 0 for one that has none. The colour and this one may be blended between the rows of two lights,
    /// by the same weights: the glare then goes from one colour to the other without a jump.
    float colourShare = 0.0f;
};

/// A spread more than these is not planned.
constexpr uint32_t MAX_SUN_RAY_SPREADS = 4;
constexpr Bounds<uint32_t> SUN_RAY_SPREADS_BOUNDS = { 1, MAX_SUN_RAY_SPREADS };

/**
 * Everything the programs do not say. EVERY VALUE HERE IS A GUESS, to be set from pictures: nothing else holds one, and no function
 * needs a change when they move.
 */
struct SunRayValues {
    /// Guess. How many times the mask is spread, held between SUN_RAY_SPREADS_BOUNDS: with fewer the rays are shorter and show their
    /// steps. 4 * 0.6 * 0.6 * 0.6 is 0.86: the plain glare, nearly. Another number would make the glare stronger or weaker by 0.6 a
    /// spread: SunRayChoice::alpha makes up for it, so an open sky has the same glare with any.
    uint32_t spreads = 3;
    /// Guess. The length of the steps of each spread against the others. With 8 times the one before, the 8 samples would become 512 at
    /// even distances if the steps did not get shorter toward the sun; as they do, 8 leaves holes far along a ray. With a reach of a
    /// half or less, 4 leaves none.
    std::array<float, MAX_SUN_RAY_SPREADS> factors = { 1.0f, 4.0f, 16.0f, 64.0f };
    /// Guess. How far the longest spread reads, as a share of the way to the sun, where the row says 32; in proportion to the
    /// row's number, and never past the sun. Twice this is for the rows of 64, so more than a half would leave them less than twice the length.
    float reach = 0.5f;
    /// Guess. What multiplies the alpha of the glare where the row says 0.75, in proportion to the row's number. 1: with three
    /// spreads an open sky has nearly the glare it has without rays.
    float strength = 1.0f;
    /// Guess. From this depth on it is the sky: a little before the depth of what was not drawn, in the numbers of the picture the mask reads.
    float skyDepth = NEUTRAL_DEPTH - 0.5f;
    /// Guess. The size of the pictures: Screen, Half or Quarter, which any other is taken for.
    PictureScale scale = PictureScale::Quarter;
    /// Guess. One number is enough, the glare reads no other. With R8 the last picture has 55 steps between nothing and an open
    /// sky, which the glare multiplies by 4: they may be seen.
    PictureFormat format = PictureFormat::R16Float;
    /// Guess. The sun out of the picture: the rays are whole while it is no farther from the middle than the first, 1 being the
    /// edge, and gone at the second.
    float fadeStart = 1.0f;
    float fadeEnd = 1.5f;
    /// Guess. The sine of the height of the sun from which on the rays are whole. They are gone where it is on the horizon.
    float wholeHeight = 0.05f;
    /// Guess. The glare is added to the scene, its colour times its alpha, as the caller's own glare. False: mixed with it by
    /// its alpha.
    bool added = true;
    /// Guess. The caller also lowers the glare with rays by how much of the sun is hidden, as the plain one. False: the mask does
    /// it alone, and nothing is lowered twice.
    bool loweredWhenHidden = false;
};

// ---------------------------------------------------------------------------------------------------------------
// The choice
// ---------------------------------------------------------------------------------------------------------------

/// Where the sun stands in the picture.
struct SunPlace {
    /// False: behind the eye, on the horizon or under it, too far out of the picture, or no direction. The rest is 0.
    bool shown = false;
    /// In clip space, already divided: -1 left and bottom, 1 right and top. May be outside.
    float x = 0.0f;
    float y = 0.0f;
    /// 1 where the sun is well in the picture, and down to 0, without a jump, where shown becomes false.
    float share = 0.0f;

    bool operator==(const SunPlace&) const = default;
};

/// @param towardSun  from the eye toward the sun that is seen, in the world's axes, any length
SunPlace FindSun(const Frame& frame, const Vector3& towardSun, const SunRayValues& values = {});

/// What the caller does with the glare of the sun.
enum class SunGlareDraw : uint8_t {
    /// Nothing: rays are wanted, and the sun is where they have faded out.
    None,
    /// The glare without rays. The caller's own drawing, texture * colour of the corners, gives the same as the program.
    Plain,
    /// The mask, the spreads, then the glare with their picture.
    WithRays,
};

/// The pictures of the steps: the depth of the scene, and the two of DescribeSunRayPictures.
enum class SunRayPicture : uint8_t {
    ViewDepth,
    First,
    Second,
};

/// One draw of a triangle. The picture it writes is read by the next one.
struct SunRayStep {
    SunRayPicture reads = SunRayPicture::ViewDepth;
    SunRayPicture writes = SunRayPicture::First;

    bool operator==(const SunRayStep&) const = default;
};

struct SunRayChoice {
    SunGlareDraw glareDraw = SunGlareDraw::None;
    /// The programs of the glare, without or with rays. No name with None.
    ProgramPair glare;

    // Only with WithRays.
    ProgramPair mask;
    ProgramPair spread;
    /// The mask is step 0, spread i is step 1 + i. The glare reads the picture the last step writes.
    uint32_t stepCount = 0;
    std::array<SunRayStep, 1 + MAX_SUN_RAY_SPREADS> steps;

    SunPlace sun;
    /// The share of the way to the sun the longest spread reads.
    float reach = 0.0f;
    /// What multiplies the alpha of the corners of the glare: the strength, and what makes up for the number of the spreads. May be over 1.
    float alpha = 1.0f;
    /// What replaces their colour, and how much of theirs it takes away.
    Vector3 colour;
    float colourShare = 0.0f;

    /// The picture the glare reads.
    SunRayPicture Result() const { return this->stepCount ? this->steps[this->stepCount - 1].writes : SunRayPicture::First; }
};

/**
 * What to draw for the sun this frame. With a level of 0, without what the rays need, or where the light has none: Plain, wherever the
 * sun is. The glare of a moon is always Plain (SunGlarePrograms).
 *
 * @param towardSun  as FindSun has it
 */
SunRayChoice ChooseSunRays(const SunRaySettings& settings, const SunRayHas& has, const Frame& frame, const Vector3& towardSun, const SunRayLight& light = {}, const SunRayValues& values = {});

ProgramPair SunGlarePrograms(bool withRays);

/// A colour of a corner of the glare, red to alpha, from the one the caller gives it without rays.
std::array<float, 4> SunGlareColour(const SunRayChoice& choice, const std::array<float, 4>& plain);

/// The two pictures the steps write in turn, both alike: one level, made again when the size changes. A width of 0: none.
struct SunRayPictures {
    uint32_t width = 0;
    uint32_t height = 0;
    PictureFormat format = PictureFormat::R16Float;
    /// Of both.
    uint64_t bytes = 0;

    bool operator==(const SunRayPictures&) const = default;
};

SunRayPictures DescribeSunRayPictures(const SunRaySettings& settings, const SunRayHas& has, uint32_t width, uint32_t height, const SunRayValues& values = {});

// ---------------------------------------------------------------------------------------------------------------
// The blocks and the records
// ---------------------------------------------------------------------------------------------------------------
//
// Each function writes one thing and returns false, with nothing written, when the memory is too small.

/// Vertex stage of the mask and of the spreads. Never changes: it turns the places of the pixels the way pictures are laid, y down,
/// which the program of the spreads takes them for.
constexpr size_t SUN_RAY_CORNERS_BYTES = 16;
bool FillSunRayCorners(std::span<std::byte> to);

/// Pixel stage of the mask. Changes with the values alone.
constexpr size_t SUN_RAY_MASK_BYTES = 48;
bool FillSunRayMask(const SunRayValues& values, std::span<std::byte> to);

/// Pixel stage of the spreads: the same for all of them, new with the place of the sun.
constexpr size_t SUN_RAY_SPREAD_BYTES = 48;
bool FillSunRaySpread(const SunRayChoice& choice, const SunRayValues& values, std::span<std::byte> to);

/// Pixel stage of the spreads: the factor of each, SUN_RAY_FACTOR_BYTES apart. Changes with the values alone.
constexpr size_t SUN_RAY_FACTOR_BYTES = 16;
constexpr size_t SUN_RAY_FACTORS_BYTES = SUN_RAY_FACTOR_BYTES * MAX_SUN_RAY_SPREADS;
bool FillSunRayFactors(const SunRayValues& values, std::span<std::byte> to);

/// Vertex stage of the glare: from the space of its corners to clip space, laid as Matrix. The vertices: the place at location 0, three
/// numbers; the colour at 1, four; the coordinates at 2, two.
constexpr size_t SUN_GLARE_VERTEX_BYTES = 64;
bool FillSunGlareVertex(const Matrix& toClip, std::span<std::byte> to);

/// A block of zeros this long is read by the pixel programs of the glare.
constexpr size_t SUN_RAY_ZERO_BYTES = LIGHT_BYTES;

/// Where the caller has put the blocks: addresses the graphics card reads, multiples of 16.
struct SunRayBlocks {
    uint64_t corners = 0;
    uint64_t mask = 0;
    uint64_t spread = 0;
    uint64_t factors = 0;
    uint64_t glareVertex = 0;
    /// SUN_RAY_ZERO_BYTES of zeros, also given to the registers nobody reads.
    uint64_t zeros = 0;
};

/// The record of the vertex stage of every step.
bool FillSunRayVertexRecord(const SunRayBlocks& blocks, std::span<std::byte> to);

/**
 * The record of the pixel stage of a step.
 *
 * @param step     the number of the step: 0 the mask
 * @param picture  the slot of the picture the step reads. The mask reads it with SceneFrame::nearestSampler, a spread with
 *                 Frame::clampSampler, which must mix four texels
 */
bool FillSunRayPixelRecord(const SceneFrame& frame, uint32_t step, uint32_t picture, const SunRayBlocks& blocks, std::span<std::byte> to);

bool FillSunGlareVertexRecord(const SunRayBlocks& blocks, std::span<std::byte> to);

/// Slots in the shared arrays.
struct SunGlareSlots {
    uint32_t texture = 0;
    /// The sampler of the texture.
    uint32_t sampler = 0;
    /// The picture of SunRayChoice::Result. Not read by the plain programs. For the program with rays and no rays to give it, a
    /// flat picture of 0.25 gives the plain glare; never a white one, nor a black one, which gives nothing.
    uint32_t rays = 0;
};

/// The rays are read with Frame::clampSampler.
bool FillSunGlarePixelRecord(const SceneFrame& frame, const SunGlareSlots& slots, const SunRayBlocks& blocks, std::span<std::byte> to);

} // namespace ModernPrograms
