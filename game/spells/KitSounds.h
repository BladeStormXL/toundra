#pragma once

#include <cstdint>

class Unit;

/** What the sounds of a kit of a newer visual are beside a number of the table of sounds. */
namespace KitSounds {

/**
 * The milliseconds a newer sound waits each time it plays, drawn evenly between the two its row says; 0 for every other sound.
 * What a waiting sound belongs to may end before: it is then never heard.
 */
uint32_t DrawDelay(uint32_t sound);

/**
 * Whether the client has the sound of a kind a kit names (SpellVisualKitEffectRow::TYPE_UNIT_SOUND). The kinds are counted from 1:
 * what is heard of a blow, a wound, a jump, the four attacks of its own a creature may have. The later ones, a charge and a war cry among
 * them, have no column in the table of the sounds of a creature.
 */
bool Plays(uint32_t kind);

/// Plays the sound the unit has for this kind, if it has one. @return whether the client knows the kind, and there is a unit
bool Play(Unit unit, uint32_t kind);

} // namespace KitSounds
