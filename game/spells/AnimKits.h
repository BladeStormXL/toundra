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
/** The segment this one goes back to when it is over and none starts at its end; null when it says none. */
const AnimKitSegmentRow* LoopOf(const AnimKitSegmentRow& segment, Segments segments);
/** Whether the segment, once there, is held for as long as the kit lasts. */
bool Rests(const AnimKitSegmentRow& segment, Segments segments);

/// The way through a kit, from its first segment.
struct Path {
    const AnimKitSegmentRow* last = nullptr;    ///< the one the way comes to; null for a kit without segments
    const AnimKitSegmentRow* closing = nullptr; ///< played once at the end of the kit
    uint32_t count = 0;                         ///< the segments up to the last one
    bool rests = false;                         ///< the last one is held
    bool cut = false;                           ///< the last one has an end that is not known, and another would follow
    bool beside = false;                        ///< the kit has others, which start by themselves
};

Path PathOf(Segments segments);

} // namespace AnimKits
