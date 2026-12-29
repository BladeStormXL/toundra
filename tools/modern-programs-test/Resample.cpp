// The checks of the programs that bring a picture to another size: the choice by way and by sizes, what the blocks make of a
// pixel, the records, and with a player's files that each program reads what its record gives.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <vector>
#include "engine/graphics/device/modern-programs/Container.h"
#include "engine/graphics/device/modern-programs/Layout.h"
#include "engine/graphics/device/modern-programs/ProgramList.h"
#include "engine/graphics/device/modern-programs/Resample.h"
#include "engine/graphics/device/modern-programs/Translate.h"
#include "tools/modern-programs-test/Blocks.h"
#include "tools/modern-programs-test/Test.h"

namespace ModernProgramsTest {

using namespace ModernPrograms;

namespace {

uint32_t g_failures = 0;

void Expect(bool right, const char* what, uint32_t of = 0) {
    if (!right) {
        g_failures++;
        printf("wrong: resample: %s (%u)\n", what, of);
    }
}

constexpr std::byte UNTOUCHED{ 0xA5 };
constexpr ResampleSlots SOME_SLOTS = { 41, 42, 43 };
constexpr ResampleBlocks SOME_BLOCKS = { 0x2000, 0x3000 };
constexpr ResampleSize SCREEN = { 1920, 1080 };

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

Bytes VertexOf(const ResampleSource& source) {
    return Filled(RESAMPLE_VERTEX_BYTES, [&](std::span<std::byte> to) { return FillResampleVertex(source, to); }, "the vertex block");
}

void CheckChoice() {
    using enum ResampleWay;

    const auto is = [](const ResampleChoice& choice, ResampleWay way) {
        return choice.drawn && choice.way == way && choice.mixes == (way == Smooth) && choice.programs.vertex == ProgramName{ "resample", 0, Stage::Vertex }
            && choice.programs.pixel == ProgramName{ "resample", way == Cubic ? 1u : 0u, Stage::Pixel };
    };
    const ResampleSource smaller = { { 1280, 720 } };
    const ResampleSource larger = { { 3840, 2160 } };

    for (const ResampleWay way : { Point, Smooth, Cubic }) {
        const uint32_t of = static_cast<uint32_t>(way);
        Expect(is(ChooseResample(way, smaller, SCREEN), way), "every way enlarges", of);
        Expect(is(ChooseResample(way, larger, SCREEN), way == Point ? Cubic : way), "the nearest texel never makes smaller", of);
        Expect(is(ChooseResample(way, { { 1280, 2160 } }, SCREEN), way == Point ? Cubic : way), "nor where one side alone gets smaller", of);
        Expect(is(ChooseResample(way, { SCREEN }, SCREEN), Point), "the same size is one read", of);
        Expect(is(ChooseResample(way, { { 3840, 2160 }, 8, 8, SCREEN }, SCREEN), Point), "it is the part that counts, not the picture", of);
        Expect(!ChooseResample(way, { { 0, 720 } }, SCREEN).drawn && !ChooseResample(way, smaller, { 1920, 0 }).drawn, "nothing is drawn without a size", of);
    }

    Expect(is(ChooseResample(static_cast<ResampleWay>(3), smaller, SCREEN), Cubic) && is(ChooseResample(static_cast<ResampleWay>(255), larger, SCREEN), Cubic), "a way past the last is the last");
}

void CheckBlocks() {
    Expect(RowIs(VertexOf({ { 1280, 720 } }), 0, 0.5f, -0.5f, 0.5f, 0.5f), "the whole picture, its top at the top");
    Expect(RowIs(VertexOf({ { 1024, 512 }, 256, 64, { 512, 128 } }), 0, 0.25f, -0.125f, 0.5f, 0.25f), "a part of the picture");
    Bytes refused(RESAMPLE_VERTEX_BYTES, UNTOUCHED);
    Expect(!FillResampleVertex({ { 0, 720 } }, refused) && refused.front() == UNTOUCHED, "no block for a picture without a size");

    constexpr ResampleSize PICTURE = { 100, 50 };
    constexpr ResampleSource WHOLE = { PICTURE, 0, 0, PICTURE };
    constexpr uint32_t FAR = std::numeric_limits<uint32_t>::max();
    Expect(SettledResampleSource({ PICTURE, 7, 7, { 0, 5 } }) == WHOLE && SettledResampleSource({ PICTURE, 100, 0, { 5, 5 } }) == WHOLE && SettledResampleSource({ PICTURE, 0, FAR, { FAR, FAR } }) == WHOLE, "a part that is empty or outside is the whole picture");
    Expect(SettledResampleSource({ PICTURE, 90, 10, { FAR, 20 } }) == ResampleSource{ PICTURE, 90, 10, { 10, 20 } }, "a part ends with the picture");

    const auto gamma = [](float given) { return Filled(RESAMPLE_PIXEL_BYTES, [&](std::span<std::byte> to) { return FillResamplePixel(given, to); }, "the pixel block"); };
    Expect(RowIs(gamma(RESAMPLE_SHOWN), 0, 1, 0, 0, 0) && RowIs(gamma(RESAMPLE_LINEAR), 0, 2.2f, 0, 0, 0), "the gamma");
    Expect(RowIs(gamma(1e-30f), 0, 0.1f, 0, 0, 0) && RowIs(gamma(1e30f), 0, 10, 0, 0, 0), "a gamma past its bounds");

    for (const float none : { 0.0f, -2.2f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN() }) {
        Expect(RowIs(gamma(none), 0, 1, 0, 0, 0), "what cannot be divided by leaves the colours");
    }
}

/// The weights of the four texels around a place of a line: of the sampler that mixes, or of the cubic.
std::array<double, 4> WeightsAt(double in, bool cubic) {
    const auto curve = [](double x) { return x < 1.0 ? (1.5 * x - 2.5) * x * x + 1.0 : ((2.5 - 0.5 * x) * x - 4.0) * x + 2.0; };
    return cubic ? std::array{ curve(1.0 + in), curve(in), curve(1.0 - in), curve(2.0 - in) } : std::array{ 0.0, 1.0 - in, in, 0.0 };
}

/// Along a line of the target: every pixel is the mix around its own middle, and down to half the size no texel is left out.
void CheckMix() {
    for (const bool cubic : { false, true }) {
        for (const auto& [part, target] : { std::pair{ 640u, 1920u }, { 1280u, 1920u }, { 2880u, 1920u }, { 3840u, 1920u } }) {
            const Bytes block = VertexOf({ { part + 64, 1 }, 32, 0, { part, 1 } });
            std::vector<double> counted(part + 64);
            bool right = true;

            for (uint32_t pixel = 0; pixel < target; pixel++) {
                const double clip = (pixel + 0.5) / target * 2.0 - 1.0;
                const double texel = (clip * FloatAt(block, 0, 0) + FloatAt(block, 0, 2)) * (part + 64) - 0.5;
                const double first = std::floor(texel);
                const std::array<double, 4> weights = WeightsAt(texel - first, cubic);
                double sum = 0.0;
                double place = 0.0;

                for (size_t i = 0; i < weights.size(); i++) {
                    const size_t at = static_cast<size_t>(first) + i - 1;
                    sum += weights[i];
                    place += weights[i] * static_cast<double>(at);
                    counted[at] += weights[i];
                }

                right = right && std::abs(sum - 1.0) < 1e-9 && std::abs(place - (32.0 + (pixel + 0.5) * part / target - 0.5)) < 1e-3;
            }

            Expect(right, "a pixel is the mix around its middle", part);

            if (part > target) {
                const auto [least, most] = std::minmax_element(counted.begin() + 40, counted.end() - 40);
                Expect(*least > 0.4 && (part != 2 * target || *most - *least < 1e-3), "a smaller picture leaves no texel out, and at half the size all count the same", part);
            }
        }
    }
}

void CheckRecords() {
    for (const ResampleWay way : { ResampleWay::Point, ResampleWay::Smooth, ResampleWay::Cubic }) {
        const ResampleChoice choice = ChooseResample(way, { { 1280, 720 } }, SCREEN);
        const Bytes pixel = Filled(RECORD_BYTES, [&](std::span<std::byte> to) { return FillResamplePixelRecord(choice, SOME_SLOTS, SOME_BLOCKS, to); }, "the pixel record");
        Expect(AddressAt(pixel, 0) == SOME_BLOCKS.pixel && ImageAt(pixel, 0) == SOME_SLOTS.picture, "its block and its picture");
        Expect(SamplerAt(pixel, 0) == (way == ResampleWay::Smooth ? SOME_SLOTS.clampSampler : SOME_SLOTS.nearestSampler), "its sampler", static_cast<uint32_t>(way));
    }

    const Bytes vertex = Filled(RECORD_BYTES, [](std::span<std::byte> to) { return FillResampleVertexRecord(SOME_BLOCKS, to); }, "the vertex record");
    Expect(AddressAt(vertex, 8) == SOME_BLOCKS.vertex, "the block of the vertex record");
}

} // namespace

uint32_t RunResampleChecks() {
    g_failures = 0;
    CheckChoice();
    CheckBlocks();
    CheckMix();
    CheckRecords();
    return g_failures;
}

uint32_t RunResampleFolderChecks(const std::filesystem::path& folder, const Validator& validator) {
    namespace fs = std::filesystem;

    g_failures = 0;
    std::map<Stage, Bytes> files;
    std::error_code error;

    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(folder, error)) {
        if (entry.is_regular_file() && entry.path().filename() == "resample.bls") {
            Bytes bytes = ReadFile(entry.path());
            Container container;

            if (container.Open(bytes, nullptr)) {
                files[container.ProgramStage()] = std::move(bytes);
            }
        }
    }

    const ProgramPair one = ChooseResample(ResampleWay::Smooth, { { 1280, 720 } }, SCREEN).programs;
    const ProgramPair sixteen = ChooseResample(ResampleWay::Cubic, { { 1280, 720 } }, SCREEN).programs;
    uint32_t checked = 0;

    for (const ProgramName& name : { one.vertex, one.pixel, sixteen.pixel }) {
        Container container;
        Bytes program;
        Translation translation;
        std::string message;
        TranslateOptions options;
        Expect(OptionsOf({}, name, options), "a program is in the list", name.entry);

        if (!files.count(name.stage) || !container.Open(files[name.stage], &message) || !container.Program(name.entry, program, &message) || !Translate(program, options, translation, &message)) {
            Expect(false, "a program is in the folder and translates", name.entry);
            printf("       %s %u: %s\n", StageName(name.stage), name.entry, message.c_str());
            continue;
        }

        Expect(translation.stage == name.stage && translation.readsRecords, "a program is of its stage and reads its record", name.entry);
        Expect(!validator.Available() || validator.Validate(translation.spirv, message), "a program is valid once translated", name.entry);
        // No vertex buffer: the block alone. Then the block, the picture and the sampler.
        const std::set<uint32_t> wanted = name.stage == Stage::Vertex ? std::set<uint32_t>{ 1 } : std::set<uint32_t>{ 0, 100, 200 };
        Expect(ReadsOf(translation.spirv, name.stage).places == wanted, "a program reads what its record gives and nothing else", name.entry);
        checked++;
    }

    printf("programs of the folder for another size: %u checked\n", checked);
    return g_failures;
}

} // namespace ModernProgramsTest
