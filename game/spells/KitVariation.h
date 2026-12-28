#pragma once

#include <cstdint>
#include "engine/math/C3Vector.h"

struct SpellVisualKitModelAttachRow;
struct SpellVisualKitRow;

/**
 * What a kit of a newer visual leaves to chance: how long it waits, and where and how large each of its models is.
 *
 * A row says a value and how far from it the model may be. The value is drawn once for each time the kit plays, from
 * the numbers of the client itself (g_rndSeed), evenly, on both sides of what the row says; it then stays the same for
 * as long as the model is shown. A row that leaves nothing to chance draws nothing.
 */
namespace KitVariation {

/// Where a model of a kit is on its attachment, how it is turned, in radians, and its size.
struct Placement {
    C3Vector offset;
    float yaw = 0.0f;
    float pitch = 0.0f;
    float roll = 0.0f;
    float scale = 1.0f;
};

Placement DrawPlacement(const SpellVisualKitModelAttachRow& attach);

/** The milliseconds the kit waits before it plays. */
uint32_t DrawDelay(const SpellVisualKitRow& kit);

} // namespace KitVariation
