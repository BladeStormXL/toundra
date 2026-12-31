#pragma once

#include <cstdint>
#include <string>
#include "game/extensions/ext_tables.h"

/**
 * The spells an extension gives one at a time ("rows", set_spell_giver), each when the client first looks for its number. The table
 * of the spells asks here for a number it does not have, from any thread; the extension is only asked on the main thread.
 */
namespace AskedSpells {
    enum class Answer {
        No = 0,
        Yes = 1,
        Later = EXT_SPELL_LATER,
    };

    /** Who answers, `exists` null when `give` alone does; a null `give` takes it away. Each number that was "no" is asked for again. */
    void SetGiver(int (*exists)(int32_t id), int (*give)(int32_t id));

    /** The table of the spells is filled: from here on it asks for the others. */
    void Begin();
    bool HasBegun();

    /** The numbers other threads met, and those that were not ready, are asked for; what was shown without them is shown again. */
    void BeginFrame();

    /** From inside `give`: the spell it was asked for. Why it is refused; empty when it was taken. */
    std::string Take(const ext_spell* spell);

    Answer Exists(int32_t id);
}
