#pragma once

#include <algorithm>
#include <cstdint>
#include <span>

/** Spells the client was asked to show before it could read them, and that are in the table of the spells now. */
namespace ArrivedSpells {
    /** Makes again what was shown without them: the auras of the units, the spells of the player and of the pet, the buttons and the tooltip. */
    void Show(std::span<const int32_t> spells);

    /** They do not exist after all: nothing waits for them any more, and the buttons that did are empty, as those of any number without a spell. */
    void Forget(std::span<const int32_t> spells);

    inline bool Has(std::span<const int32_t> spells, int32_t spell) {
        return std::ranges::find(spells, spell) != spells.end();
    }
}
