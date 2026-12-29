// The picture of the world at another scale (WorldScale.h): its size, what is tried when memory is short, and what brings its
// colour and depth to the size of the window: the copies of the card, and the programs of a player's files (ResamplePass.h).
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/vulkan/ResamplePass.h"
#include "engine/graphics/device/vulkan/SceneFormat.h"
#include "engine/graphics/device/vulkan/TranslatedPrograms.h"
#include "engine/graphics/device/vulkan/WorldScale.h"
#include "tools/gx-vulkan-test/Test.h"
#include "tools/modern-programs-test/Test.h"

using namespace GxVk;

namespace {

using ModernPrograms::ResampleChoice;
using ModernPrograms::ResampleWay;

constexpr float LEAST = CGxDevice::LEAST_RENDER_SCALE;
constexpr float MOST = CGxDevice::MOST_RENDER_SCALE;

bool IsExtent(const VkExtent2D& extent, uint32_t width, uint32_t height) {
    return extent.width == width && extent.height == height;
}

void CheckSizes() {
    constexpr VkExtent2D WINDOW = { 1920, 1080 };
    Expect(IsExtent(WorldExtent(WINDOW, 1.0f, 16384), 1920, 1080) && IsExtent(WorldExtent(WINDOW, 0.5f, 16384), 960, 540) && IsExtent(WorldExtent(WINDOW, 2.0f, 16384), 3840, 2160)
            && IsExtent(WorldExtent({ 1366, 768 }, 0.75f, 16384), 1025, 576),
        "the picture of the world has the size of the window times the scale, to the nearest pixel");
    Expect(IsExtent(WorldExtent({ 1, 2 }, LEAST, 16384), 1, 1), "it has at least one pixel");
    Expect(IsExtent(WorldExtent({ 3840, 2160 }, 2.0f, 4096), 4096, 2304), "both sides stop where the wider one is as large as the card takes");
}

void CheckMemory() {
    constexpr VkExtent2D WINDOW = { 1000, 1000 };
    const auto fits = [&](float wanted, uint64_t megabytes) { return LargestScaleThatFits(WINDOW, wanted, { megabytes * 1000000, 0, 0, 100 }); };
    Expect(fits(2.0f, 400) == 2.0f && std::abs(fits(2.0f, 225) - 1.5f) < 0.001f && fits(2.0f, 50) == 1.0f && fits(0.5f, 0) == 0.5f,
        "with less memory than the scale needs, the largest one that fits is taken, never less than the window's own size");
    // A picture at twice the window, of which 40 bytes a pixel are measured.
    const auto fitsAfter = [&](uint64_t pixels, uint64_t megabytes) { return LargestScaleThatFits(WINDOW, 2.0f, { megabytes * 1000000, pixels, pixels * 40, 100 }); };
    Expect(fitsAfter(4000000, 160) == 2.0f && std::abs(fitsAfter(4000000, 159) - 1.9937f) < 0.001f && std::abs(fitsAfter(4000000, 90) - 1.5f) < 0.001f,
        "a picture that is there shrinks by what it was measured to take: a megabyte too much costs little");
    Expect(std::abs(fitsAfter(1250000, 50) - 1.1180f) < 0.001f && std::abs(fitsAfter(1250000, 150) - 1.5f) < 0.001f && fitsAfter(1250000, 325) == 2.0f,
        "and grows by the most a pixel may take, with what it does not hold yet");
    float scale = MOST;
    uint32_t tries = 0;
    bool isSmaller = true;

    for (; scale != 1.0f && tries < 100; tries++) {
        const float next = NextSmallerScale(scale);
        isSmaller &= next < scale && next >= 1.0f;
        scale = next;
    }

    Expect(isSmaller && scale == 1.0f && tries < 10, "pictures the card refuses are tried smaller, down to the window's own size");
    scale = 0.5f;
    bool wasLeast = false;

    for (tries = 0; scale != 1.0f && tries < 100; tries++) {
        wasLeast |= scale == LEAST;
        scale = NextSmallerScale(scale);
    }

    Expect(wasLeast && scale == 1.0f, "a small one down to the least of the setting, and then there is none of its own");
}

Image MakePicture(Test& test, VkFormat format, VkImageUsageFlags usage, uint32_t width, uint32_t height) {
    ImageDesc desc;
    desc.format = format;
    desc.width = width;
    desc.height = height;
    desc.usage = usage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    desc.name = "Picture to scale";
    return test.context.CreateImage(desc);
}

Image MakeColour(Test& test, uint32_t width, uint32_t height) {
    return MakePicture(test, SCENE_FORMAT_BYTE, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, width, height);
}

/// Bytes between a buffer and an aspect of a picture, both ways.
VkBufferImageCopy Whole(const Image& picture, VkImageAspectFlags aspect) {
    VkBufferImageCopy region = {};
    region.imageSubresource = { aspect, 0, 0, 1 };
    region.imageExtent = { picture.width, picture.height, 1 };
    return region;
}

void Fill(Test& test, Image& picture, const std::vector<uint32_t>& pixels) {
    const VkDeviceSize bytes = pixels.size() * sizeof(uint32_t);
    Buffer upload = test.context.CreateBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, BufferMemory::Upload, "Pixels to scale");
    memcpy(upload.mapped, pixels.data(), bytes);
    const VkCommandBuffer commands = test.frames.Commands();
    Transition(commands, picture, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    const VkBufferImageCopy region = Whole(picture, VK_IMAGE_ASPECT_COLOR_BIT);
    vkCmdCopyBufferToImage(commands, upload.handle, picture.handle, picture.layout, 1, &region);
    test.frames.Finish();
    test.context.DestroyBuffer(upload);
}

template<typename T> std::vector<T> Read(Test& test, Image& picture, VkImageAspectFlags aspect) {
    std::vector<T> values(static_cast<size_t>(picture.width) * picture.height);
    const VkDeviceSize bytes = values.size() * sizeof(T);
    Buffer readback = test.context.CreateBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, BufferMemory::Readback, "Scaled pixels");
    const VkCommandBuffer commands = test.frames.Commands();
    Transition(commands, picture, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    const VkBufferImageCopy region = Whole(picture, aspect);
    vkCmdCopyImageToBuffer(commands, picture.handle, picture.layout, readback.handle, 1, &region);
    VkMemoryBarrier2 barrier = { VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 };
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    VkDependencyInfo dependency = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &dependency);
    test.frames.Finish();
    memcpy(values.data(), readback.mapped, bytes);
    test.context.DestroyBuffer(readback);
    return values;
}

constexpr uint32_t SIDE = 16;

/// Red grows by this a column, green a row. All the ways that mix keep such a slope as it is.
constexpr uint32_t STEP = 16;

constexpr uint32_t Colour(uint32_t red, uint32_t green) {
    return 0xFF000000u | red << 16 | green << 8;
}

/// A picture of SIDE pixels brought to a square of another size.
using Scaling = std::function<std::vector<uint32_t>(uint32_t side, ResampleWay way)>;

/// Whether a scaled slope is one, upright and where it was. At the ends the ways take what is there for what is not: no pixel nearer than
/// `margin` pixels of the source to them is looked at.
bool IsSlope(const std::vector<uint32_t>& pixels, uint32_t side, bool isMixed, double margin) {
    if (pixels.size() != static_cast<size_t>(side) * side) {
        return false;
    }

    for (uint32_t i = 0; i < pixels.size(); i++) {
        const std::array<double, 2> places = { (i % side + 0.5) * SIDE / side, (i / side + 0.5) * SIDE / side };
        const std::array<uint32_t, 2> values = { pixels[i] >> 16 & 0xFF, pixels[i] >> 8 & 0xFF };
        const bool isAtEnd = std::ranges::any_of(places, [margin](double place) { return place < margin || place > SIDE - margin; });

        for (size_t axis = 0; axis < 2; axis++) {
            const double wanted = (isMixed ? places[axis] - 0.5 : std::floor(places[axis])) * STEP;

            if (!isAtEnd && std::abs(values[axis] - wanted) > 1.0) {
                printf("  %u,%u of %u: %08X, wanted %.2f on axis %zu\n", i % side, i / side, side, pixels[i], wanted, axis);
                return false;
            }
        }
    }

    return true;
}

void FillSlope(Test& test, Image& picture) {
    std::vector<uint32_t> pixels(static_cast<size_t>(SIDE) * SIDE);

    for (uint32_t i = 0; i < pixels.size(); i++) {
        pixels[i] = Colour(i % SIDE * STEP, i / SIDE * STEP);
    }

    Fill(test, picture, pixels);
}

void CheckSlope(const Scaling& scaled, double cubicMargin, const char* what) {
    printf("%s\n", what);
    Expect(IsSlope(scaled(SIDE, ResampleWay::Point), SIDE, false, 0.0), "a picture of the same size stays as it is");
    Expect(IsSlope(scaled(48, ResampleWay::Smooth), 48, true, 0.5) && IsSlope(scaled(20, ResampleWay::Smooth), 20, true, 0.5), "a smaller one is brought up between its pixels");
    Expect(IsSlope(scaled(48, ResampleWay::Point), 48, false, 0.0), "or by the nearest one");
    Expect(IsSlope(scaled(48, ResampleWay::Cubic), 48, true, cubicMargin) && IsSlope(scaled(20, ResampleWay::Cubic), 20, true, cubicMargin), "or by the cubic");
    Expect(IsSlope(scaled(8, ResampleWay::Smooth), 8, true, 0.5) && IsSlope(scaled(8, ResampleWay::Cubic), 8, true, cubicMargin), "one of twice the size gives the mean of its pixels");
}

void CheckCopies(Test& test) {
    Image source = MakeColour(test, SIDE, SIDE);
    FillSlope(test, source);
    CheckSlope([&](uint32_t side, ResampleWay way) {
        Image target = MakeColour(test, side, side);
        CopyScaled(test.frames.Commands(), source, target, way);
        const std::vector<uint32_t> pixels = Read<uint32_t>(test, target, VK_IMAGE_ASPECT_COLOR_BIT);
        test.frames.Retire(target);
        return pixels;
    }, 0.5, "scaling by the copy of the card:");
    test.frames.Retire(source);
    test.frames.Finish();
}

bool WaitUntilReady(Test& test, ResamplePass& pass, const ResampleChoice& choice, const Image& source, const Image& target) {
    for (uint32_t i = 0; i < 20000 && !pass.Prepare(choice, source, target) && pass.Waiting(); i++) {
        test.frames.Submit();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    return pass.Prepare(choice, source, target);
}

std::shared_ptr<TranslatedPrograms> ReadPrograms(const char* folder) {
    return std::make_shared<TranslatedPrograms>([folder = std::filesystem::path(folder ? folder : "")](const std::string& name, size_t most, std::vector<std::byte>& bytes) {
        bytes = folder.empty() ? ModernProgramsTest::Bytes() : ModernProgramsTest::ReadFile(folder / name);

        if (bytes.size() > most) {
            bytes.clear();
        }

        return !bytes.empty();
    }, std::string());
}

void CheckPrograms(Test& test, const char* folder) {
    ResamplePass pass;
    pass.Create(test.context, test.frames, test.bindless, test.pipelines, ReadPrograms(folder));
    Image source = MakeColour(test, SIDE, SIDE);
    FillSlope(test, source);
    const Scaling scaled = [&](uint32_t side, ResampleWay way) {
        Image target = MakeColour(test, side, side);
        const ResampleChoice choice = ModernPrograms::ChooseResample(way, { .picture = { SIDE, SIDE } }, { side, side });
        std::vector<uint32_t> pixels;

        if (WaitUntilReady(test, pass, choice, source, target)) {
            pass.Draw(test.frames.Commands(), source, target);
            pixels = Read<uint32_t>(test, target, VK_IMAGE_ASPECT_COLOR_BIT);
        }

        test.frames.Retire(target);
        return pixels;
    };

    if (folder) {
        CheckSlope(scaled, 2.0, "scaling by the programs of the player's files:");
        std::vector<uint32_t> edge(static_cast<size_t>(SIDE) * SIDE);

        for (uint32_t i = 0; i < edge.size(); i++) {
            edge[i] = i % SIDE < SIDE / 2 ? Colour(64, 64) : Colour(192, 192);
        }

        Fill(test, source, edge);
        const auto isSteeper = [](const std::vector<uint32_t>& pixels) {
            return std::ranges::any_of(pixels, [](uint32_t pixel) { return (pixel >> 8 & 0xFF) > 194; }) && std::ranges::any_of(pixels, [](uint32_t pixel) { return (pixel >> 8 & 0xFF) < 62; });
        };
        Expect(isSteeper(scaled(48, ResampleWay::Cubic)) && !isSteeper(scaled(48, ResampleWay::Smooth)), "the cubic makes an edge steeper than it was, the smooth one does not");
    } else {
        Expect(scaled(48, ResampleWay::Cubic).empty() && !pass.Waiting(), "without the files there are no programs, and nothing is asked for again");
    }

    pass.Forget();
    test.frames.Retire(source);
    test.frames.Finish();
    pass.Destroy();
}

void CheckDepth(Test& test) {
    if (!CanScaleDepth(test.context)) {
        printf("skipped: this card cannot scale a depth\n");
        return;
    }

    const VkFormat format = test.context.m_depthFormat;
    const VkImageAspectFlags aspects = VK_IMAGE_ASPECT_DEPTH_BIT | (format == VK_FORMAT_D32_SFLOAT || format == VK_FORMAT_D16_UNORM ? 0 : VK_IMAGE_ASPECT_STENCIL_BIT);
    Image source = MakePicture(test, format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, 8, 8);
    Image target = MakePicture(test, format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, 24, 24);
    const VkCommandBuffer commands = test.frames.Commands();
    Transition(commands, source, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    constexpr VkClearDepthStencilValue QUARTER = { 0.25f, 0 };
    const VkImageSubresourceRange all = { aspects, 0, 1, 0, 1 };
    vkCmdClearDepthStencilImage(commands, source.handle, source.layout, &QUARTER, 1, &all);
    CopyScaledDepth(commands, source, target);
    // As the bits of a copy to a buffer have it: a float, 24 bits or 16.
    bool isRight = false;

    if (format == VK_FORMAT_D32_SFLOAT || format == VK_FORMAT_D32_SFLOAT_S8_UINT) {
        isRight = std::ranges::all_of(Read<float>(test, target, VK_IMAGE_ASPECT_DEPTH_BIT), [](float depth) { return depth == 0.25f; });
    } else if (format == VK_FORMAT_D24_UNORM_S8_UINT) {
        isRight = std::ranges::all_of(Read<uint32_t>(test, target, VK_IMAGE_ASPECT_DEPTH_BIT), [](uint32_t depth) { return ((depth & 0xFFFFFF) + 2) >> 2 == 0x100000; });
    } else {
        isRight = std::ranges::all_of(Read<uint16_t>(test, target, VK_IMAGE_ASPECT_DEPTH_BIT), [](uint16_t depth) { return (depth + 2) >> 2 == 0x1000; });
    }

    Expect(isRight,
        "the depth of the world is brought to the size of the window");
    test.frames.Retire(source);
    test.frames.Retire(target);
    test.frames.Finish();
}

} // namespace

void CheckWorldScale(Test& test, const char* folder) {
    CheckSizes();
    CheckMemory();
    CheckCopies(test);
    CheckPrograms(test, folder);
    CheckDepth(test);
}
