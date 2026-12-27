// The format of the main picture (SceneFormat.h), and its last copy to a window with a noise (LastCopyPass.h). The noise needs the
// programs of a player's files.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <thread>
#include "engine/graphics/device/modern-programs/LastCopy.h"
#include "engine/graphics/device/vulkan/LastCopyPass.h"
#include "engine/graphics/device/vulkan/SceneFormat.h"
#include "engine/graphics/device/vulkan/TranslatedPrograms.h"
#include "tools/gx-vulkan-test/Test.h"
#include "tools/modern-programs-test/Test.h"

using namespace GxVk;

namespace {

namespace Modern = ModernPrograms;

using Pixels = std::vector<uint32_t>;
/// Red, green and blue, 0 to 1023.
using FineColour = std::array<uint32_t, 3>;

constexpr VkImageUsageFlags PICTURE_USAGE = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

void CheckChoice() {
    constexpr FormatUses ALL = { ~0u, true };
    constexpr FormatUses NOT_SMOOTHED = { ~0u, false };
    Expect(TakesFineScene(ALL, ALL) && TakesFineScene(NOT_SMOOTHED, NOT_SMOOTHED), "a card that does with 10 bits a colour what it does with 8 draws the world with 10");
    Expect(!TakesFineScene(ALL, NOT_SMOOTHED), "one that could no longer smooth the edges stays at 8");
    bool isRefused = !TakesFineScene(ALL, {});

    for (const VkFormatFeatureFlags missing : { VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT, VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT, VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT,
             VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT, VK_FORMAT_FEATURE_BLIT_SRC_BIT, VK_FORMAT_FEATURE_BLIT_DST_BIT }) {
        isRefused &= !TakesFineScene(ALL, { ~static_cast<VkFormatFeatureFlags>(missing), true });
    }

    Expect(isRefused, "and so does one that cannot draw into it, blend, filter or scale");
    bool isByte = ChooseSceneFormat(false, true, VK_SAMPLE_COUNT_1_BIT) == SCENE_FORMAT_BYTE && ChooseSceneFormat(true, false, VK_SAMPLE_COUNT_1_BIT) == SCENE_FORMAT_BYTE;

    for (const VkSampleCountFlagBits samples : { VK_SAMPLE_COUNT_2_BIT, VK_SAMPLE_COUNT_4_BIT, VK_SAMPLE_COUNT_8_BIT }) {
        isByte &= ChooseSceneFormat(true, true, samples) == SCENE_FORMAT_BYTE;
    }

    Expect(ChooseSceneFormat(true, true, VK_SAMPLE_COUNT_1_BIT) == SCENE_FORMAT_FINE && isByte, "the world has 10 bits when that is asked for, the card can and a pixel has one sample");
}

void CheckReading() {
    bool isNearest = true;

    for (uint32_t value = 0; value < 1024; value++) {
        const std::array<uint32_t, 1> from = { value | (1023 - value) << 10 | value << 20 | 3u << 30 };
        std::array<uint32_t, 1> to = {};
        ReadScenePixels(SCENE_FORMAT_FINE, from, to);
        const uint32_t red = static_cast<uint32_t>(std::lround(value * 255.0 / 1023.0));
        const uint32_t green = static_cast<uint32_t>(std::lround((1023 - value) * 255.0 / 1023.0));
        isNearest &= to[0] == (0xFF000000u | red << 16 | green << 8 | red);
    }

    Expect(isNearest, "a pixel of 10 bits a colour is read as the nearest one of 8");
    const std::array<uint32_t, 2> bytes = { 0x12345678, 0x9ABCDEF0 };
    std::array<uint32_t, 2> same = {};
    ReadScenePixels(SCENE_FORMAT_BYTE, bytes, same);
    Expect(same == bytes, "and one of 8 bits as it is");
}

Image MakePicture(Test& test, VkFormat format, uint32_t width, uint32_t height) {
    ImageDesc desc;
    desc.format = format;
    desc.width = width;
    desc.height = height;
    desc.usage = PICTURE_USAGE;
    desc.name = "Picture to copy";
    return test.context.CreateImage(desc);
}

void Clear(Test& test, Image& picture, const FineColour& colour) {
    const VkCommandBuffer commands = test.frames.Commands();
    Transition(commands, picture, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    const VkClearColorValue value = { { colour[0] / 1023.0f, colour[1] / 1023.0f, colour[2] / 1023.0f, 1.0f } };
    const VkImageSubresourceRange all = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCmdClearColorImage(commands, picture.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &value, 1, &all);
}

void Scale(Test& test, Image& from, Image& to) {
    const VkCommandBuffer commands = test.frames.Commands();
    Transition(commands, from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    Transition(commands, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    VkImageBlit region = {};
    region.srcSubresource = region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.srcOffsets[1] = { static_cast<int32_t>(from.width), static_cast<int32_t>(from.height), 1 };
    region.dstOffsets[1] = { static_cast<int32_t>(to.width), static_cast<int32_t>(to.height), 1 };
    vkCmdBlitImage(commands, from.handle, from.layout, to.handle, to.layout, 1, &region, VK_FILTER_LINEAR);
}

Pixels Read(Test& test, Image& picture) {
    Pixels pixels(static_cast<size_t>(picture.width) * picture.height);
    const VkDeviceSize bytes = pixels.size() * sizeof(uint32_t);
    Buffer readback = test.context.CreateBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, BufferMemory::Readback, "Copied pixels");
    const VkCommandBuffer commands = test.frames.Commands();
    Transition(commands, picture, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    VkBufferImageCopy region = {};
    region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.imageExtent = { picture.width, picture.height, 1 };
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
    memcpy(pixels.data(), readback.mapped, bytes);
    test.context.DestroyBuffer(readback);
    return pixels;
}

/// The mean of each channel of B8G8R8A8 pixels is that of the colour, and no pixel is a unit away. Cards round what is drawn up to a tenth
/// of a unit early or late; without the noise some of these colours would be four tenths of a unit away.
bool IsColour(const Pixels& pixels, const FineColour& colour) {
    bool isRight = true;

    for (uint32_t channel = 0; channel < 3; channel++) {
        const double wanted = colour[channel] * 255.0 / 1023.0;
        double sum = 0.0;
        double farthest = 0.0;

        for (const uint32_t pixel : pixels) {
            const double value = pixel >> (16 - channel * 8) & 0xFF;
            sum += value;
            farthest = std::max(farthest, std::abs(value - wanted));
        }

        const double mean = sum / static_cast<double>(pixels.size());

        if (std::abs(mean - wanted) > 0.1 || farthest >= 1.0) {
            printf("  channel %u: mean %.3f, wanted %.3f, farthest pixel %.3f away\n", channel, mean, wanted, farthest);
            isRight = false;
        }
    }

    return isRight;
}

/// What the desktop shows of the window, as B8G8R8A8.
Pixels WindowPixels(HWND window) {
    RECT client;
    GetClientRect(window, &client);
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = client.right;
    info.bmiHeader.biHeight = -client.bottom;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    const HDC memory = CreateCompatibleDC(nullptr);
    const HBITMAP bitmap = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    Pixels pixels(static_cast<size_t>(client.right) * client.bottom);

    if (bitmap) {
        const HGDIOBJ old = SelectObject(memory, bitmap);
        // 2 is PW_RENDERFULLCONTENT: with what the card drew.
        PrintWindow(window, memory, PW_CLIENTONLY | 2);
        GdiFlush();
        memcpy(pixels.data(), bits, pixels.size() * sizeof(uint32_t));
        SelectObject(memory, old);
        DeleteObject(bitmap);
    }

    DeleteDC(memory);
    return pixels;
}

bool WaitUntilReady(Test& test, LastCopyPass& pass, const Image& source) {
    for (uint32_t i = 0; i < 20000 && !pass.Prepare(source, Swapchain::FORMAT); i++) {
        if (!pass.Waiting()) {
            return false;
        }

        test.frames.Submit();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    return pass.Prepare(source, Swapchain::FORMAT);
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

/// A window of frames of one colour. @return what it shows then
Pixels Show(Test& test, HWND window, Image& picture, const FineColour& colour, LastCopyPass* pass) {
    bool isShown = true;

    for (uint32_t frame = 0; frame < 6; frame++) {
        Clear(test, picture, colour);
        isShown &= !pass || pass->Prepare(picture, Swapchain::FORMAT);
        isShown &= test.swapchain.Present(picture, false, pass);
    }

    Sleep(100);
    return isShown ? WindowPixels(window) : Pixels();
}

void CheckNoise(Test& test, HWND window, LastCopyPass& pass) {
    // Between two of 8 bits, on one, and both ends.
    constexpr std::array<FineColour, 4> COLOURS = { { { 413, 414, 415 }, { 90, 511, 1022 }, { 0, 1023, 0 }, { 1, 2, 3 } } };
    Image scene = MakePicture(test, SCENE_FORMAT_FINE, 320, 200);
    Image copy = MakePicture(test, SCENE_FORMAT_FINE, 320, 200);
    Image quarter = MakePicture(test, SCENE_FORMAT_FINE, 80, 50);
    Image target = MakePicture(test, Swapchain::FORMAT, 320, 200);
    bool isRight = WaitUntilReady(test, pass, copy);
    Expect(isRight, "the programs of the last copy are made from the player's files");
    bool hasNoise = false;

    if (!isRight) {
        return;
    }

    for (const FineColour& colour : COLOURS) {
        // As the glow does: down to a quarter and up again, never through 8 bits.
        Clear(test, scene, colour);
        Scale(test, scene, quarter);
        Scale(test, quarter, copy);
        isRight &= pass.Prepare(copy, Swapchain::FORMAT);
        const VkCommandBuffer commands = test.frames.Commands();
        Transition(commands, target, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        pass.Draw(commands, copy, target.targetViews[0], { target.width, target.height });
        const Pixels pixels = Read(test, target);
        isRight &= IsColour(pixels, colour);
        hasNoise |= std::ranges::any_of(pixels, [&](uint32_t pixel) { return pixel != pixels[0]; });
    }

    Expect(isRight && hasNoise, "a flat colour of 10 bits keeps its mean through its copies and the last one, black and white stay as they are");
    const Pixels shown = Show(test, window, copy, COLOURS[0], &pass);
    Expect(!shown.empty() && IsColour(shown, COLOURS[0]), "and in the window");
    pass.Forget();

    for (Image* picture : { &scene, &copy, &quarter, &target }) {
        test.frames.Retire(*picture);
    }

    test.frames.Finish();
}

} // namespace

void CheckLastCopy(Test& test, HWND window, const char* folder) {
    CheckChoice();
    CheckReading();

    // A colour both formats have: the plain copy gives it to every pixel.
    constexpr FineColour PLAIN = { 341, 682, 1023 };
    constexpr uint32_t PLAIN_BYTES = 0x55AAFF;
    const auto isPlain = [&](VkFormat format, const char* what) {
        Image picture = MakePicture(test, format, 320, 200);
        const Pixels shown = Show(test, window, picture, PLAIN, nullptr);
        Expect(!shown.empty() && std::ranges::all_of(shown, [](uint32_t pixel) { return (pixel & 0xFFFFFF) == PLAIN_BYTES; }), what);
        test.frames.Retire(picture);
    };
    isPlain(SCENE_FORMAT_BYTE, "a picture of 8 bits goes to the window as it is");

    if (!TakesFineScene(test.context)) {
        printf("skipped: this card has no picture of 10 bits a colour to draw into\n");
        return;
    }

    isPlain(SCENE_FORMAT_FINE, "one of 10 bits goes there without the programs too");
    LastCopyPass pass;
    pass.Create(test.context, test.frames, test.bindless, test.pipelines, ReadPrograms(folder));

    if (folder) {
        CheckNoise(test, window, pass);
    } else {
        Image picture = MakePicture(test, SCENE_FORMAT_FINE, 64, 64);
        Expect(!WaitUntilReady(test, pass, picture) && !pass.Waiting(), "without the files there is no noise, and nothing is asked for again");
        test.frames.Retire(picture);
    }

    test.frames.Finish();
    pass.Destroy();
}
