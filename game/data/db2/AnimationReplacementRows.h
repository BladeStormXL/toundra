#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/formats/tables/NewerRows.h"

/**
 * The rows of the sets of animations played in place of others: a set, and the pairs of animations it is made of. There
 * are newer files alone. AnimationReplacements.h says what they mean for a unit.
 */

/** A set. The spells whose aura gives it to a unit name it (SPELL_AURA_ANIM_REPLACEMENT_SET). */
struct AnimReplacementSetRow {
    static constexpr Formats::TableFiles FILES = { .newer = "AnimReplacementSet", .layout = 0x7C047695 };

    uint32_t id = 0;
    /// Its place among the sets of one unit. 128 in 709 of the 923 rows at hand, 255 at most.
    uint32_t order = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(AnimReplacementSetRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(AnimReplacementSetRow, order), 0, 1, U32, 8 },
        };
        return COLUMNS;
    }
};

/** One animation of a set, and the one played in its place. */
struct AnimReplacementRow {
    static constexpr Formats::TableFiles FILES = { .newer = "AnimReplacement", .layout = 0x6D1FB51C };

    uint32_t id = 0;
    /// The set it belongs to.
    uint32_t setId = 0;
    /// Two AnimationData rows.
    uint32_t sourceId = 0;
    uint32_t playedId = 0;
    /// What the pair asks of the unit, a bit for each. 0 on 2630 of the 2752 rows at hand; no bit has a known meaning.
    uint32_t conditions = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(AnimReplacementRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(AnimReplacementRow, setId), Formats::COLUMN_PARENT, 1, U32 },
            { offsetof(AnimReplacementRow, sourceId), 1, 1, U32, 16 },
            { offsetof(AnimReplacementRow, playedId), 2, 1, U32, 16 },
            { offsetof(AnimReplacementRow, conditions), 3, 1, U32 },
        };
        return COLUMNS;
    }
};
