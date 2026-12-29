#pragma once

#include <array>
#include <optional>
#include <string>
#include "game/data/records/SpellCastTimesRec.h"
#include "game/data/records/SpellDurationRec.h"
#include "game/data/records/SpellRadiusRec.h"
#include "game/data/records/SpellRangeRec.h"
#include "game/spells/SpellEnums.h"

/**
 * What a spell that was given whole says by value, where one of the 3.3.5 file has the number of a row. The functions of SpellRec
 * answer from here. Without a value the spell has none, as one whose number is that of no row.
 */
struct SpellValues {
    std::optional<SpellCastTimesRec> castTime;
    std::optional<SpellDurationRec> duration;
    std::optional<SpellRangeRec> range;
    std::array<std::optional<SpellRadiusRec>, NUM_SPELL_EFFECTS> radii;
    // The numbers of files in digits; empty: the icons are those of the numbers in the record.
    std::string icon;
    std::string activeIcon;
};
