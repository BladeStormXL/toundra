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
    static constexpr Formats::TableFiles FILES = { .newer = "SpellMissileMotion" };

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
            { "ID", offsetof(MissileMotionRow, id), 1, U32 },
            { "Name", offsetof(MissileMotionRow, name), 1, Text },
            { "ScriptBody", offsetof(MissileMotionRow, script), 1, Text },
            { "Flags", offsetof(MissileMotionRow, flags), 1, U32 },
            { "MissileCount", offsetof(MissileMotionRow, missileCount), 1, U32 },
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
 * Not read: ClutterLevel, DecayTimeAfterImpact, how long it stays in its target, in milliseconds (0: 5000), and one of no known
 * meaning.
 */
struct SpellVisualMissileRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisualMissile", .with = "SpellVisual", .neededBy = "SpellVisual" };

    /// The first means what it means for a 3.3.5 missile (SPELL_VISUAL_FOLLOW_GROUND_FLAGS).
    enum Flags : uint32_t {
        FLAG_FOLLOWS_GROUND = 0x1, ///< without it the three values of the ground count for nothing
        FLAG_COMES_BACK = 0x4000,  ///< it flies from the target to the caster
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
    /// PositionerRow rows in place of the two attachments, 0: none. All the rows with the first have no attachment, and all those with
    /// the second name 34, as if nobody had said another.
    uint32_t castPositionerId = 0;
    uint32_t impactPositionerId = 0;
    /// A missile that follows the ground: how high, how fast it drops, how it comes near, in thousandths.
    int32_t followGroundHeight = 0;
    int32_t followGroundDropSpeed = 0;
    uint32_t followGroundApproach = 0;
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
            { "ID", offsetof(SpellVisualMissileRow, id), 1, U32 },
            { "SpellVisualMissileSetID", offsetof(SpellVisualMissileRow, setId), 1, U32 },
            { "CastOffset", offsetof(SpellVisualMissileRow, castOffset), 3, F32 },
            { "ImpactOffset", offsetof(SpellVisualMissileRow, impactOffset), 3, F32 },
            { "SpellVisualEffectNameID", offsetof(SpellVisualMissileRow, effectNameId), 1, U32 },
            { "SoundEntriesID", offsetof(SpellVisualMissileRow, soundId), 1, U32 },
            { "Attachment", offsetof(SpellVisualMissileRow, attachment), 1, I32 },
            { "DestinationAttachment", offsetof(SpellVisualMissileRow, destinationAttachment), 1, I32 },
            { "CastPositionerID", offsetof(SpellVisualMissileRow, castPositionerId), 1, U32 },
            { "ImpactPositionerID", offsetof(SpellVisualMissileRow, impactPositionerId), 1, U32 },
            { "FollowGroundHeight", offsetof(SpellVisualMissileRow, followGroundHeight), 1, I32 },
            { "FollowGroundDropSpeed", offsetof(SpellVisualMissileRow, followGroundDropSpeed), 1, I32 },
            { "FollowGroundApproach", offsetof(SpellVisualMissileRow, followGroundApproach), 1, U32 },
            { "Flags", offsetof(SpellVisualMissileRow, flags), 1, U32 },
            { "SpellMissileMotionID", offsetof(SpellVisualMissileRow, missileMotionId), 1, U32 },
            { "AnimKitID", offsetof(SpellVisualMissileRow, animKitId), 1, U32 },
            { "MinimumSpellVisualDensityFilterType", offsetof(SpellVisualMissileRow, minimumFilter) + offsetof(DensityFilter, type), 1, U32 },
            { "MinimumSpellVisualDensityFilterParam", offsetof(SpellVisualMissileRow, minimumFilter) + offsetof(DensityFilter, param), 1, U32 },
            { "ReducedSpellVisualDensityFilterType", offsetof(SpellVisualMissileRow, reducedFilter) + offsetof(DensityFilter, type), 1, U32 },
            { "ReducedSpellVisualDensityFilterParam", offsetof(SpellVisualMissileRow, reducedFilter) + offsetof(DensityFilter, param), 1, U32 },
        };
        return COLUMNS;
    }
};
