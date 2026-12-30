#pragma once

#include <cstdint>
#include "engine/ui/animations/AnimatedLook.h"

class CScriptRegion;
class CSimpleAnim;
class CSimpleAnimGroup;

/** The change an extension gave an animation, and its target. */
struct TargetedAnimation {
    AnimationChange change;
    /** Null once it is gone: the animation then goes on in time and changes nothing. */
    CScriptRegion* target = nullptr;
    /** No target was named: it is the region of the group, whichever that is. */
    bool isOfGroup = false;
};

/**
 * The animations of the scripts that an extension makes act on another piece, or in another way. Their groups keep the time as
 * all others do. Once all frames are updated, what they gave their targets is put back and laid anew, so that it does not
 * matter which frame was updated first. While nothing of the kind plays, that is one test for each update of the interface.
 */
namespace TargetedAnimations {
    /** What the groups do when they end, for SetGroupEnd. */
    enum GroupEnd : uint32_t {
        KEEP_ALPHA = 0x1, // The targets of its alpha animations keep the last alpha, as if a script had set it.
        KEEP_FRAMES = 0x2, // Those of its sheets still show the last cell, until the group plays again or the picture changes.
    };

    /** Whether the region has such a thing to change. */
    bool HasProperty(CScriptRegion& region, AnimatedProperty property);
    /** @param target  null for the region of the group */
    void Change(CSimpleAnim& animation, const AnimationChange& change, CScriptRegion* target);
    /** The animation does again what its class does. */
    void GiveBack(CSimpleAnim& animation);
    void SetGroupEnd(CSimpleAnimGroup& group, uint32_t end);
    /** All of the groups of a region, and what they do at their end. */
    void GiveBackGroups(CScriptRegion& region);

    /** After the update of all frames. Runs no script. */
    void Update();

    // What the groups, the animations and the regions tell.
    void GroupBegins(CSimpleAnimGroup& group);
    /** It is over, but the scripts do not know yet. */
    void GroupEnds(CSimpleAnimGroup& group);
    /** Asked to stop, also when it had ended before. */
    void GroupStops(CSimpleAnimGroup& group);
    void AnimationMoves(CSimpleAnim& animation, CSimpleAnimGroup* from);
    void AnimationDies(CSimpleAnim& animation);
    void RegionDies(CScriptRegion& region);
}
