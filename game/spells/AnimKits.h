#pragma once

#include <cstdint>
#include <span>
#include "game/data/db2/AnimationRows.h"

/**
 * The kits of animations: the segments of one, and how one follows another. A unit and the model of an effect read them by
 * the same rules.
 */
namespace AnimKits {

using Segments = std::span<const AnimKitSegmentRow* const>;

/** The segments of a kit of animations, in their order; empty when the data does not have the kit. */
Segments Of(uint32_t animKitId);
/** The segment that starts at the end of this one, null when none does. */
const AnimKitSegmentRow* After(const AnimKitSegmentRow& segment, Segments segments);

} // namespace AnimKits
