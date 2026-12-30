#pragma once

#include <cstdint>
#include <string>
#include "game/extensions/ext_tables.h"

class SpellRec;

/** The spells an extension gives whole ("rows"): checked, copied, then put in the table of the spells. Main thread. */
namespace GivenSpells {
    /** Copies the spells that can be taken and says how many they are. Each of the others gets a line in the log. */
    uint32_t Take(const ext_spell* spells, uint32_t count);
    /** The same for one alone: why it is refused, without a line in the log; empty when it was taken. */
    std::string TakeOne(const ext_spell& spell);

    /** The table of the spells answers with all that were taken from here on. */
    void Place();

    /** The row of a spell, all it points to being kept until the client closes. Why it is refused; empty when it is in `row`. */
    std::string Read(const ext_spell& spell, SpellRec& row);

    /** A spell the client uses, given or not, as the header of the extensions has it; made at the first question, kept until the client closes. */
    const ext_spell* Describe(const SpellRec& spell);
}
