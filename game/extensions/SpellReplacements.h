#pragma once

// Inner header of the tables: the rule by which an aura puts a spell in the place of another.

#include <cstdint>
#include <optional>
#include <span>
#include "game/data/records/SpellRec.h"

namespace ExtensionTables {
    // The two kinds of auras that replace a spell of the action bars, past the last kind the stock data uses. The new spell
    // of the second one has no cast time, which the server alone applies.
    constexpr int32_t AURA_REPLACE_ACTION_SPELLS = 332;
    constexpr int32_t AURA_REPLACE_ACTION_SPELLS_INSTANT = 333;

    // What one effect of such an aura says.
    struct SpellReplacement {
        int32_t newSpell;
        int32_t replaced;    // 0: every spell of the family that the class mask names
        int32_t family;      // of the spell of the aura; 0: the class mask names none
        int32_t mask[NUM_SPELL_CLASSES_MASK];

        bool operator==(const SpellReplacement&) const = default;
        bool Replaces(const SpellRec& spell) const;
    };

    // What an effect of the spell of an aura says; nothing for an effect of another kind, a new spell the data does not have
    // and a passive one.
    std::optional<SpellReplacement> ReplacementOf(const SpellRec& aura, int32_t effect);

    // The spell that takes the place of `spell`, or `spell`. The first of the list that replaces it counts, and what replaces
    // the new one is looked for in turn. It never comes back to a spell it passed: a loop ends, and two auras that swap two
    // spells do swap them.
    int32_t FollowReplacements(std::span<const SpellReplacement> replacements, int32_t spell);
}
