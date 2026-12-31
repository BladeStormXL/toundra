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
    static constexpr Formats::TableFiles FILES = { .newer = "AnimReplacementSet" };

    uint32_t id = 0;
    /// Its place among the sets of one unit. 128 in 709 of the 923 rows at hand, 255 at most.
    uint32_t order = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(AnimReplacementSetRow, id), 1, U32 },
            { "ExecOrder", offsetof(AnimReplacementSetRow, order), 1, U32 },
        };
        return COLUMNS;
    }
};

/** One animation of a set, and the one played in its place. */
struct AnimReplacementRow {
    static constexpr Formats::TableFiles FILES = { .newer = "AnimReplacement", .with = "AnimReplacementSet", .neededBy = "AnimReplacementSet" };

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
            { "ID", offsetof(AnimReplacementRow, id), 1, U32 },
            { "ParentAnimReplacementSetID", offsetof(AnimReplacementRow, setId), 1, U32 },
            { "SrcAnimID", offsetof(AnimReplacementRow, sourceId), 1, U32 },
            { "DstAnimID", offsetof(AnimReplacementRow, playedId), 1, U32 },
            { "ConditionalFlags", offsetof(AnimReplacementRow, conditions), 1, U32 },
        };
        return COLUMNS;
    }
};
