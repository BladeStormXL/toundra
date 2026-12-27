#include "engine/graphics/device/modern-programs/Interface.h"

#include <algorithm>
#include <cmath>
#include "engine/graphics/device/modern-programs/FrameBlocks.h"

namespace ModernPrograms {

namespace {

constexpr const char* CONTAINER = "ui";

/// The pictures and the samplers: the picture first, then a register a mask.
constexpr uint32_t PICTURE_REGISTER = 0;
constexpr uint32_t FIRST_MASK_REGISTER = 1;

struct SlicesRecord {
    /// x, y: the size of what is drawn, in texels of the borders; z, w: how many times the middle comes.
    Row drawnAndTimes;
    Row part;
    Row borders;
    /// x is 1: the middle repeats.
    std::array<uint32_t, 4> repeats;
};

struct MaskRecord {
    Row rectangle;
    /// x and y: InterfaceOutside.
    std::array<uint32_t, 4> outside;
};

/// Pixel stage, register 0.
struct PixelBlock {
    /// x: grey; y: whole pixels; z not 0: the picture and the masks are all sliced.
    Row switches;
    /// How far each soft edge goes, then where it starts, in pixels of the target: left, top, right, bottom.
    Row softness;
    Row edges;
    Row swept;
    /// x: half the width of the sweep, 1 or more for none; y: where the count of the turns starts, from the bottom; z: the middle of the
    /// sweep from there; w: how wide the ends fade, inside the half width.
    Row sweep;
    std::array<MaskRecord, MAX_INTERFACE_MASKS> masks;
    /// Of the picture, then of each mask.
    std::array<SlicesRecord, MAX_INTERFACE_MASKS + 1> slices;
};

static_assert(sizeof(PixelBlock) == INTERFACE_PIXEL_BYTES);
static_assert(offsetof(PixelBlock, masks) == 5 * ROW_BYTES);
static_assert(offsetof(PixelBlock, slices) == 11 * ROW_BYTES);

/// Vertex stage, register 0.
struct VertexBlock {
    Row toClip[4];
    /// x, y: the size of the target, for the rounding; z, w: what the coordinates of the picture are multiplied by. The pixel program divides
    /// them by the size of the picture.
    Row sizes;
    /// x not 0: the corners are rounded to those of the pixels.
    Row rounds;
};

static_assert(sizeof(VertexBlock) == INTERFACE_VERTEX_BYTES);

/// The program divides by each border: one of 0 would leave a pixel right on a side without a place. In texels, too little to be seen.
constexpr float LEAST_BORDER = 1.0f / 256.0f;
/// Far over any picture and any target, so that the sums of the program stay numbers.
constexpr float MOST_TEXELS = 1.0e6f;
/// The same for the ends of the sweep, in turns: a hundredth of a pixel, 1,500 pixels from the middle.
constexpr float LEAST_FADE = 1.0e-6f;
/// Any distance that is over the width of an edge that is not there, for every pixel of a target.
constexpr float FAR_EDGE = -1.0e6f;
/// The first number of the sweep from which on the program draws all.
constexpr float NO_SWEEP = 1.0f;
constexpr float HALF_TURN = 0.5f;

/// @p value when it is a number, @p other when not. A zero has no sign after it.
float Number(float value, float other) {
    return std::isfinite(value) ? value + 0.0f : other;
}

InterfaceSides Numbers(const InterfaceSides& sides, const InterfaceSides& other) {
    return { Number(sides.left, other.left), Number(sides.top, other.top), Number(sides.right, other.right), Number(sides.bottom, other.bottom) };
}

InterfaceSides NoneUnderZero(const InterfaceSides& sides) {
    const auto held = [](float value) { return std::max(Number(value, 0.0f), 0.0f); };
    return { held(sides.left), held(sides.top), held(sides.right), held(sides.bottom) };
}

bool IsUpright(const InterfaceSides& sides) {
    return sides.left < sides.right && sides.top < sides.bottom;
}

InterfaceSlices Settled(const InterfaceSlices& given) {
    InterfaceSlices slices;
    slices.part = Numbers(given.part, WHOLE_PICTURE);
    slices.drawnAcross = Number(given.drawnAcross, 0.0f);
    slices.drawnDown = Number(given.drawnDown, 0.0f);

    if (given.on == 0 || !IsUpright(slices.part) || !(slices.drawnAcross > 0.0f) || !(slices.drawnDown > 0.0f)) {
        return {};
    }

    const auto border = [](float value) { return std::clamp(Number(value, 0.0f), LEAST_BORDER, MOST_TEXELS); };
    slices.on = 1;
    slices.borders = { border(given.borders.left), border(given.borders.top), border(given.borders.right), border(given.borders.bottom) };
    // Two borders wider than what is drawn: with a drawn size of their sum they meet, both smaller by the same share.
    slices.drawnAcross = std::max(std::min(slices.drawnAcross, MOST_TEXELS), slices.borders.left + slices.borders.right);
    slices.drawnDown = std::max(std::min(slices.drawnDown, MOST_TEXELS), slices.borders.top + slices.borders.bottom);

    if (given.repeats != 0) {
        const auto times = [](float value) { return Number(value, 1.0f) > 0.0f ? Number(value, 1.0f) : 1.0f; };
        slices.repeats = 1;
        slices.timesAcross = times(given.timesAcross);
        slices.timesDown = times(given.timesDown);
    }

    return slices;
}

InterfaceOutside Settled(InterfaceOutside outside) {
    switch (outside) {
        case InterfaceOutside::LastPixel:
        case InterfaceOutside::Repeats:
        case InterfaceOutside::AllShows:
        case InterfaceOutside::NothingShows:
        case InterfaceOutside::RepeatsMirrored:
            return outside;
    }

    return InterfaceOutside::LastPixel;
}

InterfaceMask Settled(const InterfaceMask& given) {
    InterfaceMask mask;
    mask.rectangle = Numbers(given.rectangle, WHOLE_PICTURE);

    if (!IsUpright(mask.rectangle)) {
        mask.rectangle = WHOLE_PICTURE;
    }

    mask.across = Settled(given.across);
    mask.down = Settled(given.down);
    mask.slices = Settled(given.slices);
    return mask;
}

void SettleSweep(const InterfaceLook& given, InterfaceLook& look) {
    float from = Number(given.from, 0.0f);
    float to = Number(given.to, 1.0f);
    const float turns = std::floor(from);

    if (to - from >= 1.0f) {
        return;
    }

    from = Number(from - turns, 0.0f);
    to -= turns;

    // A little under a whole turn may round to it.
    if (from >= 1.0f) {
        from = 0.0f;
        to -= 1.0f;
    }

    if (to < from) {
        to = from + (to - from - std::floor(to - from));
    }

    // So may what is left of a turn.
    if (to - from >= 1.0f) {
        return;
    }

    if (!(to > from)) {
        look.to = 0.0f;
        return;
    }

    look.from = from;
    look.to = to;
    look.softEnds = std::max(std::min({ Number(given.softEnds, 0.0f), to - from, 1.0f - (to - from) }), LEAST_FADE);
    look.swept = Numbers(given.swept, WHOLE_PICTURE);

    if (look.swept.left == look.swept.right || look.swept.top == look.swept.bottom) {
        look.swept = WHOLE_PICTURE;
    }
}

/// A picture without slices beside one that has some: the borders are next to nothing, and one texel is drawn as one.
SlicesRecord MakePlainSlices(const InterfaceSides& part, float width, float height) {
    return { { width, height, 1.0f, 1.0f }, { part.left, part.top, part.right, part.bottom }, { LEAST_BORDER, LEAST_BORDER, LEAST_BORDER, LEAST_BORDER }, {} };
}

SlicesRecord MakeSlices(const InterfaceSlices& slices) {
    SlicesRecord record;
    record.drawnAndTimes = { slices.drawnAcross, slices.drawnDown, slices.timesAcross, slices.timesDown };
    record.part = { slices.part.left, slices.part.top, slices.part.right, slices.part.bottom };
    record.borders = { slices.borders.left, slices.borders.top, slices.borders.right, slices.borders.bottom };
    record.repeats = { slices.repeats, 0, 0, 0 };
    return record;
}

/// The largest size a mask without slices is taken to have: its borders are then under 1 / 256 of a texel of any.
constexpr float LARGE_SIDE = 16384.0f;

Row MakeSweep(const InterfaceLook& look) {
    const float drawn = look.to - look.from;

    if (drawn >= 1.0f) {
        return { NO_SWEEP, 0.0f, 0.0f, 1.0f };
    }

    if (drawn <= 0.0f) {
        return { -1.0f, 0.0f, 0.0f, 1.0f };
    }

    // The program counts the turns from the bottom, starting where it is told, and does not go across that start: it is put
    // opposite the middle of the sweep, which is then half a turn from it whatever the sweep is.
    const float middle = look.from + drawn * 0.5f;
    return { (drawn + look.softEnds) * 0.5f, middle, HALF_TURN, look.softEnds };
}

/// A side in pixels of the target, and how far its edge goes.
struct Edge {
    float place = FAR_EDGE;
    float softness = 1.0f;
};

Edge MakeEdge(float softness, float pixelsAUnit, float place) {
    return softness > 0.0f && pixelsAUnit > 0.0f ? Edge{ place, softness * pixelsAUnit } : Edge{};
}

void MakeEdges(const InterfaceLook& look, const InterfaceView& view, PixelBlock& block) {
    const Row x = BlockRow(view.toClip, 0);
    const Row y = BlockRow(view.toClip, 1);
    const auto across = [&](float place) { return view.left + (x.x * place + x.w + 1.0f) * 0.5f * view.width; };
    const auto down = [&](float place) { return view.top + (1.0f - (y.y * place + y.w)) * 0.5f * view.height; };
    const float unitAcross = std::abs(x.x) * 0.5f * view.width;
    const float unitDown = std::abs(y.y) * 0.5f * view.height;
    const Edge left = MakeEdge(look.soft.left, unitAcross, across(look.sides.left));
    const Edge top = MakeEdge(look.soft.top, unitDown, down(look.sides.top));
    const Edge right = MakeEdge(look.soft.right, unitAcross, across(look.sides.right));
    const Edge bottom = MakeEdge(look.soft.bottom, unitDown, down(look.sides.bottom));
    block.softness = { left.softness, top.softness, right.softness, bottom.softness };
    block.edges = { left.place, top.place, right.place, bottom.place };
}

/// The bytes of a look say all of it: it has no gap, and a settled one has one zero.
bool SameBytes(const InterfaceLook& a, const InterfaceLook& b) {
    return std::memcmp(&a, &b, sizeof(InterfaceLook)) == 0;
}

} // namespace

ProgramPair InterfacePrograms(uint32_t masks) {
    if (masks > MAX_INTERFACE_MASKS) {
        return {};
    }

    return { { CONTAINER, masks, Stage::Vertex }, { CONTAINER, masks, Stage::Pixel } };
}

InterfaceLook SettledInterfaceLook(const InterfaceLook& given) {
    InterfaceLook look;
    look.masks = std::min(given.masks, MAX_INTERFACE_MASKS);
    look.slices = Settled(given.slices);
    bool sliced = look.slices.on != 0;

    for (uint32_t i = 0; i < look.masks; i++) {
        look.mask[i] = Settled(given.mask[i]);
        sliced = sliced || look.mask[i].slices.on != 0;
    }

    look.grey = std::clamp(Number(given.grey, 0.0f), 0.0f, 1.0f);
    look.sharp = sliced ? 0.0f : std::min(Number(given.sharp, 0.0f), 1.0f);
    SettleSweep(given, look);
    look.soft = NoneUnderZero(given.soft);
    const auto place = [](float value, float softness) { return softness > 0.0f ? Number(value, 0.0f) : 0.0f; };
    look.sides = { place(given.sides.left, look.soft.left), place(given.sides.top, look.soft.top), place(given.sides.right, look.soft.right), place(given.sides.bottom, look.soft.bottom) };
    return look;
}

bool IsPlainInterfaceLook(const InterfaceLook& look) {
    return SameBytes(SettledInterfaceLook(look), InterfaceLook());
}

float InterfaceTimes(float drawn, float borders, float texels) {
    const float times = (drawn - borders) / (texels - borders);
    return drawn > borders && texels > borders && std::isfinite(times) ? times : 1.0f;
}

float InterfaceSharp(float pixels) {
    return pixels > 1.0f ? 1.0f - 2.0f * pixels : 0.0f;
}

bool FillInterfaceVertex(const InterfaceView& view, const InterfacePicture& picture, std::span<std::byte> to) {
    VertexBlock block;

    for (uint32_t row = 0; row < MATRIX_SIDE; row++) {
        block.toClip[row] = BlockRow(view.toClip, row);
    }

    block.sizes = { view.width, view.height, static_cast<float>(picture.width), static_cast<float>(picture.height) };
    block.rounds.x = view.wholePixels ? SWITCH_ON : 0.0f;
    return Give(block, to);
}

bool FillInterfacePixel(const InterfaceLook& given, const InterfaceView& view, const InterfacePicture& picture, std::span<std::byte> to) {
    if (given.masks > MAX_INTERFACE_MASKS) {
        return false;
    }

    const InterfaceLook look = SettledInterfaceLook(given);
    PixelBlock block = {};
    bool sliced = look.slices.on != 0;

    for (uint32_t i = 0; i < MAX_INTERFACE_MASKS; i++) {
        const InterfaceMask& mask = look.mask[i];
        block.masks[i] = { { mask.rectangle.left, mask.rectangle.top, mask.rectangle.right, mask.rectangle.bottom }, { static_cast<uint32_t>(mask.across), static_cast<uint32_t>(mask.down), 0, 0 } };
        block.slices[i + 1] = mask.slices.on != 0 ? MakeSlices(mask.slices) : MakePlainSlices(mask.rectangle, LARGE_SIDE, LARGE_SIDE);
        sliced = sliced || mask.slices.on != 0;
    }

    block.slices[0] = look.slices.on != 0 ? MakeSlices(look.slices) : MakePlainSlices(WHOLE_PICTURE, static_cast<float>(picture.width), static_cast<float>(picture.height));
    block.switches = { look.grey, look.sharp, sliced ? SWITCH_ON : 0.0f, 0.0f };
    MakeEdges(look, view, block);
    block.swept = { look.swept.left, look.swept.top, look.swept.right, look.swept.bottom };
    block.sweep = MakeSweep(look);
    return Give(block, to);
}

bool FillInterfacePixelRecord(uint32_t masks, const InterfaceSlots& slots, const InterfaceBlocks& blocks, std::span<std::byte> to) {
    if (masks > MAX_INTERFACE_MASKS) {
        return false;
    }

    Record record = MakeUnreadRecord(blocks.pixel, slots.picture, slots.pictureSampler);
    record.images[PICTURE_REGISTER] = slots.picture;
    record.samplers[PICTURE_REGISTER] = slots.pictureSampler;

    for (uint32_t i = 0; i < masks; i++) {
        record.images[FIRST_MASK_REGISTER + i] = slots.masks[i];
        record.samplers[FIRST_MASK_REGISTER + i] = slots.maskSamplers[i];
    }

    return Give(record, to);
}

bool FillInterfaceVertexRecord(const InterfaceBlocks& blocks, std::span<std::byte> to) {
    return Give(MakeUnreadRecord(blocks.vertex, 0, 0), to);
}

} // namespace ModernPrograms
