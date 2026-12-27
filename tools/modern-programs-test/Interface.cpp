// The checks of the textures of the interface, which need no graphics device: which looks are equal, what the program makes of the blocks
// when its sums are done here a second time, held against what the header says each number means, and the records. With a player's
// files: the programs themselves.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <numbers>
#include <set>
#include <vector>
#include "engine/graphics/device/modern-programs/Container.h"
#include "engine/graphics/device/modern-programs/Interface.h"
#include "engine/graphics/device/modern-programs/Layout.h"
#include "engine/graphics/device/modern-programs/Translate.h"
#include "tools/modern-programs-test/Blocks.h"
#include "tools/modern-programs-test/Test.h"

namespace ModernProgramsTest {

using namespace ModernPrograms;

namespace {

uint32_t g_failures = 0;

void Expect(bool right, const char* what) {
    if (!right) {
        g_failures++;
        printf("wrong: interface: %s\n", what);
    }
}

constexpr std::byte UNTOUCHED{ 0xA5 };
constexpr InterfaceSlots SOME_SLOTS = { 31, 1, { 32, 33, 34 }, { 2, 3, 4 } };
constexpr InterfaceBlocks SOME_BLOCKS = { 0x1000, 0x2000 };
constexpr InterfacePicture SOME_PICTURE = { 256, 128 };
constexpr float NO_NUMBER = std::numeric_limits<float>::quiet_NaN();

/// A target of 800 by 600, whose places go from 0 to 400 across and from 0 to 300 up, moved by half a pixel.
InterfaceView SomeView() {
    InterfaceView view;
    view.toClip.m = { 2.0f / 400.0f, 0, 0, 0, 0, 2.0f / 300.0f, 0, 0, 0, 0, 1, 0, -1, -1, 0, 1 };
    view.left = view.top = 0.5f;
    view.width = 800.0f;
    view.height = 600.0f;
    return view;
}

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

Bytes PixelOf(const InterfaceLook& look) {
    return Filled(INTERFACE_PIXEL_BYTES, [&](std::span<std::byte> to) { return FillInterfacePixel(look, SomeView(), SOME_PICTURE, to); }, "the pixel block is filled");
}

// ---------------------------------------------------------------------------------------------------------------
// The sums of the program
// ---------------------------------------------------------------------------------------------------------------

constexpr size_t SOFTNESS_ROW = 1;
constexpr size_t EDGES_ROW = 2;
constexpr size_t SWEPT_ROW = 3;
constexpr size_t SWEEP_ROW = 4;
constexpr size_t MASKS_ROW = 5;
constexpr size_t MASK_ROWS = 2;
constexpr size_t SLICES_ROW = 11;
constexpr size_t SLICES_ROWS = 4;

float Fraction(float x) {
    return x - std::floor(x);
}

/// What the program draws of the sweep where the picture is read at (@p u, @p v).
float SweepAt(const Bytes& block, float u, float v) {
    const float half = FloatAt(block, SWEEP_ROW, 0);

    if (!(half < 1.0f)) {
        return 1.0f;
    }

    const float x = (u - FloatAt(block, SWEPT_ROW, 0)) / (FloatAt(block, SWEPT_ROW, 2) - FloatAt(block, SWEPT_ROW, 0)) - 0.5f;
    const float y = (v - FloatAt(block, SWEPT_ROW, 1)) / (FloatAt(block, SWEPT_ROW, 3) - FloatAt(block, SWEPT_ROW, 1)) - 0.5f;
    const float turns = std::atan2(y, x) / (2.0f * std::numbers::pi_v<float>) - 0.25f;
    const float away = std::abs(FloatAt(block, SWEEP_ROW, 2) - Fraction(turns - FloatAt(block, SWEEP_ROW, 1)));
    const float in = std::clamp((half - away) / FloatAt(block, SWEEP_ROW, 3), 0.0f, 1.0f);
    return in * in * (3.0f - 2.0f * in);
}

/// The product of the four soft edges at a place of the target, in pixels.
float EdgesAt(const Bytes& block, float x, float y) {
    float product = 1.0f;

    for (size_t side = 0; side < 4; side++) {
        const float away = std::abs((side % 2 ? y : x) - FloatAt(block, EDGES_ROW, side));
        product *= std::clamp(away / FloatAt(block, SOFTNESS_ROW, side), 0.0f, 1.0f);
    }

    return product;
}

/// Where a sliced picture @p texels wide is read along an axis, 0 across and 1 down, for a coordinate @p at.
float SlicedAt(const Bytes& block, size_t picture, size_t axis, float texels, float at) {
    const size_t row = SLICES_ROW + picture * SLICES_ROWS;
    const float start = FloatAt(block, row + 1, axis);
    const float size = FloatAt(block, row + 1, axis + 2) - start;
    const float wide = size * texels;
    const float first = FloatAt(block, row + 2, axis) / wide;
    const float last = (wide - FloatAt(block, row + 2, axis + 2)) / wide;
    const float scale = FloatAt(block, row, axis) / wide;
    const float drawnFirst = first / scale;
    const float drawnLast = 1.0f - (1.0f - last) / scale;
    const float place = (at - start) / size;
    float read;

    if (place > drawnFirst && place < drawnLast) {
        const float along = (place - drawnFirst) / (drawnLast - drawnFirst);
        const float inset = 0.5f / texels;
        read = WordAt(block, (row + 3) * ROW) == 1 ? Fraction(along * FloatAt(block, row, axis + 2)) * (last - first - 2.0f * inset) + first + inset : along * (last - first) + first;
    } else if (place >= drawnLast) {
        read = (place - drawnLast) * (1.0f - last) / (1.0f - drawnLast) + last;
    } else {
        read = first * place / drawnFirst;
    }

    return read * size + start;
}

struct MaskRead {
    /// 0 or 1 where the mask is not read.
    float fixed = -1.0f;
    float u = 0.0f;
    float v = 0.0f;
};

MaskRead MaskAt(const Bytes& block, size_t mask, float u, float v) {
    const size_t row = MASKS_ROW + mask * MASK_ROWS;
    const float place[2] = { u, v };
    float held[2] = { u, v };
    bool outside[2];

    for (size_t axis = 0; axis < 2; axis++) {
        outside[axis] = place[axis] < FloatAt(block, row, axis) || place[axis] > FloatAt(block, row, axis + 2);
    }

    for (size_t axis = 0; axis < 2; axis++) {
        const uint32_t rule = WordAt(block, (row + 1) * ROW + axis * 4);

        if (outside[axis] && (rule == 2 || rule == 3)) {
            return { rule == 2 ? 1.0f : 0.0f };
        }
    }

    for (size_t axis = 0; axis < 2; axis++) {
        const uint32_t rule = WordAt(block, (row + 1) * ROW + axis * 4);
        const float start = FloatAt(block, row, axis);
        const float size = FloatAt(block, row, axis + 2) - start;

        if (outside[axis]) {
            held[axis] = rule == 0 ? std::clamp(place[axis], start, start + size)
                : rule == 1        ? Fraction((place[axis] - start) / size) * size + start
                                   : (1.0f - std::abs(Fraction((place[axis] - start) / (size * 2.0f)) * 2.0f - 1.0f)) * size + start;
        }
    }

    return { -1.0f, held[0], held[1] };
}

// ---------------------------------------------------------------------------------------------------------------
// The checks
// ---------------------------------------------------------------------------------------------------------------

/// A place @p turns around the middle of the upright unit square, as the hand of a clock.
Vector2 OnClock(float turns, float radius = 0.4f) {
    const float angle = turns * 2.0f * std::numbers::pi_v<float>;
    return { 0.5f + radius * std::sin(angle), 0.5f - radius * std::cos(angle) };
}

bool SameBytes(const InterfaceLook& a, const InterfaceLook& b) {
    return std::memcmp(&a, &b, sizeof(InterfaceLook)) == 0;
}

void CheckSweep() {
    struct Case {
        float from;
        float to;
    };

    constexpr uint32_t STEPS = 720;
    constexpr InterfaceSides RECTANGLES[] = { WHOLE_PICTURE, { 0.25f, 0.5f, 0.5f, 0.625f }, { 1.0f, 0.0f, 0.0f, 1.0f } };
    bool right = true;

    for (const auto& [from, to] : { Case{ 0.0f, 0.25f }, Case{ 0.0f, 0.5f }, Case{ 0.3f, 1.0f }, Case{ 0.6f, 0.7f }, Case{ 0.9f, 0.2f }, Case{ 0.5f, 0.4f }, Case{ 0.0f, 0.999f }, Case{ 0.0f, 0.001f }, Case{ 1.0f, 0.25f } }) {
        for (const InterfaceSides& swept : RECTANGLES) {
            InterfaceLook look;
            look.from = from;
            look.to = to;
            look.swept = swept;
            const Bytes block = PixelOf(look);

            for (uint32_t step = 0; step < STEPS; step++) {
                const float turns = (static_cast<float>(step) + 0.5f) / STEPS;
                const Vector2 place = OnClock(turns);
                const float start = Fraction(from);
                const bool drawn = start <= to ? turns > start && turns < to : turns > start || turns < to;
                right = right && SweepAt(block, swept.left + place.x * (swept.right - swept.left), swept.top + place.y * (swept.bottom - swept.top)) == (drawn ? 1.0f : 0.0f);
            }
        }
    }

    Expect(right, "a sweep goes from its first angle to its second as the hand of a clock, 0 at the top");
    InterfaceLook look;
    Expect(SweepAt(PixelOf(look), 0.5f, 0.0f) == 1.0f, "a whole turn is no sweep");
    look.to = 0.0f;
    const Bytes none = PixelOf(look);
    bool nothing = true;

    for (uint32_t step = 0; step < STEPS; step++) {
        const Vector2 place = OnClock(static_cast<float>(step) / STEPS);
        nothing = nothing && SweepAt(none, place.x, place.y) == 0.0f;
    }

    Expect(nothing, "the same angle twice draws nothing");

    // Any number of turns between the two.
    bool wound = true;

    for (const auto& [from, to] : { Case{ 1.5f, 0.25f }, Case{ 2.0f, 0.5f }, Case{ 0.5f, -0.75f }, Case{ -3.25f, -5.0f }, Case{ 7.125f, 0.0f } }) {
        InterfaceLook turned;
        turned.from = from;
        turned.to = to;
        InterfaceLook same;
        same.from = Fraction(from);
        same.to = same.from + Fraction(to - from);
        wound = wound && SameBytes(SettledInterfaceLook(turned), SettledInterfaceLook(same)) && !IsPlainInterfaceLook(turned) && SettledInterfaceLook(turned).to > SettledInterfaceLook(turned).from;
    }

    Expect(wound, "an angle that is turns behind the other is brought next to it");
    look.from = 0.25f;
    look.to = 0.75f;
    look.softEnds = 0.1f;
    const Bytes soft = PixelOf(look);
    const auto at = [](const Bytes& block, float turns) { const Vector2 place = OnClock(turns); return SweepAt(block, place.x, place.y); };
    Expect(std::abs(at(soft, 0.25f) - 0.5f) < 1e-3f && std::abs(at(soft, 0.75f) - 0.5f) < 1e-3f && at(soft, 0.199f) == 0.0f && at(soft, 0.301f) == 1.0f && at(soft, 0.699f) == 1.0f && at(soft, 0.801f) == 0.0f, "half of a soft end is on each side of its angle");

    float before = 0.0f;
    bool grows = true;

    for (uint32_t step = 0; step <= 1000; step++) {
        look.from = 0.0f;
        look.to = static_cast<float>(step) / 1000.0f;
        const Bytes block = PixelOf(look);
        float sum = 0.0f;

        for (uint32_t i = 0; i < 100; i++) {
            sum += at(block, (static_cast<float>(i) + 0.5f) / 100.0f) / 100.0f;
        }

        grows = grows && sum > before - 1e-4f && std::abs(sum - look.to) < 0.012f && (step != 0 || sum == 0.0f) && (step != 1000 || Near(sum, 1.0f));
        before = sum;
    }

    Expect(grows, "a sweep with soft ends grows evenly from nothing to all");
}

void CheckEdges() {
    InterfaceLook look;
    look.sides = { 100.0f, 200.0f, 180.0f, 50.0f };
    look.soft = { 10.0f, 20.0f, 0.0f, 5.0f };
    // Two pixels a unit, and half a pixel: from 200.5 to 360.5 across, from 200.5 to 500.5 down.
    const Bytes block = PixelOf(look);
    const auto at = [&](float x, float y) { return EdgesAt(block, x, y); };
    Expect(std::abs(at(210.5f, 400.0f) - 0.5f) < 1e-4f && at(220.6f, 400.0f) == 1.0f && at(200.5f, 400.0f) < 1e-4f, "the left edge, in units of the places");
    Expect(std::abs(at(300.0f, 210.5f) - 0.25f) < 1e-4f && std::abs(at(300.0f, 240.4f) - 1.0f) < 0.01f, "the top edge");
    Expect(std::abs(at(300.0f, 495.5f) - 0.5f) < 1e-4f && at(300.0f, 490.0f) == 1.0f, "the bottom edge");
    Expect(at(360.4f, 400.0f) == 1.0f, "a side without softness stays hard");
    const Bytes hard = PixelOf({});
    bool whole = true;

    for (const float x : { 0.5f, 1919.5f, 16383.5f }) {
        whole = whole && EdgesAt(hard, x, x) == 1.0f;
    }

    Expect(whole, "without soft edges there is none anywhere");
}

InterfaceSlices SomeSlices() {
    InterfaceSlices slices;
    slices.on = 1;
    slices.part = { 0.25f, 0.5f, 0.75f, 1.0f };
    slices.borders = { 16.0f, 8.0f, 32.0f, 4.0f };
    slices.drawnAcross = 512.0f;
    slices.drawnDown = 100.0f;
    return slices;
}

void CheckSlices() {
    // The part is 128 by 64 texels, from (64, 64) on.
    InterfaceLook look;
    look.slices = SomeSlices();
    Bytes block = PixelOf(look);
    Expect(FloatAt(block, 0, 2) != 0.0f, "slices are switched on");
    // A place of what is drawn, in texels of the borders, and the texel of the picture that is read there.
    const auto across = [&](float drawn) { return SlicedAt(block, 0, 0, 256.0f, 0.25f + drawn / look.slices.drawnAcross * 0.5f) * 256.0f - 64.0f; };
    const auto down = [&](float drawn) { return SlicedAt(block, 0, 1, 128.0f, 0.5f + drawn / look.slices.drawnDown * 0.5f) * 128.0f - 64.0f; };
    const auto near = [](float a, float b) { return std::abs(a - b) < 0.02f; };
    Expect(near(across(0.0f), 0.0f) && near(across(8.0f), 8.0f) && near(across(15.9f), 15.9f), "the left border keeps its size");
    Expect(near(across(512.0f), 128.0f) && near(across(490.0f), 106.0f), "the right border keeps its size");
    Expect(near(across(16.0f + 464.0f / 4.0f), 16.0f + 20.0f) && near(across(16.0f + 464.0f / 2.0f), 56.0f), "the middle is stretched");
    Expect(near(down(4.0f), 4.0f) && near(down(98.0f), 62.0f) && near(down(52.0f), 34.0f), "the same down");

    look.slices.repeats = 1;
    look.slices.timesAcross = InterfaceTimes(512.0f, 48.0f, 128.0f);
    look.slices.timesDown = InterfaceTimes(100.0f, 12.0f, 64.0f);
    Expect(near(look.slices.timesAcross, 5.8f) && near(look.slices.timesDown, 88.0f / 52.0f), "how many times the middle comes");
    block = PixelOf(look);
    bool repeats = true;

    for (float drawn = 17.0f; drawn < 479.0f; drawn += 1.0f) {
        const float in = std::fmod(drawn - 16.0f, 80.0f);
        const float read = across(drawn) - 16.0f;
        // A quarter of a texel in at each end: half a texel, for a part that is half the picture.
        repeats = repeats && (std::abs(read - (0.25f + in * 79.5f / 80.0f)) < 0.05f || in < 0.05f || in > 79.95f) && read > 0.24f && read < 79.76f;
    }

    Expect(repeats, "the middle repeats at its own size, a little inside its piece");

    look.slices.drawnAcross = 24.0f;
    block = PixelOf(look);
    Expect(near(across(4.0f), 8.0f) && near(across(16.0f), 112.0f), "borders that do not fit shrink together");

    look.slices.borders = {};
    look.slices.repeats = 0;
    look.slices.drawnAcross = 128.0f;
    block = PixelOf(look);
    Expect(near(across(0.0f), 0.0f) && near(across(64.0f), 64.0f) && near(across(128.0f), 128.0f), "without borders all is the middle, the sides too");
}

void CheckPlainBesideSliced() {
    // A sliced mask cuts the picture and the other masks as well: they must not change.
    InterfaceLook look;
    look.masks = 2;
    look.mask[0].slices = SomeSlices();
    look.mask[1].rectangle = { 0.125f, 0.0f, 0.375f, 0.5f };
    const Bytes block = PixelOf(look);
    float worst = 0.0f;

    for (int32_t step = -300; step <= 600; step++) {
        const float at = static_cast<float>(step) / 200.0f;
        worst = std::max(worst, std::abs(SlicedAt(block, 0, 0, 256.0f, at) - at) * 256.0f);
        worst = std::max(worst, std::abs(SlicedAt(block, 0, 1, 128.0f, at) - at) * 128.0f);
    }

    for (const float texels : { 1.0f, 64.0f, 4096.0f, 16384.0f }) {
        for (uint32_t step = 0; step <= 256; step++) {
            const float at = 0.125f + 0.25f * static_cast<float>(step) / 256.0f;
            const float read = SlicedAt(block, 2, 0, texels, at);
            worst = std::isfinite(read) ? std::max(worst, std::abs(read - at) * texels) : 1.0e6f;
        }
    }

    printf("interface: a picture without slices beside one that has some is off by %.4f of a texel at most\n", static_cast<double>(worst));
    Expect(worst < 1.0f / 64.0f, "a picture without slices is not moved by the slices of another");
}

void CheckMasks() {
    InterfaceLook look;
    look.masks = 3;
    look.mask[2].rectangle = { 0.25f, 0.5f, 0.5f, 1.0f };
    const auto at = [&](float u, float v) { return MaskAt(PixelOf(look), 2, u, v); };
    const auto rules = [&](InterfaceOutside across, InterfaceOutside down) { look.mask[2].across = across; look.mask[2].down = down; };
    MaskRead read = at(0.3f, 0.6f);
    Expect(read.fixed < 0.0f && read.u == 0.3f && read.v == 0.6f, "inside its rectangle a mask is read where its coordinates say");
    read = at(0.1f, 1.2f);
    Expect(read.fixed < 0.0f && read.u == 0.25f && read.v == 1.0f, "outside, the last pixel goes on");
    rules(InterfaceOutside::Repeats, InterfaceOutside::RepeatsMirrored);
    read = at(0.6f, 1.1f);
    Expect(Near(read.u, 0.35f) && Near(read.v, 0.9f), "it repeats, or repeats mirrored");
    rules(InterfaceOutside::AllShows, InterfaceOutside::NothingShows);
    Expect(at(0.1f, 0.6f).fixed == 1.0f && at(0.3f, 0.1f).fixed == 0.0f && at(0.1f, 0.1f).fixed == 1.0f, "all or nothing shows, and across wins at a corner");
    rules(InterfaceOutside::LastPixel, InterfaceOutside::NothingShows);
    Expect(at(0.1f, 0.1f).fixed == 0.0f && at(0.1f, 0.6f).fixed < 0.0f, "nothing down wins over the last pixel across");
}

/// Every number of a look, one after the other.
constexpr size_t LOOK_NUMBERS = sizeof(InterfaceLook) / sizeof(float);

void CheckLooks() {
    InterfaceLook a;
    Expect(IsPlainInterfaceLook(a), "the defaults are a plain texture");
    a.mask[0].across = InterfaceOutside::NothingShows;
    a.mask[1].slices = SomeSlices();
    a.grey = -0.0f;
    a.sharp = NO_NUMBER;
    a.softEnds = 0.2f;
    a.swept = { 0.1f, 0.2f, 0.3f, 0.4f };
    a.sides = { 1.0f, 2.0f, 3.0f, 4.0f };
    a.slices.borders = { 1.0f, 1.0f, 1.0f, 1.0f };
    Expect(IsPlainInterfaceLook(a), "what nothing reads does not count");

    const auto differs = [](const auto& change) { InterfaceLook look; change(look); return !IsPlainInterfaceLook(look); };
    Expect(differs([](InterfaceLook& look) { look.masks = 1; }) && differs([](InterfaceLook& look) { look.grey = 0.5f; }) && differs([](InterfaceLook& look) { look.sharp = 1.0f; }) && differs([](InterfaceLook& look) { look.sharp = -3.0f; })
            && differs([](InterfaceLook& look) { look.to = 0.5f; }) && differs([](InterfaceLook& look) { look.to = 0.0f; }) && differs([](InterfaceLook& look) { look.soft.top = 1.0f; }) && differs([](InterfaceLook& look) { look.slices = SomeSlices(); }),
        "each thing that is asked for counts");

    InterfaceLook b;
    b.from = 0.75f;
    b.to = 0.25f;
    InterfaceLook c = b;
    c.to = 1.25f;
    Expect(SameBytes(SettledInterfaceLook(b), SettledInterfaceLook(c)), "the same sweep said in two ways has the same bytes");

    b.softEnds = 0.6f;
    c.softEnds = 0.5f;
    Expect(SameBytes(SettledInterfaceLook(b), SettledInterfaceLook(c)), "soft ends that are held to the same are the same");
    b = {};
    b.slices = SomeSlices();
    b.slices.drawnAcross = 10.0f;
    b.slices.borders.top = 0.0f;
    c = b;
    c.slices.drawnAcross = 24.0f;
    c.slices.borders.top = 0.001f;
    Expect(SameBytes(SettledInterfaceLook(b), SettledInterfaceLook(c)), "borders that do not fit, or cannot be seen, are the same");
    Expect(InterfaceTimes(10.0f, 20.0f, 15.0f) == 1.0f && InterfaceTimes(100.0f, 20.0f, 15.0f) == 1.0f, "no middle, no times");

    // Whatever the numbers are: settled once is settled, and every number of the block is one.
    uint32_t state = 1;
    bool settled = true;
    bool numbers = true;
    constexpr float SOME[] = { 0.0f, -0.0f, 0.25f, 0.5f, 0.999999f, 1.0f, 3.0f, -2.0f, -1.0e-9f, 1.0e30f, -1.0e30f, NO_NUMBER, std::numeric_limits<float>::infinity() };

    for (uint32_t round = 0; round < 20000; round++) {
        std::array<float, LOOK_NUMBERS> some;

        for (float& number : some) {
            state = state * 1664525u + 1013904223u;
            number = SOME[(state >> 16) % std::size(SOME)];
        }

        InterfaceLook look;
        std::memcpy(&look, some.data(), sizeof(look));
        look.masks = state >> 20 & 3;
        const InterfaceLook once = SettledInterfaceLook(look);
        settled = settled && SameBytes(once, SettledInterfaceLook(once));
        Bytes block(INTERFACE_PIXEL_BYTES);
        numbers = numbers && FillInterfacePixel(look, SomeView(), SOME_PICTURE, block);

        for (size_t row = 0; row < INTERFACE_PIXEL_BYTES / (4 * sizeof(float)); row++) {
            for (size_t number = 0; number < 4; number++) {
                numbers = numbers && std::isfinite(FloatAt(block, row, number));
            }
        }

        numbers = numbers && FloatAt(block, SWEEP_ROW, 3) > 0.0f;
    }

    Expect(settled, "settling twice changes nothing");
    Expect(numbers, "whatever is asked, the block holds numbers");

    InterfaceLook many;
    many.masks = MAX_INTERFACE_MASKS + 1;
    Bytes block(INTERFACE_PIXEL_BYTES, UNTOUCHED);
    Expect(!FillInterfacePixel(many, SomeView(), SOME_PICTURE, block) && block.front() == UNTOUCHED && InterfacePrograms(MAX_INTERFACE_MASKS + 1) == ProgramPair(), "a fourth mask is refused");
    Expect(InterfaceSharp(0.5f) == 0.0f && InterfaceSharp(4.0f) == -7.0f, "how sharp by the size of a texel");
    const Bytes grey = PixelOf([] { InterfaceLook look; look.grey = 0.5f; look.sharp = 1.0f; return look; }());
    Expect(RowIs(grey, 0, 0.5f, 1.0f, 0.0f, 0.0f), "the grey and the whole pixels are given as they are");
}

/// Where the program reads in a texel for a place in it, both from 0 to 1.
float InTexel(const Bytes& block, float in) {
    const float slope = (1.0f - FloatAt(block, 0, 1)) * 0.5f;
    return std::clamp(slope * (in - 1.0f) + 0.5f, 0.0f, 0.5f) + std::clamp(slope * in, 0.0f, 0.5f);
}

void CheckWholePixels() {
    const auto at = [](float sharp, float in) { InterfaceLook look; look.sharp = sharp; return InTexel(PixelOf(look), in); };
    bool right = true;

    for (uint32_t step = 0; step <= 64; step++) {
        const float in = static_cast<float>(step) / 64.0f;
        right = right && Near(at(0.0f, in), in) && Near(at(1.0f, in), 0.5f) && Near(at(0.5f, in), 0.25f + in * 0.5f) && Near(at(InterfaceSharp(1.0f), in), in);
        // Eight pixels a texel: half a pixel at each side leads to the flat colour.
        const float pixels = std::min(in, 1.0f - in) * 8.0f;
        const float side = std::min(pixels, 0.5f);
        right = right && Near(at(InterfaceSharp(8.0f), in), in < 0.5f ? side : 1.0f - side);
    }

    Expect(right, "smooth, flat, and flat with sides one pixel wide");
}

void CheckVertexAndRecords() {
    InterfaceView view = SomeView();
    const auto fill = [&](std::span<std::byte> to) { return FillInterfaceVertex(view, SOME_PICTURE, to); };
    Bytes vertex = Filled(INTERFACE_VERTEX_BYTES, fill, "the vertex block is filled");
    Expect(RowIs(vertex, 0, 2.0f / 400.0f, 0, 0, -1) && RowIs(vertex, 1, 0, 2.0f / 300.0f, 0, -1) && RowIs(vertex, 2, 0, 0, 1, 0) && RowIs(vertex, 3, 0, 0, 0, 1), "the matrix, a row for each number of clip space");
    Expect(RowIs(vertex, 4, 800, 600, 256, 128) && RowIs(vertex, 5, 0, 0, 0, 0), "the size of the target and that of the picture");
    view.wholePixels = true;
    vertex = Filled(INTERFACE_VERTEX_BYTES, fill, "the vertex block is filled");
    Expect(RowIs(vertex, 5, 1, 0, 0, 0), "corners on whole pixels");

    const Bytes pixel = Filled(RECORD_BYTES, [](std::span<std::byte> to) { return FillInterfacePixelRecord(2, SOME_SLOTS, SOME_BLOCKS, to); }, "the pixel record is filled");
    Expect(AddressAt(pixel, 0) == SOME_BLOCKS.pixel && ImageAt(pixel, 0) == 31 && ImageAt(pixel, 1) == 32 && ImageAt(pixel, 2) == 33 && ImageAt(pixel, 3) == 31, "the block, the picture and two masks");
    Expect(SamplerAt(pixel, 0) == 1 && SamplerAt(pixel, 1) == 2 && SamplerAt(pixel, 2) == 3 && SamplerAt(pixel, 3) == 1, "their samplers");
    const Bytes record = Filled(RECORD_BYTES, [](std::span<std::byte> to) { return FillInterfaceVertexRecord(SOME_BLOCKS, to); }, "the vertex record is filled");
    Expect(AddressAt(record, 0) == SOME_BLOCKS.vertex, "the block of the vertex stage");
    Bytes refused(RECORD_BYTES, UNTOUCHED);
    Expect(!FillInterfacePixelRecord(MAX_INTERFACE_MASKS + 1, SOME_SLOTS, SOME_BLOCKS, refused) && refused.front() == UNTOUCHED, "no record for a fourth mask");
}

} // namespace

uint32_t RunInterfaceChecks() {
    g_failures = 0;
    CheckSweep();
    CheckEdges();
    CheckSlices();
    CheckPlainBesideSliced();
    CheckMasks();
    CheckLooks();
    CheckWholePixels();
    CheckVertexAndRecords();
    return g_failures;
}

uint32_t RunInterfaceFolderChecks(const std::filesystem::path& folder, const Validator& validator) {
    namespace fs = std::filesystem;

    g_failures = 0;
    uint32_t checked = 0;
    std::error_code error;

    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(folder, error)) {
        if (!entry.is_regular_file() || entry.path().filename() != "ui.bls") {
            continue;
        }

        const Bytes bytes = ReadFile(entry.path());
        Container container;

        if (!container.Open(bytes, nullptr) || (container.ProgramStage() != Stage::Pixel && container.ProgramStage() != Stage::Vertex)) {
            continue;
        }

        for (uint32_t masks = 0; masks <= MAX_INTERFACE_MASKS; masks++) {
            const ProgramPair programs = InterfacePrograms(masks);
            const ProgramName& name = container.ProgramStage() == Stage::Pixel ? programs.pixel : programs.vertex;
            std::vector<std::byte> program;
            Translation translation;
            std::string message;
            const bool translated = container.Present(name.entry) && container.Program(name.entry, program, nullptr) && Translate(program, {}, translation, &message) && translation.stage == name.stage && translation.readsRecords;
            Expect(translated, "a program of the interface is there, translates for its stage, and reads its record");

            if (!translated) {
                printf("       %s %u: %s\n", StageName(name.stage), name.entry, message.c_str());
                continue;
            }

            Expect(!validator.Available() || validator.Validate(translation.spirv, message), "a program of the interface is valid once translated");
            // The block, then one picture and one sampler more a mask, or the place, the colour and one more set of coordinates.
            std::set<uint32_t> wanted = { 0 };

            for (uint32_t i = 0; i <= masks; i++) {
                if (name.stage == Stage::Pixel) {
                    wanted.insert({ 100 + i, 200 + i });
                } else {
                    wanted.insert({ 300, 301, 302 + i });
                }
            }

            const std::set<uint32_t> read = ReadsOf(translation.spirv, name.stage).places;
            Expect(read == wanted, "a program of the interface reads what its record and its vertices give");

            if (read != wanted) {
                printf("       %s %u reads:", StageName(name.stage), name.entry);

                for (const uint32_t place : read) {
                    printf(" %u", place);
                }

                printf("\n");
            }

            checked++;
        }
    }

    Expect(checked == 2 * (MAX_INTERFACE_MASKS + 1), "every program of the interface is checked once");
    printf("interface programs of the folder: %u checked\n", checked);
    return g_failures;
}

} // namespace ModernProgramsTest
