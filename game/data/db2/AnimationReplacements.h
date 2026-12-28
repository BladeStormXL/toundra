#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

/**
 * The sets of animations played in place of others (AnimReplacementSet and AnimReplacement), as the units ask for them.
 *
 * A set says for some animations which one is played in their place: another way to stand, to walk, to run. A pair that
 * asks something of the unit is left out, since what it asks is not known; the console says how many are. Without the
 * files there is no set, and nothing is replaced.
 */
namespace AnimationReplacements {

/// Makes the lists the questions below read, from the rows. After the tables are read.
void Load();

/// Whether the data has the set.
bool Has(uint32_t setId);

/// Puts the sets of a unit in the order they are followed, the lowest place first, and takes out what is there twice and
/// what the data does not have. Two sets of one place go by their ids.
void Sort(std::vector<uint32_t>& sets);

/**
 * The animation played in place of this one: each set in its turn is given what the one before gave, once. A set is not
 * asked again about what it gave itself, so one that puts two animations in each other's place has no circle.
 */
uint32_t Of(std::span<const uint32_t> sets, uint32_t anim);

/// How many pairs are left out for what they ask of the unit.
uint32_t LeftOut();

} // namespace AnimationReplacements
