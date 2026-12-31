#pragma once

#include "game/entities/objects/WGUID.h"

class SpellRec;
struct SpellVisualRow;

/**
 * Which newer visual a cast or an aura shows, of a spell that chooses from several (SpellRec::VisualChoices). Of those in the newer
 * table whose conditions all hold, the ones of the highest priority are left, and a lot by their weights takes one. When none is left it is the
 * one the spell names by itself (NewerVisuals::Of).
 *
 * A choice is kept, so that what ends a cast or an aura finds the rows that started it: that of a cast until the caster starts the
 * same spell again, that of an aura until it ends. An aura takes the one of the cast it came with, when its caster is known to have cast.
 * All go with the unit they are of. A spell without a list has nothing to keep.
 *
 * Main thread.
 */
namespace ChosenVisuals {

/** A cast starts: a new choice. */
const SpellVisualRow* StartCast(WOWGUID caster, const SpellRec& spell);
/** A cast went: the choice of its start, or a new one when its start was not seen. */
const SpellVisualRow* Go(WOWGUID caster, const SpellRec& spell);
/** A cast failed: the next that goes without a start chooses anew. */
void Failed(WOWGUID caster, const SpellRec& spell);
/** The choice of the last cast, made now when there is none. */
const SpellVisualRow* OfCast(WOWGUID caster, const SpellRec& spell);
/** The choice of an aura of this caster on `bearer`, or of an area of this caster that is the `bearer`, made now when there is none. */
const SpellVisualRow* OfAura(WOWGUID bearer, const SpellRec& spell, WOWGUID caster);
/** The bearer has no other aura of this spell and caster. */
void EndAura(WOWGUID bearer, const SpellRec& spell, WOWGUID caster);
/** The object leaves the sight of the player. */
void Gone(WOWGUID object);

} // namespace ChosenVisuals
