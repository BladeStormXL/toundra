#include "engine/graphics/device/modern-programs/LastCopy.h"

#include <algorithm>
#include <array>
#include <cmath>
#include "engine/graphics/device/modern-programs/FrameBlocks.h"

namespace ModernPrograms {

namespace {

/// The noise goes from minus its strength to plus its strength. A little under half a unit: at half a unit black and white sit on
/// the edge of their rounding, and white was seen to fall on two cards.
constexpr float NOISE_STRENGTH = 0.48f / 255.0f;

struct Corner {
    std::array<float, 4> colour = { 1.0f, 1.0f, 1.0f, 1.0f };
    Vector2 coordinates;
};

static_assert(sizeof(Corner) == SKY_CLOUD_VERTEX_BYTES);

struct Corners {
    std::array<Vector3, LAST_COPY_VERTICES> places;
    std::array<Corner, LAST_COPY_VERTICES> rest;
};

static_assert(sizeof(Corners) == LAST_COPY_VERTEX_BYTES);
static_assert(offsetof(Corners, rest) == LAST_COPY_SECOND_STREAM);

/// Steps by two numbers without a common measure: the values are spread evenly in every small square of texels.
constexpr double ACROSS = 0.7548776662466927;
constexpr double DOWN = 0.5698402909980532;

/// The number the program turns into @p noise, both from -1 to 1. The program gives 1 - sqrt(1 - x) on each side of 0.
double BeforeBent(double noise) {
    const double left = 1.0 - std::abs(noise);
    return std::copysign(1.0 - left * left, noise);
}

} // namespace

ProgramPair LastCopyPrograms() {
    return SkyPrograms(SkyPart::Clouds, false);
}

bool FillLastCopyVertices(std::span<std::byte> to) {
    // One triangle twice the size of the picture: no edge crosses it. The top of the clip space is the top of the picture. The
    // program divides a place by its length, so none may be zero.
    Corners corners;
    corners.places = { { { -1.0f, 1.0f, 0.0f }, { 3.0f, 1.0f, 0.0f }, { -1.0f, -3.0f, 0.0f } } };
    corners.rest[1].coordinates = { 2.0f, 0.0f };
    corners.rest[2].coordinates = { 0.0f, 2.0f };
    return Give(corners, to);
}

bool FillLastCopyView(std::span<std::byte> to) {
    static_assert(sizeof(Matrix) == LAST_COPY_VIEW_BYTES);
    return Give(Matrix(), to);
}

bool FillLastCopyPixel(LastCopyNoise noise, std::span<std::byte> to) {
    // No sun and no linear light, as the defaults have it: what is left is the picture and the noise.
    SkyLight light;
    light.dither = noise == LastCopyNoise::Byte ? NOISE_STRENGTH : 0.0f;
    return FillSkyCloudPixel({}, light, to);
}

bool FillLastCopyPattern(std::span<std::byte> to) {
    if (to.size() < LAST_COPY_PATTERN_BYTES) {
        return false;
    }

    for (uint32_t y = 0; y < LAST_COPY_PATTERN_SIDE; y++) {
        for (uint32_t x = 0; x < LAST_COPY_PATTERN_SIDE; x++) {
            const double sum = x * ACROSS + y * DOWN;
            const double bent = BeforeBent((sum - std::floor(sum)) * 2.0 - 1.0);
            const std::byte value{ static_cast<uint8_t>((bent + 1.0) * 127.5 + 0.5) };
            const std::array<std::byte, 4> texel = { value, value, value, std::byte{ 255 } };
            std::ranges::copy(texel, to.begin() + static_cast<ptrdiff_t>((y * LAST_COPY_PATTERN_SIDE + x) * texel.size()));
        }
    }

    return true;
}

bool FillLastCopyPixelRecord(const LastCopySlots& slots, const LastCopyBlocks& blocks, std::span<std::byte> to) {
    SkySlots sky;
    sky.black = slots.black;
    sky.clouds = slots.scene;
    sky.dither = slots.pattern;
    sky.repeatSampler = sky.clampSampler = slots.sampler;
    SkyBlocks skyBlocks;
    skyBlocks.cloudPixel = blocks.pixel;
    skyBlocks.zeros = blocks.zeros;
    return FillSkyPixelRecord(SkyPart::Clouds, sky, skyBlocks, nullptr, to);
}

bool FillLastCopyVertexRecord(const LastCopyBlocks& blocks, std::span<std::byte> to) {
    return FillSkyVertexRecord(SkyPart::Clouds, blocks.view, blocks.zeros, to);
}

} // namespace ModernPrograms
