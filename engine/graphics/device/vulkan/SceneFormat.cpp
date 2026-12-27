#include "engine/graphics/device/vulkan/SceneFormat.h"
#include <algorithm>

namespace GxVk {

bool IsWrittenWithoutFormat(VkPhysicalDevice device, VkFormat format) {
    VkFormatProperties3 more = { VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3 };
    VkFormatProperties2 properties = { VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2, &more };
    vkGetPhysicalDeviceFormatProperties2(device, format, &properties);
    constexpr VkFormatFeatureFlags2 NEEDED = VK_FORMAT_FEATURE_2_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_2_STORAGE_READ_WITHOUT_FORMAT_BIT | VK_FORMAT_FEATURE_2_STORAGE_WRITE_WITHOUT_FORMAT_BIT;
    return (more.optimalTilingFeatures & NEEDED) == NEEDED;
}

bool TakesFineScene(const Context& context) {
    const FormatUses bytes = { 0, IsWrittenWithoutFormat(context.m_physicalDevice, SCENE_FORMAT_BYTE) };
    const FormatUses fine = { context.ImageFeatures(SCENE_FORMAT_FINE, SCENE_FORMAT_FINE_NAME), IsWrittenWithoutFormat(context.m_physicalDevice, SCENE_FORMAT_FINE) };
    return TakesFineScene(bytes, fine);
}

/// 0 to 1023 as 0 to 255.
static constexpr uint32_t ToByte(uint32_t value) {
    return (value * 255 + 511) / 1023;
}

void ReadScenePixels(VkFormat format, std::span<const uint32_t> from, std::span<uint32_t> to) {
    if (format != SCENE_FORMAT_FINE) {
        std::ranges::copy(from.first(to.size()), to.begin());
        return;
    }

    for (size_t i = 0; i < to.size(); i++) {
        const uint32_t pixel = from[i];
        to[i] = ToByte(pixel >> 20 & 0x3FF) | ToByte(pixel >> 10 & 0x3FF) << 8 | ToByte(pixel & 0x3FF) << 16 | (pixel >> 30) * 85 << 24;
    }
}

} // namespace GxVk
