#include "engine/graphics/device/vulkan/WorldScale.h"

#include <algorithm>
#include <cmath>
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/vulkan/Frames.h"

namespace GxVk {

namespace {

void Scale(VkCommandBuffer commands, Image& source, const VkRect2D& part, Image& target, VkImageAspectFlags aspect, VkFilter filter) {
    Transition(commands, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    Transition(commands, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    VkImageBlit region = {};
    region.srcSubresource = region.dstSubresource = { aspect, 0, 0, 1 };
    region.srcOffsets[0] = { part.offset.x, part.offset.y, 0 };
    region.srcOffsets[1] = { part.offset.x + static_cast<int32_t>(part.extent.width), part.offset.y + static_cast<int32_t>(part.extent.height), 1 };
    region.dstOffsets[1] = { static_cast<int32_t>(target.width), static_cast<int32_t>(target.height), 1 };
    vkCmdBlitImage(commands, source.handle, source.layout, target.handle, target.layout, 1, &region, filter);
}

} // namespace

VkExtent2D WorldExtent(VkExtent2D window, float scale, uint32_t mostSide) {
    const auto side = [mostSide](uint32_t pixels, float by) {
        return static_cast<uint32_t>(std::clamp<int64_t>(std::llround(static_cast<double>(pixels) * by), 1, std::max(mostSide, 1u)));
    };
    // Both sides by the same, or the world would be drawn wider than it is high.
    const float most = static_cast<float>(mostSide) / static_cast<float>(std::max({ window.width, window.height, 1u }));
    const float by = std::min(scale, std::max(most, 1.0f));
    return { side(window.width, by), side(window.height, by) };
}

float LargestScaleThatFits(VkExtent2D window, float wanted, uint64_t freeBytes, uint64_t bytesForPixel) {
    if (wanted <= 1.0f) {
        return wanted;
    }

    const double atOne = static_cast<double>(window.width) * window.height * static_cast<double>(std::max<uint64_t>(bytesForPixel, 1));
    const double fits = std::sqrt(static_cast<double>(freeBytes) / std::max(atOne, 1.0));
    return std::clamp(static_cast<float>(fits), 1.0f, wanted);
}

float NextSmallerScale(float refused) {
    constexpr float STEP = 0.9f;
    const float next = refused * STEP;

    if (refused > 1.0f) {
        return std::max(next, 1.0f);
    }

    // The last try is the least one itself.
    return refused > CGxDevice::LEAST_RENDER_SCALE ? std::max(next, CGxDevice::LEAST_RENDER_SCALE) : 1.0f;
}

void CopyScaled(VkCommandBuffer commands, const ScaledCopy& copy) {
    Scale(commands, copy.source, copy.part, copy.target, VK_IMAGE_ASPECT_COLOR_BIT, copy.way == ResampleWay::Point ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
}

bool CanScaleDepth(const Context& context) {
    constexpr VkFormatFeatureFlags NEEDED = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
    return (context.ImageFeatures(context.m_depthFormat, "ScaledDepth") & NEEDED) == NEEDED;
}

void CopyScaledDepth(VkCommandBuffer commands, Image& source, Image& target) {
    Scale(commands, source, { {}, { source.width, source.height } }, target, VK_IMAGE_ASPECT_DEPTH_BIT, VK_FILTER_NEAREST);
}

} // namespace GxVk
