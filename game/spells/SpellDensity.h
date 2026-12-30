#pragma once

#include <cstdint>
#include <span>
#include "game/entities/objects/WGUID.h"

struct DensityFilter;
struct SpellVisualMissileRow;

/**
 * How much is seen of the spells of the other players of the group or raid: spellVisualDensityFilterSetting. A kit and a missile of the newer
 * tables say themselves what becomes of them at each choice. One's own spells, and those of pets, creatures and any other player, never change;
 * nor do the visuals of the 3.3.5 tables, which say nothing of it.
 *
 * Who counts is the caster: the one who gave an aura or left an area, not the unit that shows it. The group knows its members by their GUID,
 * in sight or not.
 *
 * It is asked once, when a kit or a missile starts. What it answered then goes with what was started: the setting and the group may be others
 * by the time it ends.
 *
 * Two of the four ways a row may name are known by what they are given to alone: 1, less visible, and 2, left out. How much less is the choice of
 * the player, spellVisualDensityFilterAlpha.
 */
namespace SpellDensity {

/// The values of spellVisualDensityFilterSetting. 3 has no filter of its own in the tables: it is as 2.
enum Setting : int32_t {
    SETTING_ESSENTIAL = 1,
    SETTING_REDUCED = 2,
    SETTING_EVERYTHING = 4, ///< nothing is looked at
};

/// What plays for a kit or for a missile.
struct Played {
    uint32_t rowId = 0; ///< the row itself, or the one in its place
    float seen = 1.0f;  ///< how much of it, 0: it is left out

    bool IsLeftOut() const { return this->seen <= 0.0f; }
};

/// What a row says, by one of the settings.
///
/// @param isOther  the row the filter names is there
/// @param faint    how much is seen of what is less visible
Played Decide(uint32_t rowId, const DensityFilter& filter, bool isOther, float faint);

/// Whether this is another player of the group or raid of `oneself`.
bool IsOfGroup(WOWGUID guid, WOWGUID oneself);

/// Whether no spell is looked at.
bool IsEverything();

/// @param caster  whose spell it is; an area stands for who left it
Played OfKit(uint32_t kitId, WOWGUID caster);
Played OfMissile(const SpellVisualMissileRow& missile, WOWGUID caster);

/// What plays for the kit of an aura. A unit shows it once for all who gave it that aura: it is whole as soon as one of them is not another
/// of the group, whoever came first.
///
/// @param played  the answer for the one whose aura starts
/// @param givers  all who gave the unit an aura of this spell
Played Shared(uint32_t kitId, const Played& played, std::span<const WOWGUID> givers, WOWGUID oneself);

/// Makes the settings.
void Register();

} // namespace SpellDensity
