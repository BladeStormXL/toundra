#pragma once

#include <cstdint>
#include <memory>
#include "engine/core/files/FileKey.h"
#include "engine/math/C3Vector.h"
#include "game/entities/effects/NewerVisualsBox.h"

class CM2Model;
class Unit;
struct SpellVisualEffectNameRow;
struct SpellVisualMissileRow;

/** What a missile of a newer visual does beside its flight, which NewerVisuals leads. */
namespace NewerMissiles {

/**
 * The model of a missile on its caster while it casts, as a 3.3.5 visual with the same flag shows it: on the
 * attachment the missile leaves from, without the offset of its row. A missile that is a weapon shows none: its
 * caster has it in the hand already.
 *
 * @param attachment  an attachment of the model of the caster, -1: none, and nothing shows
 * @param seen        how much of it is seen, beside what its row says
 * @return            null when nothing can show; what is returned leaves the caster with the last who shares it
 */
std::shared_ptr<CM2Model> Hold(Unit caster, int32_t attachment, const SpellVisualEffectNameRow& name, FileKey file, float seen);

/**
 * Takes from the box the missile held for this row of the spell, null when there is none.
 *
 * @param from  set to where the missile is, when it is there
 */
std::shared_ptr<CM2Model> Take(RunningNewerVisuals& box, uint32_t spellId, const SpellVisualMissileRow& missile, C3Vector& from);

/** Takes a held model off its caster to fly by itself: the one returned is a reference its new owner releases. */
CM2Model* LetGo(std::shared_ptr<CM2Model>& held);

/** The cast is over. What it held goes at once when it failed, else with the first frame that finds no flight took it. */
void EndHold(RunningNewerVisuals& box, uint32_t spellId, bool failed);

/**
 * A weapon the unit wears, held or not: one it was disarmed of too. Null when it wears none.
 *
 * @param slot  VIRTUAL_MONSTER_SLOT
 * @param size  the size it has in the hand of the unit
 */
CM2Model* WornWeapon(Unit unit, uint32_t slot, float* size);

} // namespace NewerMissiles
