#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "game/data/records/SpellCastTimesRec.h"
#include "game/data/records/SpellDurationRec.h"
#include "game/data/records/SpellRadiusRec.h"
#include "game/data/records/SpellRangeRec.h"
#include "game/data/records/SpellRec.h"
#include "game/spells/SpellEnums.h"

/**
 * What a spell that was given whole says by value, where one of the 3.3.5 file has the number of a row, and what it may have more
 * of. The functions of SpellRec answer from here. Without a value the spell has none, as one whose number is that of no row.
 */
struct SpellValues {
    std::vector<SpellEffect> effects; ///< by their places, up to the last one it has
    std::vector<std::optional<SpellRadiusRec>> radii; ///< one for each of the effects
    std::vector<SpellCost> costs;     ///< in the order they are looked at; one at least, the first of which is in the record too
    std::vector<SpellVisualChoice> visuals; ///< the highest priority first
    std::optional<SpellCastTimesRec> castTime;
    std::optional<SpellDurationRec> duration;
    std::optional<SpellRangeRec> range;
    const char* descriptionVariables = ""; ///< empty: the text is that of the row of the record
    // The numbers of files in digits; empty: the icons are those of the numbers in the record.
    std::string icon;
    std::string activeIcon;
};
