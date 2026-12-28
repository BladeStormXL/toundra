#pragma once

#include <cstdint>
#include "game/entities/units/Unit.h"

class CM2Model;

/**
 * The animations a unit plays in place of others: another way to stand, to walk, to run, to talk, for as long as it has an
 * aura that names a set of them (SPELL_AURA_ANIM_REPLACEMENT_SET, AnimationReplacements.h).
 *
 * What a unit does and what its model plays for it are then two animations. All that chooses names the first: standing, a
 * walk, an emote. Units::ResolveAnimForModel turns it into the second, once. What asks what the unit does is given the
 * first back (SourceOf, Units::GetCurrentTorsoAnimId): a crate carried at a walk is still a walk, with the speed, the end
 * and the bones of one.
 */
namespace Units {
    /** Reads the sets again from the auras. @return  whether they changed */
    bool UpdateReplacementSets(Unit unit);
    /**
     * What the unit plays in place of this animation on its own body; the animation itself without a set. Also when the
     * model has nothing in place of the other but to stand: who walks, talks or swims then does it its usual way.
     */
    uint32_t ReplacementOf(Unit unit, uint32_t anim);
    /** What the unit would do with TakeAnim, for a question asked before: the animation itself, or its form when no set replaces it. */
    uint32_t ActionOf(Unit unit, uint32_t anim, CM2Model* model);
    /** ResolveAnimForModel for what is about to be played: SourceOf knows it from then on. */
    uint32_t TakeAnim(Unit unit, uint32_t anim, CM2Model* model);
    /** ReplacementOf for what is about to be played on the own body, without the forms of ResolveAnimForModel. */
    uint32_t TakeReplacement(Unit unit, uint32_t anim);
    /** The same for an animation played as it is, whatever the sets say. */
    uint32_t TakeAnimAsIs(Unit unit, uint32_t anim);
    /** The animation the unit plays this one in place of; itself when it plays it for itself. */
    uint32_t SourceOf(Unit unit, uint32_t played);
    /** Whether the model is the body of the unit: null is what Units::ResolveAnimForModel takes it for, the mount of a rider. */
    bool IsOwnBody(Unit unit, const CM2Model* model);
    /** Whether the body plays this one as the sets of before had it, or as it did without any. */
    bool IsPlayedInOldWay(Unit unit, uint32_t played);
    /**
     * Whether the pose an aura holds the unit in leaves the legs and the body to its sets: it is the very way they have the
     * unit stand, and the unit goes in a way they replace too, which is made for the whole body.
     */
    bool PoseGivesWayToSets(Unit unit, uint32_t held);
    /** The sets changed: what the unit goes on doing is played again as they say. What it does once is played to its end. */
    void PlayReplacedAnims(Unit unit);
}
