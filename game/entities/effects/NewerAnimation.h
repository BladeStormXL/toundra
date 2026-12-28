#pragma once

#include <cstdint>
#include "game/data/db2/AnimationRows.h"

class CEffect;
class CM2Model;

/**
 * The animations the row of a model on a kit gives to that model (SpellVisualKitModelAttachRow): a kit of animations or,
 * without one, an animation to open with, one to hold and one to end with, which are read as a kit of three. A row that says
 * none leaves the model to what it always did: it stands, then holds or loops, then decays.
 *
 * The segments follow one another as those of a unit do (AnimKits::After), on the whole model. When the last one is over and
 * loops to none, the usual end of the effect takes over: one that plays once decays and goes, one that lasts holds. What
 * follows a segment that lasts as long as the kit is the end of the kit: it plays when the effect ends, and the model goes
 * after it. In an effect that plays once nothing loops, and a segment without an end of its own lasts for one play.
 */
struct NewerAnimation {
    using Handler = void (*)(CM2Model*, uint32_t, uint32_t, int32_t, uint32_t, uint64_t);

    Handler usual = nullptr;                    ///< what the end of an animation calls without all this
    const AnimKitSegmentRow* segment = nullptr; ///< the one that plays, or that played last
    uint32_t kitStart = 0;                      ///< on the clock of the models, in milliseconds
    uint32_t started = 0;
    uint32_t plays = 0;                         ///< how many times the segment still plays its animation
    bool runs = false;
    bool ends = false;                          ///< its end plays, and the model goes after it
};

namespace NewerAnimations {

/** The model of the effect is loaded: starts what its row asks of it; false when it asks nothing. */
bool Start(CEffect& effect);
/** Once a frame: the segments that start or end at a time. */
void Update(CEffect& effect);
/** The effect ends: plays the end its row gives, after which the model goes; false when it gives none. */
bool End(CEffect& effect);

} // namespace NewerAnimations
