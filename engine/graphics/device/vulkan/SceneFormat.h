#pragma once

#include <cstdint>
#include <span>
#include "engine/graphics/device/vulkan/Context.h"

namespace GxVk {

/// What the main picture keeps of a colour: 8 bits, or 10 bits with 2 of opacity, which nothing that is drawn reads. A pixel takes as
/// much memory in both.
inline constexpr VkFormat SCENE_FORMAT_BYTE = VK_FORMAT_B8G8R8A8_UNORM;
inline constexpr VkFormat SCENE_FORMAT_FINE = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
/// The name of the second one, for the log and for Context::ImageFeatures.
inline constexpr const char* SCENE_FORMAT_FINE_NAME = "Abgr2101010";

/// What a card does with a format.
struct FormatUses {
    VkFormatFeatureFlags features = 0;
    /// A compute program that does not name the format can read and write an image of it.
    bool isWrittenWithoutFormat = false;
};

/**
 * Whether a card can have the main picture in the fine format: drawn into with blending, read through a filter, copied and scaled. It
 * must not lose the smoothing of the edges by it: what the smoothing can do to a picture of bytes it can do to the other.
 */
constexpr bool TakesFineScene(const FormatUses& bytes, const FormatUses& fine) {
    constexpr VkFormatFeatureFlags NEEDED = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT
        | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT | VK_FORMAT_FEATURE_BLIT_SRC_BIT
        | VK_FORMAT_FEATURE_BLIT_DST_BIT;
    return (fine.features & NEEDED) == NEEDED && (fine.isWrittenWithoutFormat || !bytes.isWrittenWithoutFormat);
}

bool TakesFineScene(const Context& context);

/**
 * The format to make the main picture in. With several samples a pixel it is of bytes: their mean is taken in linear light, through a
 * view that the fine format has no twin for, and without it the edges would be darker.
 *
 * @param isTaken  what TakesFineScene says of the card
 */
constexpr VkFormat ChooseSceneFormat(bool wantsFine, bool isTaken, VkSampleCountFlagBits samples) {
    return wantsFine && isTaken && samples == VK_SAMPLE_COUNT_1_BIT ? SCENE_FORMAT_FINE : SCENE_FORMAT_BYTE;
}

/// An image of this format can be read and written by a program that does not name the format.
bool IsWrittenWithoutFormat(VkPhysicalDevice device, VkFormat format);

/**
 * Pixels of the main picture as B8G8R8A8, the nearest value of each channel.
 *
 * @param from  as many pixels as there is room for, as the card copied them
 */
void ReadScenePixels(VkFormat format, std::span<const uint32_t> from, std::span<uint32_t> to);

} // namespace GxVk
