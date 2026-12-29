#pragma once

#include <cstdint>
#include <volk.h>
#include "engine/graphics/device/vulkan/Context.h"

namespace GxVk {

/// How the picture of the world is read when it is scaled to the size of the window.
enum class ResampleWay : uint32_t {
    Point,
    Linear,
    Cubic,
};

/**
 * What ResampleQuality stands for.
 *
 * @param quality  0 point, 1 linear, 2 cubic
 * @param shrinks  the picture is larger than the window. The cubic one is made for a smaller picture; the linear one takes the mean of the
 *                 pixels it falls between, which are all there are down to one half
 */
constexpr ResampleWay ChooseResample(int32_t quality, bool shrinks) {
    if (quality <= 0) {
        return ResampleWay::Point;
    }

    return quality == 1 || shrinks ? ResampleWay::Linear : ResampleWay::Cubic;
}

/**
 * The size of the picture of the world: that of the window times the scale, to the nearest pixel, at least 1 and at most what the card
 * takes on both sides.
 */
VkExtent2D WorldExtent(VkExtent2D window, float scale, uint32_t mostSide);

/**
 * The largest scale up to the wanted one whose pictures fit in a memory. One is always given: it needs no picture of its own. What is
 * wanted under one needs less than one, and is given too.
 *
 * @param bytesForPixel  what all the pictures that follow the scale take together for a pixel
 */
float LargestScaleThatFits(VkExtent2D window, float wanted, uint64_t freeBytes, uint64_t bytesForPixel);

/// The scale to try after the card refused the pictures of this one: a tenth less, but not under the least of the setting; 1 for none left.
float NextSmallerScale(float refused);

/// The last step of the world.
struct ScaledCopy {
    Image& source;
    /// What is read of it.
    VkRect2D part;
    /// All of it is written.
    Image& target;
    ResampleWay way = ResampleWay::Linear;
};

/**
 * Scales a part of a picture into another by the copy of the card, which knows no cubic one: that is linear. Both have one sample a pixel, and
 * are left in the layouts of a copy. Outside a pass.
 */
void CopyScaled(VkCommandBuffer commands, const ScaledCopy& copy);

/// Whether the card can scale the depth of the world for what is drawn after it.
bool CanScaleDepth(const Context& context);

/// The nearest depth of the source for each pixel of the target. As above.
void CopyScaledDepth(VkCommandBuffer commands, Image& source, Image& target);

} // namespace GxVk
