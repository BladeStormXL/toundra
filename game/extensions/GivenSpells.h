#pragma once

#include <cstdint>
#include "game/extensions/ext_tables.h"

/** The spells an extension gives whole ("rows"): checked, copied, then put in the table of the spells. Main thread. */
namespace GivenSpells {
    /** Copies the spells that can be taken and says how many they are. Each of the others gets a line in the log. */
    uint32_t Take(const ext_spell* spells, uint32_t count);

    /** The table of the spells answers with all that were taken from here on. */
    void Place();
}
