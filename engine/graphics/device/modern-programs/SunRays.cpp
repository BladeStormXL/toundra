#include "engine/graphics/device/modern-programs/SunRays.h"

#include <algorithm>
#include <cmath>
#include "engine/graphics/device/modern-programs/FrameBlocks.h"

namespace ModernPrograms {

namespace {

/// The entries of the vertex program: one gives the places of the pixels with y up, the other scales them first.
constexpr ProgramName CORNERS_PROGRAM = { "sunshafts", 1, Stage::Vertex };
constexpr std::string_view MASK_CONTAINER = "sunshaftsmask";
constexpr ProgramName SPREAD_PROGRAM = { "sunshaftspropagate", 0, Stage::Pixel };
constexpr std::string_view GLARE_CONTAINER = "glare";

/// The numbers of a row that has nothing of its own: those the values of SunRayValues are for.
constexpr SunRayLight USUAL;
/// The greatest strength a row of the files has. A damaged one gives no more light than that.
constexpr float MOST_STRENGTH = 1.0f;
/// More than any light needs, so that what multiplies it after stays a number.
constexpr float MOST_ALPHA = 1.0e6f;

/// What the program of the spreads does: this many samples, and a number of its own on each step.
constexpr float SAMPLES = 8.0f;
constexpr float STEP_FACTOR = 135.0f;
/// Clip space is two wide, a picture one.
constexpr float PICTURE_OF_CLIP = 0.5f;

/// What a spread leaves of an open sky, and what gives the glare of 1 to 4 spreads the strength three of them have.
constexpr float LEFT_BY_A_SPREAD = 0.6f;
constexpr std::array<float, MAX_SUN_RAY_SPREADS> STRENGTH_OF_SPREADS = { LEFT_BY_A_SPREAD * LEFT_BY_A_SPREAD, LEFT_BY_A_SPREAD, 1.0f, 1.0f / LEFT_BY_A_SPREAD };

/// The registers.
constexpr uint32_t BLOCK = 1;
constexpr uint32_t FACTOR_BLOCK = 2;
constexpr uint32_t RAYS_IMAGE = 1;

/// Nearer than this to the plane of the eye the sun is behind it: its place in the picture has no end there.
constexpr float LEAST_FORWARD = 0.001f;

struct MaskBlock {
    Row unread;
    /// x: from this depth on it is the sky.
    Row threshold;
    /// From the place of a pixel to the coordinates of the picture: what multiplies it, then what is added.
    Row coordinates;
};

static_assert(sizeof(MaskBlock) == SUN_RAY_MASK_BYTES);

struct SpreadBlock {
    /// x, y: what multiplies a step across and down. Unequal ones would bend the lines away from the sun. z, w: a shift of what is read.
    Row stepAndShift;
    /// x, y: the place of the sun, y up, against the places of the pixels, y down.
    Row sun;
    /// x: multiplies the steps.
    Row length;
};

static_assert(sizeof(SpreadBlock) == SUN_RAY_SPREAD_BYTES);

/// 0 at @p from and before it, 1 at @p to and after it, without a corner.
float Smooth(float from, float to, float value) {
    const float t = std::clamp((value - from) / std::max(to - from, 1.0e-6f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

uint32_t Spreads(const SunRayValues& values) {
    return SUN_RAY_SPREADS_BOUNDS.Hold(values.spreads, SunRayValues().spreads);
}

/// @p value, or @p usual for what is no number.
float Number(float value, float usual) {
    return std::isfinite(value) ? value : usual;
}

/// 0 to @p most: a product too large for a number is the most, and one that is none is 0.
float Held(float product, float most) {
    return product > 0.0f ? std::min(product, most) : 0.0f;
}

float Factor(const SunRayValues& values, size_t spread) {
    return Number(values.factors[spread], SunRayValues().factors[spread]);
}

bool CanHaveRays(const SunRaySettings& settings, const SunRayHas& has) {
    return settings.sunShafts != 0 && has.viewDepth && has.programs;
}

Record MakeUnread(const SunRayBlocks& blocks, const SceneFrame& frame) {
    return MakeUnreadRecord(blocks.zeros, frame.black, frame.frame.clampSampler);
}

} // namespace

SunPlace FindSun(const Frame& frame, const Vector3& towardSun, const SunRayValues& values) {
    SunPlace place;
    const float length = std::sqrt(towardSun.x * towardSun.x + towardSun.y * towardSun.y + towardSun.z * towardSun.z);

    // Written so that what is no number has no place either.
    if (!(length > 0.0f) || !std::isfinite(length)) {
        return place;
    }

    const std::array<float, 3> world = { towardSun.x / length, towardSun.y / length, towardSun.z / length };
    std::array<float, 3> view = {};
    std::array<float, MATRIX_SIDE> clip = {};

    // A direction: what the matrices add to a place is left out.
    for (uint32_t row = 0; row < MATRIX_MOVE_ROW; row++) {
        for (uint32_t column = 0; column < view.size(); column++) {
            view[column] += world[row] * At(frame.groundToView, row, column);
        }
    }

    for (uint32_t row = 0; row < MATRIX_MOVE_ROW; row++) {
        for (uint32_t column = 0; column < MATRIX_SIDE; column++) {
            clip[column] += view[row] * At(frame.viewToClip, row, column);
        }
    }

    if (!(clip[3] > LEAST_FORWARD)) {
        return place;
    }

    const float x = clip[0] / clip[3];
    const float y = clip[1] / clip[3];
    const float outside = 1.0f - Smooth(values.fadeStart, values.fadeEnd, std::max(std::abs(x), std::abs(y)));
    const float share = outside * Smooth(0.0f, values.wholeHeight, world[2]);

    if (!(share > 0.0f)) {
        return place;
    }

    return { true, x, y, share };
}

ProgramPair SunGlarePrograms(bool withRays) {
    return { { GLARE_CONTAINER, 0, Stage::Vertex }, { GLARE_CONTAINER, withRays ? 1u : 0u, Stage::Pixel } };
}

SunRayChoice ChooseSunRays(const SunRaySettings& settings, const SunRayHas& has, const Frame& frame, const Vector3& towardSun, const SunRayLight& light, const SunRayValues& values) {
    SunRayChoice choice;

    if (!CanHaveRays(settings, has) || !(light.length > 0.0f) || !(light.strength > 0.0f)) {
        choice.glareDraw = SunGlareDraw::Plain;
        choice.glare = SunGlarePrograms(false);
        return choice;
    }

    const SunPlace sun = FindSun(frame, towardSun, values);

    if (!sun.shown) {
        return choice;
    }

    choice.glareDraw = SunGlareDraw::WithRays;
    choice.glare = SunGlarePrograms(true);
    choice.mask = { CORNERS_PROGRAM, { MASK_CONTAINER, settings.sunShafts == 1 ? 0u : 1u, Stage::Pixel } };
    choice.spread = { CORNERS_PROGRAM, SPREAD_PROGRAM };
    choice.stepCount = 1 + Spreads(values);

    // The mask goes into the first picture, and each spread into the one it does not read.
    for (uint32_t step = 1; step < choice.stepCount; step++) {
        const bool odd = step % 2 != 0;
        choice.steps[step] = { odd ? SunRayPicture::First : SunRayPicture::Second, odd ? SunRayPicture::Second : SunRayPicture::First };
    }

    choice.sun = sun;
    choice.reach = Held(Number(values.reach, SunRayValues().reach) * light.length / USUAL.length, 1.0f);
    choice.alpha = Held(Number(values.strength, SunRayValues().strength) * std::min(light.strength, MOST_STRENGTH) / USUAL.strength, MOST_ALPHA) * sun.share * STRENGTH_OF_SPREADS[Spreads(values) - 1];
    choice.colour = light.colour;
    choice.colourShare = std::clamp(light.colourShare, 0.0f, 1.0f);
    return choice;
}

std::array<float, 4> SunGlareColour(const SunRayChoice& choice, const std::array<float, 4>& plain) {
    const float left = 1.0f - choice.colourShare;
    return { plain[0] * left + choice.colour.x, plain[1] * left + choice.colour.y, plain[2] * left + choice.colour.z, plain[3] * choice.alpha };
}

SunRayPictures DescribeSunRayPictures(const SunRaySettings& settings, const SunRayHas& has, uint32_t width, uint32_t height, const SunRayValues& values) {
    if (!CanHaveRays(settings, has) || width == 0 || height == 0) {
        return {};
    }

    const PictureScale scale = std::min(values.scale, PictureScale::Quarter);
    SunRayPictures pictures = { ScaledSize(width, scale), ScaledSize(height, scale), values.format };
    pictures.bytes = uint64_t{ 2 } * pictures.width * pictures.height * PictureFormatBytes(pictures.format);
    return pictures;
}

bool FillSunRayCorners(std::span<std::byte> to) {
    // The program of the spreads takes the places it is given for those of a picture, y down, and adds the place of the sun, y up. With
    // the entry that does not scale it would read every picture upside down.
    static_assert(sizeof(Row) == SUN_RAY_CORNERS_BYTES);
    return Give(Row{ 1.0f, -1.0f, 0.0f, 0.0f }, to);
}

bool FillSunRayMask(const SunRayValues& values, std::span<std::byte> to) {
    MaskBlock block;
    block.threshold.x = Number(values.skyDepth, SunRayValues().skyDepth);
    block.coordinates = { PICTURE_OF_CLIP, PICTURE_OF_CLIP, PICTURE_OF_CLIP, PICTURE_OF_CLIP };
    return Give(block, to);
}

bool FillSunRaySpread(const SunRayChoice& choice, const SunRayValues& values, std::span<std::byte> to) {
    float longest = 1.0e-6f;

    for (uint32_t spread = 0; spread < Spreads(values); spread++) {
        longest = std::max(longest, Factor(values, spread));
    }

    // So that the last sample of the longest spread is at the share of the way to the sun the length says.
    const float step = PICTURE_OF_CLIP / (STEP_FACTOR * SAMPLES * longest);

    SpreadBlock block;
    block.stepAndShift = { step, step, 0.0f, 0.0f };
    block.sun = { choice.sun.x, choice.sun.y, 0.0f, 0.0f };
    block.length.x = choice.reach;
    return Give(block, to);
}

bool FillSunRayFactors(const SunRayValues& values, std::span<std::byte> to) {
    std::array<Row, MAX_SUN_RAY_SPREADS> rows;
    static_assert(sizeof(rows) == SUN_RAY_FACTORS_BYTES);

    for (size_t spread = 0; spread < rows.size(); spread++) {
        rows[spread].x = Factor(values, spread);
    }

    return Give(rows, to);
}

bool FillSunGlareVertex(const Matrix& toClip, std::span<std::byte> to) {
    static_assert(sizeof(Matrix) == SUN_GLARE_VERTEX_BYTES);
    return Give(toClip, to);
}

bool FillSunRayVertexRecord(const SunRayBlocks& blocks, std::span<std::byte> to) {
    Record record = MakeUnreadRecord(blocks.zeros, 0, 0);
    record.blocks[BLOCK] = blocks.corners;
    return Give(record, to);
}

bool FillSunRayPixelRecord(const SceneFrame& frame, uint32_t step, uint32_t picture, const SunRayBlocks& blocks, std::span<std::byte> to) {
    if (step > MAX_SUN_RAY_SPREADS) {
        return false;
    }

    Record record = MakeUnread(blocks, frame);
    record.images[0] = picture;

    if (step == 0) {
        record.blocks[BLOCK] = blocks.mask;
        record.samplers[0] = frame.nearestSampler;
    } else {
        record.blocks[BLOCK] = blocks.spread;
        record.blocks[FACTOR_BLOCK] = blocks.factors + (step - 1) * SUN_RAY_FACTOR_BYTES;
    }

    return Give(record, to);
}

bool FillSunGlareVertexRecord(const SunRayBlocks& blocks, std::span<std::byte> to) {
    Record record = MakeUnreadRecord(blocks.zeros, 0, 0);
    record.blocks[BLOCK] = blocks.glareVertex;
    return Give(record, to);
}

bool FillSunGlarePixelRecord(const SceneFrame& frame, const SunGlareSlots& slots, const SunRayBlocks& blocks, std::span<std::byte> to) {
    Record record = MakeUnread(blocks, frame);
    record.images[0] = slots.texture;
    record.images[RAYS_IMAGE] = slots.rays;
    record.samplers[0] = slots.sampler;
    return Give(record, to);
}

} // namespace ModernPrograms
