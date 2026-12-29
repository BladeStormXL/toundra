// The picture of the world at another scale (WorldScale.h): its size, what is tried when memory is short, and the copies that bring its
// colour and depth to the size of the window.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/vulkan/SceneFormat.h"
#include "engine/graphics/device/vulkan/WorldScale.h"
#include "tools/gx-vulkan-test/Test.h"

using namespace GxVk;

namespace {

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
    Expect(ChooseResample(0, false) == ResampleWay::Point && ChooseResample(0, true) == ResampleWay::Point && ChooseResample(1, false) == ResampleWay::Linear
            && ChooseResample(2, false) == ResampleWay::Cubic && ChooseResample(2, true) == ResampleWay::Linear,
        "the cubic read is for a picture smaller than the window");
}

void CheckMemory() {
    constexpr VkExtent2D WINDOW = { 1000, 1000 };
    const auto fits = [&](float wanted, uint64_t megabytes) { return LargestScaleThatFits(WINDOW, wanted, megabytes * 1000000, 100); };
    Expect(fits(2.0f, 400) == 2.0f && std::abs(fits(2.0f, 225) - 1.5f) < 0.001f && fits(2.0f, 50) == 1.0f && fits(0.5f, 0) == 0.5f,
        "with less memory than the scale needs, the largest one that fits is taken, never less than the window's own size");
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

/// Opaque, the same in its three channels.
constexpr uint32_t Grey(uint32_t value) {
    return 0xFF000000u | value << 16 | value << 8 | value;
}

/// A grey that grows by STEP a column: the linear read of it is known everywhere.
constexpr uint32_t SIDE = 16;
constexpr uint32_t STEP = 16;

bool IsSlope(const std::vector<uint32_t>& pixels, uint32_t width, uint32_t firstColumn, uint32_t columns, bool isLinear) {
    bool isRight = true;

    for (size_t i = 0; i < pixels.size(); i++) {
        const double place = (i % width + 0.5) * columns / width;
        const double column = isLinear ? std::clamp(place - 0.5, 0.0, columns - 1.0) : std::floor(place);
        // The columns beside the part are read by neither: the part ends where the picture does, or the test keeps from its ends.
        const double wanted = (firstColumn + column) * STEP;
        const bool isAtEnd = isLinear && (place < 0.5 || place > columns - 0.5);
        const uint32_t value = pixels[i] & 0xFF;

        if (pixels[i] != Grey(value) || (!isAtEnd && std::abs(value - wanted) > 1.0)) {
            printf("  pixel %zu of %u a row: %08X, wanted %.2f\n", i, width, pixels[i], wanted);
            isRight = false;
            break;
        }
    }

    return isRight;
}

void CheckColour(Test& test) {
    Image source = MakeColour(test, SIDE, SIDE);
    std::vector<uint32_t> pixels(static_cast<size_t>(SIDE) * SIDE);

    for (size_t i = 0; i < pixels.size(); i++) {
        pixels[i] = Grey(static_cast<uint32_t>(i % SIDE) * STEP);
    }

    Fill(test, source, pixels);
    const auto scaled = [&](uint32_t width, const VkRect2D& part, ResampleWay way) {
        Image target = MakeColour(test, width, width);
        CopyScaled(test.frames.Commands(), { source, part, target, way });
        const std::vector<uint32_t> result = Read<uint32_t>(test, target, VK_IMAGE_ASPECT_COLOR_BIT);
        test.frames.Retire(target);
        return result;
    };
    constexpr VkRect2D ALL = { {}, { SIDE, SIDE } };
    Expect(scaled(SIDE, ALL, ResampleWay::Linear) == pixels && scaled(SIDE, ALL, ResampleWay::Point) == pixels, "a copy to the same size changes nothing");
    Expect(IsSlope(scaled(48, ALL, ResampleWay::Linear), 48, 0, SIDE, true) && IsSlope(scaled(20, ALL, ResampleWay::Linear), 20, 0, SIDE, true),
        "a smaller world is scaled up between its pixels");
    Expect(IsSlope(scaled(48, ALL, ResampleWay::Point), 48, 0, SIDE, false), "or by the nearest one");
    Expect(IsSlope(scaled(8, ALL, ResampleWay::Linear), 8, 0, SIDE, true), "one of twice the size gives the mean of its pixels");
    Expect(IsSlope(scaled(24, { { 4, 2 }, { 8, 8 } }, ResampleWay::Linear), 24, 4, 8, true), "a part of the picture is read as a whole one is");
    test.frames.Retire(source);
    test.frames.Finish();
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

void CheckWorldScale(Test& test) {
    CheckSizes();
    CheckMemory();
    CheckColour(test);
    CheckDepth(test);
}
