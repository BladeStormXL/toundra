#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/formats/tables/Table.h"

/**
 * The rows of the tables of animations, of kits of animations and of emotes, each filled from the 3.3.5 file (.dbc) or
 * from the newer one (.db2), from its own fields. A row is as its file has it: a member its file has no column for keeps the value written
 * below, and nothing of a row of the other file is put into it. Animations.h says which row an id means and how the
 * game reads these rows.
 */

/** An animation: what is played in its place by a model that lacks it, and what the game does with it. */
struct AnimationRow {
    static constexpr Formats::TableLayout LAYOUT = { "AnimationData", 0xBBF66A3C };
    static constexpr Formats::StockLayout STOCK = { 8, 0 };

    /// The flags of a 3.3.5 row the client reads, in three words. The words have others, which nothing here reads.
    enum StockWeaponFlags : uint32_t {
        STOCK_WEAPONS_AWAY_AT_ONCE = 0x4,
        STOCK_WEAPONS_AWAY = 0x10,
        STOCK_WEAPONS_DRAWN = 0x20,
    };

    enum StockBodyFlags : uint32_t {
        STOCK_STOPS_MOVEMENT = 0x80,
    };

    enum StockFallbackFlags : uint32_t {
        STOCK_FALLBACK_BACKWARDS = 0x10,
        STOCK_FALLBACK_HOLDS_END = 0x20,
    };

    /**
     * The flags of a newer row, in its first word. Each was found by comparing the rows of the ids both files have
     * (131 in the data at hand), and has one number for each side: the rows where both files say it, those where the
     * 3.3.5 file alone says it, those where the newer file alone does. The first five say what a flag of the 3.3.5 row
     * says. The others say what the 3.3.5 client knows by a list of behaviours written in its code.
     *
     * What the comparison does not show is not named and not read: that an animation stops the movement of its unit
     * (one row of both files has it), the bits 0, 1 and 6, which are the first, second and seventh of the third word of
     * a 3.3.5 row and which nothing reads there either, and the bits 2, 9, 13, 15, 25, 27, 30 and 31. Bit 29 is on every
     * animation of a spell, cast, channelled or held ready, and does not tell which.
     */
    enum Flags : uint32_t {
        WEAPONS_AWAY_AT_ONCE = 1u << 3,   ///< 20, 1, 0
        FALLBACK_BACKWARDS = 1u << 4,     ///< 6, 0, 0
        FALLBACK_HOLDS_END = 1u << 5,     ///< 8, 0, 0
        WEAPONS_AWAY = 1u << 11,          ///< 25, 3, 0
        WEAPONS_DRAWN = 1u << 12,         ///< 14, 0, 1
        /// A stance held ready: with a weapon, with a spell, stunned, knocked down. Read to leave the stance out of the
        /// animations of a bow, of a rifle and of a thrown weapon, whose flags are on it too.
        READY = 1u << 7,
        UPPER_BODY = 1u << 16,            ///< 77, 0, 0
        BOW = 1u << 17,                   ///< 3, 0, 0 without the stance
        RIFLE = 1u << 18,                 ///< 3, 0, 0 without the stance
        DEAD_OR_DYING = 1u << 20,         ///< 4, 0, 0
        MELEE_ATTACK = 1u << 21,          ///< 18, 0, 0
        WEAPON_SPECIAL = 1u << 22,        ///< 3, 0, 0
        WOUND = 1u << 23,                 ///< 6, 0, 0
        UNARMED = 1u << 24,               ///< 6, 0, 0
        THROWN = 1u << 26,                ///< 4, 0, 0 without the stance; the bit 19 is on the same rows
    };

    uint32_t id = 0;
    /// Its name, in a 3.3.5 file; empty in a newer one.
    const char* name = "";
    /// The animation played in its place by a model that lacks it: an AnimationData row. The row itself: none.
    uint32_t fallback = 0;
    /// What the animation is, for the game: the id of the one it is a form of, or its own.
    int32_t behaviorId = 0;
    /// ANIMATION_TIER: the form of the behaviour for a unit on the ground, in water, in the air.
    int32_t behaviorTier = 0;
    /// The three words of a 3.3.5 row.
    uint32_t stockWeaponFlags = 0;
    uint32_t stockBodyFlags = 0;
    uint32_t stockFallbackFlags = 0;
    /// The two words of a newer row. The second is 1 on two rows of the data and is not read.
    uint32_t flags[2] = {};

    static std::span<const Formats::RowColumn> Columns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(AnimationRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(AnimationRow, fallback), 0, 1, U32, 16 },
            { offsetof(AnimationRow, behaviorTier), 1, 1, I32, 8 },
            { offsetof(AnimationRow, behaviorId), 2, 1, I32, 16 },
            { offsetof(AnimationRow, flags), 3, 2, U32 },
        };
        return COLUMNS;
    }

    static std::span<const Formats::RowColumn> StockColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(AnimationRow, id), 0, 1, U32 },
            { offsetof(AnimationRow, name), 1, 1, Text },
            { offsetof(AnimationRow, stockWeaponFlags), 2, 1, U32 },
            { offsetof(AnimationRow, stockBodyFlags), 3, 1, U32 },
            { offsetof(AnimationRow, stockFallbackFlags), 4, 1, U32 },
            { offsetof(AnimationRow, fallback), 5, 1, U32 },
            { offsetof(AnimationRow, behaviorId), 6, 1, I32 },
            { offsetof(AnimationRow, behaviorTier), 7, 1, I32 },
        };
        return COLUMNS;
    }
};

/**
 * A segment of a kit of animations: one animation of a unit, and when it starts and ends. A kit is its segments, in the
 * order of orderIndex, and has no row of its own here. There is a newer file alone. The bones a segment moves are said by
 * the rows of its configuration (AnimKitBonesRow).
 */
struct AnimKitSegmentRow {
    static constexpr Formats::TableLayout LAYOUT = { "AnimKitSegment", 0xA6C970CA };

    static constexpr uint32_t NO_SEGMENT = 255;
    /// What starts it: the kit does or, after it, startConditionDelay.
    static constexpr uint32_t START_WITH_KIT = 0;
    /// What starts it: the end of the segment of the kit whose place is startConditionParam.
    static constexpr uint32_t START_AFTER_SEGMENT = 2;
    /// What ends it: the end of its animation, after endConditionParam plays when it is more than one.
    static constexpr uint32_t END_WITH_ANIMATION = 0;
    /// What ends it: the end of the kit. What starts after such a segment is how the kit ends.
    static constexpr uint32_t END_WITH_KIT = 1;
    /// What ends it: endConditionDelay after the start of the kit, after its own start, after the start of the segment whose
    /// place is endConditionParam, which is itself in the data at hand.
    static constexpr uint32_t END_AFTER_KIT_START = 2;
    static constexpr uint32_t END_AFTER_ITS_START = 3;
    static constexpr uint32_t END_AFTER_START_OF = 4;
    /// A flag: a model that lacks the animation plays nothing of the kit.
    static constexpr uint32_t NO_KIT_WITHOUT_ITS_ANIMATION = 0x10;

    uint32_t id = 0;
    /// The kit it belongs to.
    uint32_t kitId = 0;
    uint32_t orderIndex = 0;
    /// An AnimationData row.
    int32_t animId = 0;
    /// The place in the animation where it starts, in milliseconds, forwards, backwards or still: in the data at hand the blow
    /// of a cast starts where its windup stops, whose speed times its length is that place.
    uint32_t startTime = 0;
    /// The AnimKitBonesRow rows that name it.
    uint32_t configId = 0;
    /// What starts it, with a parameter and a delay, and what ends it. In the data at hand a start of 2 names in its
    /// parameter a segment of the same kit that comes before, in every row that has it, and an end of 0 is the one of a
    /// death before the dead body, of the start of a loop before the loop. Those of 2, 3 and 4 come with a delay: where the
    /// next segment goes on with the same animation, it starts at the place the first one reached after that delay. A unit
    /// reads the start of 2 and the end of 0 alone, the model of an effect all of them.
    uint32_t startCondition = 0;
    uint32_t startConditionParam = 0;
    uint32_t startConditionDelay = 0;
    uint32_t endCondition = 0;
    uint32_t endConditionParam = 0;
    uint32_t endConditionDelay = 0;
    /// Below 0: backwards. 0: held at startTime, a pose.
    float speed = 1.0f;
    uint32_t flags = 0;
    uint32_t forcedVariation = 0;
    uint32_t overrideFlags = 0;
    /// The segment to go on with when this one ends; NO_SEGMENT: none. In the data at hand 200 of the 268 kits whose last
    /// segment ends with its animation have none: hits, blows, throws, falls, what is done once. The last segment of 65
    /// others goes on with itself: stances, a stun, dances, a body that lies, a loop of kneeling.
    uint32_t loopToSegment = NO_SEGMENT;
    uint32_t blendInMs = 0;
    uint32_t blendOutMs = 0;
    /// The last field of the file, 1 in every row at hand: no meaning known.
    float later18 = 1.0f;

    static std::span<const Formats::RowColumn> Columns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(AnimKitSegmentRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(AnimKitSegmentRow, kitId), 0, 1, U32, 16 },
            { offsetof(AnimKitSegmentRow, orderIndex), 1, 1, U32, 8 },
            { offsetof(AnimKitSegmentRow, animId), 2, 1, I32, 16 },
            { offsetof(AnimKitSegmentRow, startTime), 3, 1, U32 },
            { offsetof(AnimKitSegmentRow, configId), 4, 1, U32, 16 },
            { offsetof(AnimKitSegmentRow, startCondition), 5, 1, U32, 8 },
            { offsetof(AnimKitSegmentRow, startConditionParam), 6, 1, U32, 8 },
            { offsetof(AnimKitSegmentRow, startConditionDelay), 7, 1, U32 },
            { offsetof(AnimKitSegmentRow, endCondition), 8, 1, U32, 8 },
            { offsetof(AnimKitSegmentRow, endConditionParam), 9, 1, U32 },
            { offsetof(AnimKitSegmentRow, endConditionDelay), 10, 1, U32 },
            { offsetof(AnimKitSegmentRow, speed), 11, 1, F32 },
            { offsetof(AnimKitSegmentRow, flags), 12, 1, U32 },
            { offsetof(AnimKitSegmentRow, forcedVariation), 13, 1, U32, 8 },
            { offsetof(AnimKitSegmentRow, overrideFlags), 14, 1, U32 },
            { offsetof(AnimKitSegmentRow, loopToSegment), 15, 1, U32, 8 },
            { offsetof(AnimKitSegmentRow, blendInMs), 16, 1, U32, 16 },
            { offsetof(AnimKitSegmentRow, blendOutMs), 17, 1, U32, 16 },
            { offsetof(AnimKitSegmentRow, later18), 18, 1, F32 },
        };
        return COLUMNS;
    }
};

/**
 * A set of bones a segment of a kit of animations moves: one row for each set of a configuration (AnimKitSegmentRow). There
 * is a newer file alone.
 */
struct AnimKitBonesRow {
    static constexpr Formats::TableLayout LAYOUT = { "AnimKitConfigBoneSet", 0x482E3ED3 };

    /// The sets, which a table of their own names and gives a key bone: "Full Body", on no key bone, then "Upper Body", on
    /// the lower spine; 2 to 29 are smaller, the shoulders, the head, the arms, the hands, down to the eyelids.
    static constexpr uint32_t FULL_BODY = 0;

    uint32_t id = 0;
    /// The configuration it belongs to.
    uint32_t configId = 0;
    uint32_t boneSet = FULL_BODY;
    /// What the set wins over: the row of a table the client does not read.
    uint32_t priorityId = 0;

    static std::span<const Formats::RowColumn> Columns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(AnimKitBonesRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(AnimKitBonesRow, configId), Formats::COLUMN_PARENT, 1, U32 },
            { offsetof(AnimKitBonesRow, boneSet), 0, 1, U32 },
            { offsetof(AnimKitBonesRow, priorityId), 1, 1, U32 },
        };
        return COLUMNS;
    }
};

/**
 * An emote: an animation a unit plays once or holds, with its sound and what is shown with it. The two files give the
 * flags, the procedure and its number the same meaning (EMOTE_FLAGS, EMOTESPECPROCS): on the 175 rows both have, a flag
 * the client reads is where the 3.3.5 file has it, or is gone.
 */
struct EmoteRow {
    static constexpr Formats::TableLayout LAYOUT = { "Emotes", 0x0A598B68 };
    static constexpr Formats::StockLayout STOCK = { 7, 0 };

    uint32_t id = 0;
    const char* slashCommand = "";
    /// An AnimationData row; -1 in a newer file: none.
    int32_t animId = 0;
    uint32_t flags = 0;
    int32_t specProc = 0;
    int32_t specProcParam = 0;
    /// The sound, in a 3.3.5 file: a row of its table of sounds.
    int32_t soundId = 0;
    /// The sound as a newer file names it: a row of its own table of sounds, which keeps the ids of the rows the 3.3.5
    /// table has. 0 in a 3.3.5 file.
    uint32_t newerSoundId = 0;
    /// What is shown on the unit for as long as the emote lasts: a SpellVisualKit row of the newer file. 0: nothing, as
    /// in every 3.3.5 row.
    uint32_t visualKitId = 0;
    /// Which classes and which races the emote is for, a bit for each. The client does not hold an emote back for them:
    /// the server names the emote to play. In the data at hand the first is -1, every class, in every row, and the
    /// second is 0 on emotes made for creatures.
    int32_t classMask = -1;
    uint32_t raceMasks[2] = { 0xFFFFFFFF, 0xFFFFFFFF };

    static std::span<const Formats::RowColumn> Columns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(EmoteRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(EmoteRow, slashCommand), 0, 1, Text },
            { offsetof(EmoteRow, animId), 1, 1, I32 },
            { offsetof(EmoteRow, flags), 2, 1, U32 },
            { offsetof(EmoteRow, specProc), 3, 1, I32 },
            { offsetof(EmoteRow, specProcParam), 4, 1, I32 },
            { offsetof(EmoteRow, newerSoundId), 5, 1, U32 },
            { offsetof(EmoteRow, visualKitId), 6, 1, U32 },
            { offsetof(EmoteRow, classMask), 7, 1, I32 },
            { offsetof(EmoteRow, raceMasks), 8, 2, U32 },
        };
        return COLUMNS;
    }

    static std::span<const Formats::RowColumn> StockColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(EmoteRow, id), 0, 1, U32 },
            { offsetof(EmoteRow, slashCommand), 1, 1, Text },
            { offsetof(EmoteRow, animId), 2, 1, I32 },
            { offsetof(EmoteRow, flags), 3, 1, U32 },
            { offsetof(EmoteRow, specProc), 4, 1, I32 },
            { offsetof(EmoteRow, specProcParam), 5, 1, I32 },
            { offsetof(EmoteRow, soundId), 6, 1, I32 },
        };
        return COLUMNS;
    }
};
