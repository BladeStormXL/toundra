#include "engine/graphics/device/modern-programs/Resample.h"

#include <algorithm>
#include <cmath>
#include "engine/graphics/device/modern-programs/FrameBlocks.h"

namespace ModernPrograms {

namespace {

constexpr std::string_view CONTAINER = "resample";

/// The entries of the pixel programs.
constexpr uint32_t ONE_READ = 0;
constexpr uint32_t SIXTEEN_READS = 1;

constexpr uint32_t VERTEX_REGISTER = 1;
constexpr uint32_t PIXEL_REGISTER = 0;

constexpr float LEAST_GAMMA = 0.1f;
constexpr float MOST_GAMMA = 10.0f;

/// The coordinates are the place in clip space times the first two numbers, plus the last two.
struct VertexBlock {
    Row scaleAndMove;
};

static_assert(sizeof(VertexBlock) == RESAMPLE_VERTEX_BYTES);

struct PixelBlock {
    /// x: the gamma.
    Row gamma;
};

static_assert(sizeof(PixelBlock) == RESAMPLE_PIXEL_BYTES);

bool HasSize(const ResampleSize& size) {
    return size.width != 0 && size.height != 0;
}

/// Half a rectangle along an axis and its middle, as shares of the picture.
struct Span {
    float half = 0.0f;
    float middle = 0.0f;
};

Span SpanOf(uint32_t first, uint32_t count, uint32_t all) {
    const double half = count * 0.5;
    return { static_cast<float>(half / all), static_cast<float>((first + half) / all) };
}

} // namespace

ResampleSource SettledResampleSource(const ResampleSource& given) {
    ResampleSource source = given;

    if (!HasSize(given.part) || given.left >= given.picture.width || given.top >= given.picture.height) {
        source.left = 0;
        source.top = 0;
        source.part = given.picture;
        return source;
    }

    source.part.width = std::min(given.part.width, given.picture.width - given.left);
    source.part.height = std::min(given.part.height, given.picture.height - given.top);
    return source;
}

ResampleChoice ChooseResample(ResampleWay wanted, const ResampleSource& source, const ResampleSize& target) {
    ResampleChoice choice;

    if (!HasSize(source.picture) || !HasSize(target)) {
        return choice;
    }

    const ResampleSize part = SettledResampleSource(source).part;

    if (part == target) {
        choice.way = ResampleWay::Point;
    } else if (wanted == ResampleWay::Point && (part.width > target.width || part.height > target.height)) {
        choice.way = ResampleWay::Cubic;
    } else {
        choice.way = std::min(wanted, ResampleWay::Cubic);
    }

    choice.drawn = true;
    choice.programs = { { CONTAINER, 0, Stage::Vertex }, { CONTAINER, choice.way == ResampleWay::Cubic ? SIXTEEN_READS : ONE_READ, Stage::Pixel } };
    choice.mixes = choice.way == ResampleWay::Smooth;
    return choice;
}

bool FillResampleVertex(const ResampleSource& given, std::span<std::byte> to) {
    if (!HasSize(given.picture)) {
        return false;
    }

    const ResampleSource source = SettledResampleSource(given);
    const Span across = SpanOf(source.left, source.part.width, source.picture.width);
    const Span down = SpanOf(source.top, source.part.height, source.picture.height);
    // Clip space goes from -1 to 1 with y up, the picture from its top down.
    const VertexBlock block = { { across.half, -down.half, across.middle, down.middle } };
    return Give(block, to);
}

bool FillResamplePixel(float gamma, std::span<std::byte> to) {
    PixelBlock block;
    // The program divides by it.
    block.gamma.x = std::isfinite(gamma) && gamma > 0.0f ? std::clamp(gamma, LEAST_GAMMA, MOST_GAMMA) : RESAMPLE_SHOWN;
    return Give(block, to);
}

bool FillResamplePixelRecord(const ResampleChoice& choice, const ResampleSlots& slots, const ResampleBlocks& blocks, std::span<std::byte> to) {
    Record record = MakeUnreadRecord(blocks.pixel, slots.picture, choice.mixes ? slots.clampSampler : slots.nearestSampler);
    record.blocks[PIXEL_REGISTER] = blocks.pixel;
    return Give(record, to);
}

bool FillResampleVertexRecord(const ResampleBlocks& blocks, std::span<std::byte> to) {
    Record record = MakeUnreadRecord(blocks.vertex, 0, 0);
    record.blocks[VERTEX_REGISTER] = blocks.vertex;
    return Give(record, to);
}

} // namespace ModernPrograms
