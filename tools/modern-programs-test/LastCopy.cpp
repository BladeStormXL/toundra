// The checks of the last copy to the window, which need no graphics device: the corners, the blocks, the records, and what comes
// out for every colour of 10 bits when the sums of the program are done here a second time.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "engine/graphics/device/modern-programs/LastCopy.h"
#include "engine/graphics/device/modern-programs/Layout.h"
#include "tools/modern-programs-test/Blocks.h"
#include "tools/modern-programs-test/Test.h"

namespace ModernProgramsTest {

using namespace ModernPrograms;

namespace {

uint32_t g_failures = 0;

void Expect(bool right, const char* what) {
    if (!right) {
        g_failures++;
        printf("wrong: last copy: %s\n", what);
    }
}

constexpr std::byte UNTOUCHED{ 0xA5 };
constexpr LastCopySlots SOME_SLOTS = { 41, 42, 43, 44 };
constexpr LastCopyBlocks SOME_BLOCKS = { 0x2000, 0x3000, 0x1000 };

/// Fills memory of the right size, then memory one byte short, which must stay as it was.
template <typename Fill>
Bytes Filled(size_t size, const Fill& fill, const char* what) {
    Bytes bytes(size + ROW, UNTOUCHED);
    Expect(fill(std::span(bytes).first(size)) && std::all_of(bytes.begin() + static_cast<ptrdiff_t>(size), bytes.end(), [](std::byte byte) { return byte == UNTOUCHED; }), what);
    Bytes small(size, UNTOUCHED);
    Expect(!fill(std::span(small).first(size - 1)) && std::ranges::all_of(small, [](std::byte byte) { return byte == UNTOUCHED; }), "memory that is too small stays as it is");
    bytes.resize(size);
    return bytes;
}

float NumberAt(const Bytes& bytes, size_t at) {
    return FloatAt(bytes, at / ROW, at % ROW / sizeof(float));
}

void CheckCorners() {
    const Bytes corners = Filled(LAST_COPY_VERTEX_BYTES, FillLastCopyVertices, "the corners");
    float least[2] = { 0.0f, 0.0f };
    float most = -2.0f;

    for (size_t corner = 0; corner < LAST_COPY_VERTICES; corner++) {
        const size_t place = corner * sizeof(Vector3);
        const size_t rest = LAST_COPY_SECOND_STREAM + corner * SKY_CLOUD_VERTEX_BYTES;
        const float x = NumberAt(corners, place);
        const float y = NumberAt(corners, place + 4);
        Expect(x * x + y * y > 0.0f && NumberAt(corners, place + 8) == 0.0f, "a corner has a length, and a depth inside the clip space");
        Expect(NumberAt(corners, rest + 16) == (x + 1.0f) / 2.0f && NumberAt(corners, rest + 20) == (1.0f - y) / 2.0f, "the top left of the picture is at the top left of the window, and one texel is one pixel");

        for (size_t number = 0; number < 4; number++) {
            Expect(NumberAt(corners, rest + number * 4) == 1.0f, "the corners are white and opaque");
        }

        least[0] = std::min(least[0], x);
        least[1] = std::min(least[1], -y);
        most = std::max(most, x - y);
    }

    // The two short sides lie on the left and on the top of the clip space, and the long one goes through (1, -1) or past it.
    Expect(least[0] == -1.0f && least[1] == -1.0f && most == 2.0f, "the triangle covers the window");
}

/// What the program gives before it is rounded, in units of 8 bits.
double Drawn(double colour, uint32_t texel, const Bytes& pixel) {
    const double strength = static_cast<double>(FloatAt(pixel, 2, 0));
    const double read = texel / 255.0 * 2.0 - 1.0;
    const double noise = strength > 0.0 ? std::copysign(1.0 - std::sqrt(1.0 - std::abs(read)), read) * strength : 0.0;
    return std::clamp(colour + noise, 0.0, 1.0) * 255.0;
}

void CheckNoise() {
    const Bytes none = Filled(LAST_COPY_PIXEL_BYTES, [](std::span<std::byte> to) { return FillLastCopyPixel(LastCopyNoise::None, to); }, "the pixel block of a plain copy");
    const Bytes noisy = Filled(LAST_COPY_PIXEL_BYTES, [](std::span<std::byte> to) { return FillLastCopyPixel(LastCopyNoise::Byte, to); }, "the pixel block with the noise");

    for (const Bytes& block : { none, noisy }) {
        Expect(RowsAreZero(block, 0, 1), "no sun, and no linear light");
        Expect(RowIs(block, 3, 1, 0, 0, 0) && RowIs(block, 4, 0, 1, 0, 0), "a texel of the pattern is a pixel");
    }

    Expect(RowsAreZero(none, 2, 2) && FloatAt(noisy, 2, 0) > 0.0f && FloatAt(noisy, 2, 0) < 0.5f / 255.0f && FloatAt(noisy, 2, 1) == 0.0f && FloatAt(noisy, 2, 2) == 0.0f, "the strength is none, or under half a unit");

    const Bytes pattern = Filled(LAST_COPY_PATTERN_BYTES, FillLastCopyPattern, "the pattern");
    std::vector<uint32_t> times(256);

    for (size_t at = 0; at < pattern.size(); at += 4) {
        Expect(pattern[at] == pattern[at + 1] && pattern[at] == pattern[at + 2] && pattern[at + 3] == std::byte{ 255 }, "the pattern is grey");
        times[std::to_integer<uint32_t>(pattern[at])]++;
    }

    constexpr double TEXELS = LAST_COPY_PATTERN_BYTES / 4.0;
    constexpr uint32_t MOST = 1023;
    double worst = 0.0;
    bool near = true;
    bool whole = true;

    for (uint32_t code = 0; code <= MOST; code++) {
        const double colour = code / static_cast<double>(MOST);
        double sum = 0.0;

        for (uint32_t texel = 0; texel < times.size(); texel++) {
            const double drawn = Drawn(colour, texel, noisy);
            const double rounded = std::floor(drawn + 0.5);
            sum += rounded * times[texel];
            near = near && (!times[texel] || std::abs(rounded - colour * 255.0) < 1.0);

            // Away from the edge of its rounding: a card may go either way there.
            if (code == 0 || code == MOST) {
                whole = whole && std::abs(drawn - colour * 255.0) < 0.485;
            }
        }

        worst = std::max(worst, std::abs(sum / TEXELS - colour * 255.0));
    }

    printf("last copy: the mean of a flat colour of 10 bits is off by %.4f of a unit of 8 bits at most\n", worst);
    // What the strength leaves out of half a unit, 0.02, and half the last step of a pattern of 8 bits, 0.021.
    Expect(worst < 0.042, "the mean of a flat colour is that colour");
    Expect(near, "no pixel is a unit off");
    Expect(whole, "black stays black and white stays white");

    for (uint32_t level = 0; level <= 255; level++) {
        for (uint32_t texel = 0; texel < times.size(); texel++) {
            whole = whole && std::floor(Drawn(level / 255.0, texel, noisy) + 0.5) == level;
        }
    }

    Expect(whole, "a colour of 8 bits stays itself");

    // The mean must be right in every small square too: the same numbers in another order would show as stripes.
    constexpr uint32_t SQUARE = 8;
    double worstSquare = 0.0;

    for (const double part : { 0.125, 0.25, 0.5, 0.75 }) {
        for (uint32_t top = 0; top < LAST_COPY_PATTERN_SIDE; top += SQUARE) {
            for (uint32_t left = 0; left < LAST_COPY_PATTERN_SIDE; left += SQUARE) {
                double sum = 0.0;

                for (uint32_t i = 0; i < SQUARE * SQUARE; i++) {
                    const uint32_t at = (top + i / SQUARE) * LAST_COPY_PATTERN_SIDE + left + i % SQUARE;
                    sum += std::floor(Drawn((100.0 + part) / 255.0, std::to_integer<uint32_t>(pattern[size_t{ at } * 4]), noisy) + 0.5);
                }

                worstSquare = std::max(worstSquare, std::abs(sum / (SQUARE * SQUARE) - 100.0 - part));
            }
        }
    }

    printf("last copy: and by %.4f in a square of 8 by 8 pixels\n", worstSquare);
    Expect(worstSquare < 0.08, "the noise is spread evenly over the picture");
}

void CheckRecords() {
    const Bytes view = Filled(LAST_COPY_VIEW_BYTES, FillLastCopyView, "the vertex block");
    Expect(RowIs(view, 0, 1, 0, 0, 0) && RowIs(view, 1, 0, 1, 0, 0) && RowIs(view, 2, 0, 0, 1, 0) && RowIs(view, 3, 0, 0, 0, 1), "the corners stay where they are");

    const Bytes pixel = Filled(RECORD_BYTES, [](std::span<std::byte> to) { return FillLastCopyPixelRecord(SOME_SLOTS, SOME_BLOCKS, to); }, "the pixel record");
    Expect(AddressAt(pixel, 8) == SOME_BLOCKS.pixel && AddressAt(pixel, 64) == SOME_BLOCKS.zeros, "the blocks of the pixel record");
    Expect(ImageAt(pixel, 0) == SOME_SLOTS.scene && ImageAt(pixel, 2) == SOME_SLOTS.pattern && ImageAt(pixel, 1) == SOME_SLOTS.black && SamplerAt(pixel, 0) == SOME_SLOTS.sampler, "its pictures and its sampler");

    const Bytes vertex = Filled(RECORD_BYTES, [](std::span<std::byte> to) { return FillLastCopyVertexRecord(SOME_BLOCKS, to); }, "the vertex record");
    Expect(AddressAt(vertex, 8) == SOME_BLOCKS.view, "the block of the vertex record");
}

} // namespace

uint32_t RunLastCopyChecks() {
    g_failures = 0;
    CheckCorners();
    CheckNoise();
    CheckRecords();
    const ProgramPair programs = LastCopyPrograms();
    Expect(programs.pixel.stage == Stage::Pixel && programs.vertex.stage == Stage::Vertex && programs.pixel == SkyPrograms(SkyPart::Clouds, false).pixel && programs.vertex == SkyPrograms(SkyPart::Clouds, false).vertex, "the programs are those of the clouds");
    return g_failures;
}

} // namespace ModernProgramsTest
