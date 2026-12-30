#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/formats/tables/NewerRows.h"

/**
 * The path of a missile, as the text of a script that is run each frame: MissileMotions.h. A newer missile and a 3.3.5
 * one name it by the same number, and most of the rows the 3.3.5 file has are in the newer file as they were.
 */
struct MissileMotionRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellMissileMotion", .layout = 0x0200AB02 };

    uint32_t id = 0;
    const char* name = "";
    const char* script = "";
    /// 0 in every row of the data at hand, as in every row of the 3.3.5 file.
    uint32_t flags = 0;
    /// How many missiles fly at once; 0: one.
    uint32_t missileCount = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(MissileMotionRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(MissileMotionRow, name), 0, 1, Text },
            { offsetof(MissileMotionRow, script), 1, 1, Text },
            { offsetof(MissileMotionRow, flags), 2, 1, U32 },
            { offsetof(MissileMotionRow, missileCount), 3, 1, U32 },
        };
        return COLUMNS;
    }
};

/// What becomes of a kit or of a missile when the player asks for fewer effects of the others: SpellDensity.h.
struct DensityFilter {
    enum Type : uint32_t {
        TYPE_NONE = 0,         ///< nothing changes
        TYPE_LESS_VISIBLE = 1,
        TYPE_LEFT_OUT = 2,
        TYPE_OTHER_ROW = 3,    ///< the kit or the missile `param` plays in its place
    };

    uint32_t type = 0; ///< one that is not known counts as none
    uint32_t param = 0;
};

/**
 * One missile of a set: its model, where it leaves and lands, how it flies.
 *
 * Not read: 7 and 8 the positioners of its start and its end, 15 a level of clutter, 16 how long it stays in its target, in milliseconds
 * (0: 5000), 17, of no known meaning.
 */
struct SpellVisualMissileRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisualMissile", .layout = 0xEC765EB2, .with = "SpellVisual" };

    /// Bits of `flags` that mean what they mean for a 3.3.5 missile (SPELL_VISUAL_FOLLOW_GROUND_FLAGS).
    enum Flags : uint32_t {
        FLAG_FOLLOWS_GROUND = 0x1, ///< without it the three values of the ground count for nothing
    };

    uint32_t id = 0;
    /// The set: SpellVisualRow::missileSetId.
    uint32_t setId = 0;
    float castOffset[3] = {};
    float impactOffset[3] = {};
    /// A SpellVisualEffectName row.
    uint32_t effectNameId = 0;
    /// A row of the table of sounds.
    uint32_t soundId = 0;
    /// Attachments of the caster and of the target; -1: none.
    int32_t attachment = 0;
    int32_t destinationAttachment = 0;
    /// A missile that follows the ground: how high, how fast it drops, how it comes near, in thousandths.
    int32_t followGroundHeight = 0;
    int32_t followGroundDropSpeed = 0;
    int32_t followGroundApproach = 0;
    uint32_t flags = 0;
    /// The motion it flies by: MissileMotions.h.
    uint32_t missileMotionId = 0;
    uint32_t animKitId = 0;
    /// When the player asks for the fewest effects, and for fewer.
    DensityFilter minimumFilter;
    DensityFilter reducedFilter;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(SpellVisualMissileRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(SpellVisualMissileRow, setId), Formats::COLUMN_PARENT, 1, U32 },
            { offsetof(SpellVisualMissileRow, castOffset), 0, 3, F32 },
            { offsetof(SpellVisualMissileRow, impactOffset), 1, 3, F32 },
            { offsetof(SpellVisualMissileRow, effectNameId), 3, 1, U32 },
            { offsetof(SpellVisualMissileRow, soundId), 4, 1, U32 },
            { offsetof(SpellVisualMissileRow, attachment), 5, 1, I32, 8 },
            { offsetof(SpellVisualMissileRow, destinationAttachment), 6, 1, I32, 8 },
            { offsetof(SpellVisualMissileRow, followGroundHeight), 9, 1, I32 },
            { offsetof(SpellVisualMissileRow, followGroundDropSpeed), 10, 1, I32 },
            { offsetof(SpellVisualMissileRow, followGroundApproach), 11, 1, I32 },
            { offsetof(SpellVisualMissileRow, flags), 12, 1, U32 },
            { offsetof(SpellVisualMissileRow, missileMotionId), 13, 1, U32 },
            { offsetof(SpellVisualMissileRow, animKitId), 14, 1, U32 },
            { offsetof(SpellVisualMissileRow, minimumFilter) + offsetof(DensityFilter, type), 18, 1, U32 },
            { offsetof(SpellVisualMissileRow, minimumFilter) + offsetof(DensityFilter, param), 19, 1, U32 },
            { offsetof(SpellVisualMissileRow, reducedFilter) + offsetof(DensityFilter, type), 20, 1, U32 },
            { offsetof(SpellVisualMissileRow, reducedFilter) + offsetof(DensityFilter, param), 21, 1, U32 },
        };
        return COLUMNS;
    }
};
