#pragma once

#include <cstdint>
#include <volk.h>
#include "engine/graphics/device/modern-programs/Resample.h"
#include "engine/graphics/device/vulkan/Context.h"

namespace GxVk {

/**
 * The size of the picture of the world: that of the window times the scale, to the nearest pixel, at least 1 and at most what the card
 * takes on both sides.
 */
VkExtent2D WorldExtent(VkExtent2D window, float scale, uint32_t mostSide);

/// The memory for all that has the size of the picture of the world.
struct WorldRoom {
    /// What may be filled, that of the picture there is included.
    uint64_t bytes = 0;
    /// The pixels of the picture there is, and what they and the passes over them take: measured, but not all of it. None without a picture.
    uint64_t madePixels = 0;
    uint64_t madeBytes = 0;
    /// What each pixel beyond them takes at the most.
    uint64_t bytesForMore = 1;
};

/**
 * The largest scale up to the wanted one whose pictures fit in a memory. One is always given: it needs no picture of its own. What is
 * wanted under one needs less than one, and is given too.
 *
 * A picture that has to shrink does so by its own measure, so that a few bytes too many cost few pixels. One that may grow does so by the
 * most a pixel takes: what is not measured grows with it, and may hold nothing yet.
 */
float LargestScaleThatFits(VkExtent2D window, float wanted, const WorldRoom& room);

/// The scale to try after the card refused the pictures of this one: a tenth less, but not under the least of the setting; 1 for none left.
float NextSmallerScale(float refused);

/**
 * Scales a picture into another by the copy of the card, which knows no cubic one: that is a smooth one. Both have one sample a pixel, and are
 * left in the layouts of a copy. Outside a pass.
 */
void CopyScaled(VkCommandBuffer commands, Image& source, Image& target, ModernPrograms::ResampleWay way);

/// Whether the card can scale the depth of the world for what is drawn after it.
bool CanScaleDepth(const Context& context);

/// The nearest depth of the source for each pixel of the target. As above.
void CopyScaledDepth(VkCommandBuffer commands, Image& source, Image& target);

} // namespace GxVk
