// The checks of the rays of the sun, which need no graphics device: what is drawn by level and by light, where the sun stands and
// how the rays fade, the steps, the pictures, where the samples fall when the sums of the programs are done here a second time, the
// records, and with a player's files what the programs read.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>
#include <string>
#include <vector>
#include "engine/graphics/device/modern-programs/Container.h"
#include "engine/graphics/device/modern-programs/SunRays.h"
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
        printf("wrong: rays of the sun: %s\n", what);
    }
}

constexpr std::byte UNTOUCHED{ 0xA5 };
constexpr uint64_t UNREAD = 0x1000;
constexpr float NO_NUMBER = std::numeric_limits<float>::quiet_NaN();
constexpr SunRayBlocks SOME_BLOCKS = { 0x2000, 0x3000, 0x4000, 0x5000, 0x6000, UNREAD };
constexpr SunGlareSlots SOME_GLARE = { 41, 42, 43 };
constexpr uint32_t SOME_PICTURE = 44;

/// SomeFrame looks along x; left is y, up is z; its edges are 2/3 across and 0.4 up for 1 forward.
constexpr Vector3 IN_VIEW = { 1.0f, 0.2f, 0.3f };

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

void CheckPlace() {
    const Frame frame = SomeFrame().frame;
    const SunPlace seen = FindSun(frame, IN_VIEW);
    Expect(seen.shown && Near(seen.x, -0.3f) && Near(seen.y, 0.75f) && seen.share == 1.0f, "the place of the sun, left and up");
    const SunPlace far = FindSun(frame, { 500.0f, 100.0f, 150.0f });
    Expect(Near(far.x, seen.x) && Near(far.y, seen.y) && far.share == 1.0f, "the length of the way to the sun counts for nothing");

    for (const Vector3& none : { Vector3{ -1.0f, 0.0f, 0.3f }, Vector3{ 0.0f, 1.0f, 0.3f }, Vector3{ 1.0f, 0.0f, 0.0f }, Vector3{ 1.0f, 0.0f, -0.1f }, Vector3{ 1.0f, 2.0f, 0.3f }, Vector3(), Vector3{ NO_NUMBER, 0.0f, 0.3f } }) {
        Expect(FindSun(frame, none) == SunPlace(), "behind the eye, beside it, on the horizon and under it, far outside or without a direction the sun is not shown");
    }

    // The sun goes all around the eye, then from under the horizon up: no step of the way is a jump.
    float before = 0.0f;
    float most = 0.0f;
    float highest = 0.0f;
    constexpr uint32_t PARTS = 20000;

    for (uint32_t part = 0; part <= PARTS; part++) {
        const float turn = static_cast<float>(part) / PARTS * 6.2831853f - 3.1415927f;
        const float share = FindSun(frame, { std::cos(turn), std::sin(turn), 0.1f }).share;
        most = std::max(most, std::abs(share - before));
        highest = std::max(highest, share);
        before = share;
    }

    Expect(highest == 1.0f && before == 0.0f && most < 0.01f, "the rays fade in and out as the eye turns");
    before = 0.0f;

    for (uint32_t part = 0; part <= PARTS; part++) {
        const float share = FindSun(frame, { 1.0f, 0.0f, static_cast<float>(part) / PARTS * 0.2f - 0.1f }).share;
        most = std::max(most, std::abs(share - before));
        before = share;
    }

    Expect(before == 1.0f && most < 0.01f, "and as the sun rises");
}

void CheckChoice() {
    const Frame frame = SomeFrame().frame;
    const auto choose = [&](uint32_t level, const SunRayHas& has = {}, const SunRayLight& light = {}, const SunRayValues& values = {}) { return ChooseSunRays({ level }, has, frame, IN_VIEW, light, values); };
    const SunRayChoice best = ChooseSunRays({}, {}, frame, IN_VIEW);
    Expect(best.glareDraw == SunGlareDraw::WithRays && best.mask.pixel.entry == 1 && best.glare.pixel.entry == 1 && best.glare == SunGlarePrograms(true), "the default has rays, with soft edges");
    Expect(choose(1).mask.pixel.entry == 0 && choose(2).mask == best.mask && choose(9).mask == best.mask && choose(1).spread == best.spread, "the lower level differs by its mask, and there is none above the best");
    Expect(best.mask.vertex.entry == 1 && best.spread.vertex.entry == 1, "the places of the pixels are turned for both");
    Expect(best.alpha == 1.0f && best.reach == SunRayValues().reach && best.sun == FindSun(frame, IN_VIEW), "a light without a row has the usual numbers");

    for (const SunRayChoice& plain : { choose(0), choose(2, { false, true }), choose(2, { true, false }), choose(2, {}, { {}, 0.0f, 0.0f }), choose(2, {}, { {}, NO_NUMBER, 0.75f }) }) {
        Expect(plain.glareDraw == SunGlareDraw::Plain && plain.glare == SunGlarePrograms(false) && plain.glare.pixel.entry == 0 && plain.stepCount == 0 && plain.alpha == 1.0f, "level 0, no depth, no programs or a light without rays: the plain glare and no step");
    }

    const SunRayChoice away = ChooseSunRays({}, {}, frame, { -1.0f, 0.0f, 0.3f });
    Expect(away.glareDraw == SunGlareDraw::None && away.stepCount == 0 && away.glare.pixel.container.empty(), "the sun behind the eye: nothing");

    const SunRayChoice purple = choose(2, {}, { { 0.5f, 0.25f, 0.75f }, 64.0f, 0.375f, 1.0f });
    Expect(purple.reach == 1.0f && Near(purple.alpha, 0.5f), "the numbers of a row are taken against the usual ones");
    Expect(SunGlareColour(purple, { 1.0f, 0.9f, 0.8f, 0.5f }) == std::array{ 0.5f, 0.25f, 0.75f, 0.25f } && SunGlareColour(best, { 1.0f, 0.9f, 0.8f, 0.5f }) == std::array{ 1.0f, 0.9f, 0.8f, 0.5f }, "the colour of a row, and that of the sun without one");
    Expect(SunGlareColour(choose(2, {}, { { 0.25f, 0.125f, 0.375f }, 32.0f, 0.75f, 0.5f }), { 1.0f, 0.5f, 0.5f, 0.5f }) == std::array{ 0.75f, 0.375f, 0.625f, 0.5f }, "half way between a row without a colour and one that has it");
    Expect(choose(2, {}, { {}, 1.0e9f, 0.75f }).reach == 1.0f, "no length goes past the sun");
    Expect(Near(choose(2, {}, { {}, 32.0f, 1.0f }).alpha, 1.0f / 0.75f) && choose(2, {}, { {}, 32.0f, 1.0e9f }).alpha == choose(2, {}, { {}, 32.0f, 1.0f }).alpha, "nor does a damaged row give more light than the strongest");

    using enum SunRayPicture;
    Expect(best.stepCount == 4 && best.steps[0] == SunRayStep{ ViewDepth, First } && best.steps[1] == SunRayStep{ First, Second } && best.steps[2] == SunRayStep{ Second, First } && best.steps[3] == SunRayStep{ First, Second } && best.Result() == Second, "the steps, and the picture the glare reads");
    SunRayValues values;
    values.spreads = 99;
    Expect(choose(2, {}, {}, values).stepCount == 1 + MAX_SUN_RAY_SPREADS && choose(2, {}, {}, values).Result() == First, "no more spreads than there is room for");
    values.spreads = 0;
    Expect(choose(2, {}, {}, values).stepCount == 2, "and one at least");
    const SunRayChoice least = choose(2, {}, {}, values);

    for (uint32_t spreads = 0; spreads <= MAX_SUN_RAY_SPREADS + 1; spreads++) {
        values.spreads = spreads;
        const SunRayChoice choice = choose(2, {}, {}, values);
        const uint32_t held = std::clamp(spreads, SUN_RAY_SPREADS_BOUNDS.least, SUN_RAY_SPREADS_BOUNDS.most);
        Expect(choice.stepCount == 1 + held && Near(choice.alpha * std::pow(0.6f, static_cast<float>(held)), best.alpha * 0.216f), "an open sky has the same glare with any number of spreads");
        Bytes block(SUN_RAY_SPREAD_BYTES);
        Expect(FillSunRaySpread(choice, values, block) && AllNumbers(block) && Near(FloatAt(block, 0, 0) * 135.0f * 8.0f * values.factors[held - 1], 0.5f), "and the longest reads as far");
    }

    Expect(least.alpha == choose(2, {}, {}, { .spreads = 1 }).alpha, "a number outside is the nearest one");

    const SunRayChoice huge = choose(2, {}, { {}, 64.0f, 1.0f }, { .reach = 3.0e38f, .strength = 3.0e38f });
    const SunRayChoice under = choose(2, {}, { {}, 64.0f, 1.0f }, { .reach = -3.0e38f, .strength = -3.0e38f });
    Expect(huge.reach == 1.0f && huge.alpha > 1.0f && std::isfinite(huge.alpha) && under.reach == 0.0f && under.alpha == 0.0f, "a product too large for a number is the most, not nothing");
    Expect(choose(2, {}, { {}, std::numeric_limits<float>::infinity(), 0.75f }).reach == 1.0f, "for the length of a row as well");

    for (const float none : { NO_NUMBER, std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity() }) {
        const SunRayValues bad = { .factors = { none, none, none, none }, .reach = none, .strength = none, .skyDepth = none, .scale = PictureScale::Own };
        const SunRayChoice choice = choose(2, {}, {}, bad);
        Bytes mask(SUN_RAY_MASK_BYTES);
        Bytes spread(SUN_RAY_SPREAD_BYTES);
        Bytes factors(SUN_RAY_FACTORS_BYTES);
        Expect(FillSunRayMask(bad, mask) && FillSunRaySpread(choice, bad, spread) && FillSunRayFactors(bad, factors) && AllNumbers(mask) && AllNumbers(spread) && AllNumbers(factors), "what is no number reaches no block");
        Expect(choice.alpha == best.alpha && choice.reach == best.reach && DescribeSunRayPictures({}, {}, 1920, 1080, bad) == DescribeSunRayPictures({}, {}, 1920, 1080), "and gives what is usual");
    }

    Expect(DescribeSunRayPictures({}, {}, 1920, 1080) == SunRayPictures{ 480, 270, PictureFormat::R16Float, 480 * 270 * 2 * 2 }, "the two pictures");
    Expect(DescribeSunRayPictures({ 0 }, {}, 1920, 1080) == SunRayPictures() && DescribeSunRayPictures({}, { false, true }, 1920, 1080) == SunRayPictures() && DescribeSunRayPictures({}, {}, 0, 1080) == SunRayPictures(), "no picture without rays");
}

struct Place {
    double x = 0.0;
    double y = 0.0;
};

/// Where the program of the spreads reads for a pixel, in the coordinates of a picture; sample 0 is the pixel itself. @p pixel is in
/// clip space, y up, as the vertex program has it before it scales it.
Place Sample(const Place& pixel, const Bytes& corners, const Bytes& spread, float factor, uint32_t sample) {
    const Place place = { pixel.x * FloatAt(corners, 0, 0), pixel.y * FloatAt(corners, 0, 1) };
    const double length = 135.0 * FloatAt(spread, 2, 0) * factor * sample;
    return { place.x * 0.5 + 0.5 + FloatAt(spread, 0, 2) - (place.x - FloatAt(spread, 1, 0)) * length * FloatAt(spread, 0, 0),
        place.y * 0.5 + 0.5 + FloatAt(spread, 0, 3) - (place.y + FloatAt(spread, 1, 1)) * length * FloatAt(spread, 0, 1) };
}

/// The same place in the coordinates of a picture, y down.
Place InPicture(const Place& clip) {
    return { clip.x * 0.5 + 0.5, 0.5 - clip.y * 0.5 };
}

void CheckBlocks() {
    const SunRayValues values;
    const SunRayChoice choice = ChooseSunRays({}, {}, SomeFrame().frame, IN_VIEW);
    const Bytes corners = Filled(SUN_RAY_CORNERS_BYTES, FillSunRayCorners, "the vertex block");
    const Bytes mask = Filled(SUN_RAY_MASK_BYTES, [&](std::span<std::byte> to) { return FillSunRayMask(values, to); }, "the block of the mask");
    const Bytes spread = Filled(SUN_RAY_SPREAD_BYTES, [&](std::span<std::byte> to) { return FillSunRaySpread(choice, values, to); }, "the block of the spreads");
    const Bytes factors = Filled(SUN_RAY_FACTORS_BYTES, [&](std::span<std::byte> to) { return FillSunRayFactors(values, to); }, "the factors");
    Expect(FloatAt(mask, 1, 0) < NEUTRAL_DEPTH && FloatAt(mask, 1, 0) > NEUTRAL_DEPTH - 1.0f, "only what was not drawn is the sky");
    Expect(FloatAt(factors, 0, 0) == values.factors[0] && FloatAt(factors, 2, 0) == values.factors[2], "each spread has its factor");

    const Place sun = InPicture({ choice.sun.x, choice.sun.y });
    bool upright = true;
    bool straight = true;
    bool reaches = true;

    for (const Place& pixel : { Place{ -0.9, -0.8 }, Place{ 0.7, -0.2 }, Place{ 0.1, 0.95 } }) {
        const Place here = InPicture(pixel);
        const double x = pixel.x * FloatAt(corners, 0, 0) * FloatAt(mask, 2, 0) + FloatAt(mask, 2, 2);
        const double y = pixel.y * FloatAt(corners, 0, 1) * FloatAt(mask, 2, 1) + FloatAt(mask, 2, 3);
        const Place own = Sample(pixel, corners, spread, 1.0f, 0);
        upright = upright && std::abs(x - here.x) < 1.0e-6 && std::abs(y - here.y) < 1.0e-6 && std::abs(own.x - here.x) < 1.0e-6 && std::abs(own.y - here.y) < 1.0e-6;

        for (uint32_t pass = 0; pass < values.spreads; pass++) {
            for (uint32_t sample = 1; sample <= 8; sample++) {
                const Place read = Sample(pixel, corners, spread, FloatAt(factors, pass, 0), sample);
                const double share = values.reach * sample / 8.0 * values.factors[pass] / values.factors[values.spreads - 1];
                straight = straight && std::abs(read.x - (here.x + (sun.x - here.x) * share)) < 1.0e-5 && std::abs(read.y - (here.y + (sun.y - here.y) * share)) < 1.0e-5;
                reaches = reaches && share <= values.reach;
            }
        }
    }

    Expect(upright, "the mask and the spreads read a picture the right way up");
    Expect(straight && reaches, "the samples lie on the line to the sun, at even steps up to the length");

    // Three spreads after each other: what is left of the way to the sun is multiplied each time.
    std::vector<double> shares;

    for (uint32_t sample = 0; sample < 512; sample++) {
        double left = 1.0;

        for (uint32_t pass = 0, rest = sample; pass < values.spreads; pass++, rest /= 8) {
            left *= 1.0 - values.reach * (rest % 8 + 1) / 8.0 * values.factors[pass] / values.factors[values.spreads - 1];
        }

        shares.push_back(1.0 - left);
    }

    std::ranges::sort(shares);
    double widest = 0.0;

    for (size_t i = 1; i < shares.size(); i++) {
        widest = std::max(widest, shares[i] - shares[i - 1]);
    }

    // The farthest a pixel can be from a sun that still has rays, across a quarter of 1920.
    const double texels = widest * 480.0 * (1.0 + values.fadeEnd) / 2.0;
    printf("rays of the sun: the samples go from %.3f to %.3f of the way to the sun, %.2f texels apart at most\n", shares.front(), shares.back(), texels);
    Expect(texels < 2.5, "no hole between the samples: a mix of four texels, and the soft edge of the mask, fill the way between two");

    const Matrix matrix = SomeFrame().frame.groundToView;
    const Bytes glare = Filled(SUN_GLARE_VERTEX_BYTES, [&](std::span<std::byte> to) { return FillSunGlareVertex(matrix, to); }, "the vertex block of the glare");
    Expect(RowIs(glare, 1, -1, 0, 0, 0) && RowIs(glare, 3, 20, -30, -10, 1), "the matrix of the glare is laid as it is given");
}

/// What a record gives: the blocks that are not the unread one, the pictures that are not the flat one, every sampler.
std::set<uint32_t> Named(const Bytes& record, uint32_t unread) {
    std::set<uint32_t> named;

    for (uint32_t block = 0; block < RECORD_BLOCK_ADDRESSES; block++) {
        if (AddressAt(record, block * 8) != UNREAD) {
            named.insert(block);
        }
    }

    for (uint32_t image = 0; image < RECORD_IMAGES; image++) {
        if (ImageAt(record, image) != unread) {
            named.insert(100 + image);
        }
    }

    for (uint32_t sampler = 0; sampler < RECORD_SAMPLERS; sampler++) {
        named.insert(200 + sampler);
    }

    return named;
}

struct Records {
    Bytes vertex;
    Bytes mask;
    Bytes spread;
    Bytes glareVertex;
    Bytes glarePixel;
};

Records RecordsOf(const SceneFrame& frame) {
    const auto pixel = [&](uint32_t step) { return Filled(RECORD_BYTES, [&, step](std::span<std::byte> to) { return FillSunRayPixelRecord(frame, step, SOME_PICTURE, SOME_BLOCKS, to); }, "the pixel record of a step"); };
    return { Filled(RECORD_BYTES, [](std::span<std::byte> to) { return FillSunRayVertexRecord(SOME_BLOCKS, to); }, "the vertex record of the steps"), pixel(0), pixel(2),
        Filled(RECORD_BYTES, [](std::span<std::byte> to) { return FillSunGlareVertexRecord(SOME_BLOCKS, to); }, "the vertex record of the glare"),
        Filled(RECORD_BYTES, [&](std::span<std::byte> to) { return FillSunGlarePixelRecord(frame, SOME_GLARE, SOME_BLOCKS, to); }, "the pixel record of the glare") };
}

void CheckRecords() {
    const SceneFrame frame = SomeFrame();
    const Records records = RecordsOf(frame);
    Expect(AddressAt(records.vertex, 8) == 0x2000 && AddressAt(records.glareVertex, 8) == 0x6000, "the blocks of the vertex records");
    Expect(AddressAt(records.mask, 8) == 0x3000 && ImageAt(records.mask, 0) == SOME_PICTURE && SamplerAt(records.mask, 0) == frame.nearestSampler, "the record of the mask");
    Expect(AddressAt(records.spread, 8) == 0x4000 && AddressAt(records.spread, 16) == 0x5010 && ImageAt(records.spread, 0) == SOME_PICTURE && SamplerAt(records.spread, 0) == frame.frame.clampSampler, "the record of the second spread");
    Expect(ImageAt(records.glarePixel, 0) == 41 && SamplerAt(records.glarePixel, 0) == 42 && ImageAt(records.glarePixel, 1) == 43 && SamplerAt(records.glarePixel, 1) == frame.frame.clampSampler && AddressAt(records.glarePixel, 64) == UNREAD, "the record of the glare");
    Bytes past(RECORD_BYTES);
    Expect(!FillSunRayPixelRecord(frame, 1 + MAX_SUN_RAY_SPREADS, SOME_PICTURE, SOME_BLOCKS, past), "a step there is no factor for is refused");
}

struct Wanted {
    ProgramName program;
    /// What it may read, as Reads::places has it; and what it must read.
    std::set<uint32_t> may;
    std::set<uint32_t> must;
};

bool SameName(std::string_view a, const std::string& b) {
    return std::ranges::equal(a, b, [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
}

} // namespace

uint32_t RunSunRayChecks() {
    g_failures = 0;
    CheckPlace();
    CheckChoice();
    CheckBlocks();
    CheckRecords();
    return g_failures;
}

uint32_t RunSunRayFolderChecks(const std::filesystem::path& folder, const Validator& validator) {
    namespace fs = std::filesystem;

    g_failures = 0;

    const SceneFrame frame = SomeFrame();
    const SunRayChoice best = ChooseSunRays({}, {}, frame.frame, IN_VIEW);
    const SunRayChoice low = ChooseSunRays({ 1 }, {}, frame.frame, IN_VIEW);
    const Records records = RecordsOf(frame);
    std::set<uint32_t> corners = Named(records.glareVertex, 0);
    corners.insert({ 300, 301, 302 });
    // The glare reads one of the zeros.
    std::set<uint32_t> glare = Named(records.glarePixel, frame.black);
    glare.insert(8);
    const std::vector<Wanted> wanted = {
        { best.mask.vertex, Named(records.vertex, 0), { 1 } },
        { low.mask.pixel, Named(records.mask, frame.black), { 1, 100, 200 } },
        { best.mask.pixel, Named(records.mask, frame.black), { 1, 100, 200 } },
        { best.spread.pixel, Named(records.spread, frame.black), { 1, 2, 100, 200 } },
        { best.glare.vertex, corners, { 1, 300, 301, 302 } },
        { best.glare.pixel, glare, { 8, 100, 101, 200, 201 } },
        { SunGlarePrograms(false).pixel, glare, { 8, 100, 200 } },
    };
    std::vector<bool> done(wanted.size());
    std::error_code error;

    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(folder, error)) {
        const std::string name = entry.path().stem().string();

        if (!entry.is_regular_file() || entry.path().extension() != ".bls" || std::ranges::none_of(wanted, [&](const Wanted& one) { return SameName(one.program.container, name); })) {
            continue;
        }

        const Bytes bytes = ReadFile(entry.path());
        Container container;

        if (!container.Open(bytes, nullptr)) {
            continue;
        }

        for (size_t i = 0; i < wanted.size(); i++) {
            const Wanted& one = wanted[i];

            if (done[i] || !SameName(one.program.container, name) || one.program.stage != container.ProgramStage()) {
                continue;
            }

            done[i] = true;
            Bytes program;
            Translation translation;
            std::string message;

            if (!container.Program(one.program.entry, program, &message) || !Translate(program, {}, translation, &message)) {
                Expect(false, "a program is in its file and translates");
                printf("       %s %u: %s\n", name.c_str(), one.program.entry, message.c_str());
                continue;
            }

            Expect(translation.stage == one.program.stage && translation.readsRecords, "a program is of its stage and reads its record");
            Expect(!validator.Available() || validator.Validate(translation.spirv, message), "a program is valid once translated");
            const Reads reads = ReadsOf(translation.spirv, one.program.stage);
            const bool within = std::includes(one.may.begin(), one.may.end(), reads.places.begin(), reads.places.end()) && std::includes(reads.places.begin(), reads.places.end(), one.must.begin(), one.must.end());
            Expect(within, "a program reads what its record gives, all of what it must and nothing else");

            if (!within) {
                printf("       %s %u reads:", name.c_str(), one.program.entry);

                for (const uint32_t place : reads.places) {
                    printf(" %u", place);
                }

                printf("\n");
            }
        }
    }

    const auto checked = std::ranges::count(done, true);
    Expect(checked == static_cast<ptrdiff_t>(wanted.size()), "every program is in the folder");
    printf("programs of the folder for the rays of the sun: %d checked\n", static_cast<int>(checked));
    return g_failures;
}

} // namespace ModernProgramsTest
