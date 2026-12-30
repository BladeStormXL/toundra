#pragma once

#include <cstdint>
#include <vector>
#include "game/entities/effects/NewerVisualsBox.h"
#include "game/entities/units/UnitAnimation.h"
#include "game/spells/AnimKits.h"

/**
 * The kits of animations a cast, a channel or an aura of a newer visual plays on a unit, whose segments follow one another.
 *
 * A chain goes on in time, whatever the unit does meanwhile: it only says which animation is asked now, and the unit chooses
 * between that one and what it does else (Units::ChooseAnimation), as it does for one animation. So a unit that runs, rides,
 * swings or has changed its model misses segments and shows the one of the moment when it can again.
 *
 *  - A segment with an end in time ends at it, played or not. Its time counts from the end of the one before and not from the
 *    frame that saw it: the lengths of a chain add up.
 *  - A segment that ends with its animation ends with it, or when something took its place. For a cast or a channel, one that
 *    could not start yet waits; for an aura it is passed over. A pose lasts as long as its animation would, and so does the
 *    stand, for which nothing is asked: the unit does what it does else.
 *  - The chain rests on the segment that lasts as long as the kit, loops to itself or has an end that is not known. It is then
 *    dropped, and the rows alone say what is held (AnimKits::Path): nothing runs for an aura that lasts for hours.
 *  - A chain whose last segment loops to an earlier one goes round for as long as it is asked. A round that takes no time stops
 *    on its last segment.
 *  - A chain that ends with neither leaves the unit to itself.
 *
 * A kit that is played once, for the shot of a cast or for an impact, goes through its segments the same way, and each takes the
 * place of what the unit does as a single animation does. A blow and a stance let a swing of the unit end first, and the
 * rest of the kit waits with it. One that could not start, or that the model does not have, is passed over. The last is played
 * to its end, also where it would rest or go round: nothing says for how long, and what would close the kit after it is not
 * played. Who strikes, casts, dies or does anything else than stand and go in the middle of it leaves the rest of the kit.
 *
 * The time is that of the frame (FrameTime): all that happens in one frame happens at once.
 *
 * Each function works on the chains of the box of the unit (RunningNewerVisuals), which NewerVisuals.cpp keeps.
 */
namespace UnitAnimKits {

using Chain = RunningNewerVisuals::Chain;
using Chains = std::vector<Chain>;

/** The animation of a segment, as a unit plays it. */
AskedAnim AskedOf(const AnimKitSegmentRow& segment);
/** Whether the data says which bones the segment moves. */
bool HasBones(const AnimKitSegmentRow& segment);

/** The chain that runs for this spell; null when none does. */
Chain* Find(Chains& chains, Chain::Of of, uint32_t spellId);
/** What the chain asks now; nothing while the next segment waits for its start. */
AskedAnim Now(const Chain& chain);

/**
 * Starts the kit on the unit.
 *
 * @param opens  false: it began before the unit was seen. A chain that rests or ends is taken to have done so, and one that goes
 *               round starts where it goes back to.
 * @param keeps  Chain::keeps
 */
void Begin(Unit unit, Chains& chains, Chain::Of of, uint32_t spellId, uint32_t kitId, bool opens, bool keeps);
/** The unit leaves what a chain or a row that is over had it in, unless another chain asks for it. */
void Leave(Unit unit, const Chains& chains, uint32_t anim);
/** An animation of the unit reached its end. */
void Ended(Unit unit, Chains& chains, uint32_t sequenceId);
/** Once a frame. */
void Update(Unit unit, Chains& chains);
/**
 * What held the unit is over: plays once the segment that closes its kit, when the unit was in the one it closes.
 *
 * @return  false when it does not play
 */
bool Close(Unit unit, const AskedAnim& held, const AskedAnim& closing);

} // namespace UnitAnimKits
