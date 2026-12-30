#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/formats/tables/NewerRows.h"
#include "game/data/db2/MissileRows.h"

/**
 * The rows of the newer tables of spell visuals (.db2), each as its file has it. They are a set of their own: a row
 * names rows of this set alone, and nothing of a row comes from a 3.3.5 file (.dbc), which the client keeps reading
 * into its own records for the visuals the newer file does not have.
 *
 * The two files do not say a visual the same way. A 3.3.5 visual names one kit for each moment of a spell and one
 * missile, and a 3.3.5 kit names one model for each of a few places of the body, one sound and one animation. A newer
 * visual is a list of events (SpellVisualEventRow), each of which starts a kit at a moment and ends it at another;
 * its missiles are the rows of a set (SpellVisualMissileRow); and a newer kit is a list of effects
 * (SpellVisualKitEffectRow), each of one type. The lists are played as lists (game/spells/NewerVisuals.h).
 *
 * These tables have hundreds of thousands of rows: a column no code reads is no member. Each type names those it leaves out, by the
 * number of their field.
 */

/**
 * A visual of spell.
 *
 * Not read: 2 the kit of the event that starts with the aura, 3 a sound of the animation, 9 the kit of the event that starts when the
 * missile leaves, 13 the delay of the number of the damage, 15 the missiles for a raid; the visuals to play in place of this one: 10 against
 * an enemy, 11 for the caster's own eyes, 14 with less blood, 16 with less movement of the camera.
 */
struct SpellVisualRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisual", .layout = 0x4B85C90F };

    /// Bits of `flags` that mean what they mean in a 3.3.5 visual.
    enum Flags : uint32_t {
        FLAG_HOLDS_MISSILE = 0x20, ///< the missile shows on the caster while he casts, and leaves from there
    };

    uint32_t id = 0;
    /// Where a missile starts and ends, from its attachment.
    float missileCastOffset[3] = {};
    float missileImpactOffset[3] = {};
    uint32_t flags = 0;
    /// The attachments where a missile leaves the caster and where it reaches the target; -1: none.
    int32_t missileAttachment = 0;
    int32_t missileDestinationAttachment = 0;
    uint32_t missileCastPositionerId = 0;
    uint32_t missileImpactPositionerId = 0;
    /// The missiles: the rows of SpellVisualMissile that have this set.
    uint32_t missileSetId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(SpellVisualRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(SpellVisualRow, missileCastOffset), 0, 3, F32 },
            { offsetof(SpellVisualRow, missileImpactOffset), 1, 3, F32 },
            { offsetof(SpellVisualRow, flags), 4, 1, U32 },
            { offsetof(SpellVisualRow, missileAttachment), 5, 1, I32 },
            { offsetof(SpellVisualRow, missileDestinationAttachment), 6, 1, I32 },
            { offsetof(SpellVisualRow, missileCastPositionerId), 7, 1, U32 },
            { offsetof(SpellVisualRow, missileImpactPositionerId), 8, 1, U32 },
            { offsetof(SpellVisualRow, missileSetId), 12, 1, U32 },
        };
        return COLUMNS;
    }
};

/**
 * A kit starts at one moment of a spell and ends at another, on the caster, the target or a place.
 *
 * Not read: 8 and 9 the stages of a spell held to grow stronger, between which the event counts; 0 and 0: always.
 */
struct SpellVisualEventRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisualEvent", .layout = 0x865F512E, .with = "SpellVisual" };

    /// The moments, for startEvent and endEvent.
    enum Event : uint32_t {
        EVENT_NONE = 0,
        EVENT_PRECAST_START = 1,
        EVENT_PRECAST_END = 2,
        EVENT_CAST = 3,
        EVENT_TRAVEL_START = 4,
        EVENT_TRAVEL_END = 5,
        EVENT_IMPACT = 6,
        EVENT_AURA_START = 7,
        EVENT_AURA_END = 8,
        EVENT_AREA_START = 9,
        EVENT_AREA_END = 10,
        EVENT_CHANNEL_START = 11,
        EVENT_CHANNEL_END = 12,
        /// As an end: the kit plays once and ends by itself.
        EVENT_ONE_SHOT = 13,
        NUM_EVENTS = 14,
    };

    /// On whom or where the kit plays.
    enum Target : int32_t {
        TARGET_NONE = 0,
        TARGET_CASTER = 1,
        TARGET_TARGET = 2,
        TARGET_AREA = 3,
        TARGET_TARGET_NOT_CASTER = 4,
        TARGET_MISSILE_DESTINATION = 5,
        NUM_TARGETS = 6,
    };

    uint32_t id = 0;
    /// The SpellVisual row it belongs to.
    uint32_t visualId = 0;
    /// How long after its moment the kit starts and ends, in milliseconds: a time between the least and the most.
    int32_t startMinOffsetMs = 0;
    int32_t startMaxOffsetMs = 0;
    int32_t endMinOffsetMs = 0;
    int32_t endMaxOffsetMs = 0;
    /// A SpellVisualKit row.
    int32_t kitId = 0;
    uint8_t startEvent = 0;
    uint8_t endEvent = 0;
    int8_t targetType = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(SpellVisualEventRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(SpellVisualEventRow, visualId), Formats::COLUMN_PARENT, 1, U32 },
            { offsetof(SpellVisualEventRow, startEvent), 0, 1, U32, 0, 1 },
            { offsetof(SpellVisualEventRow, endEvent), 1, 1, U32, 0, 1 },
            { offsetof(SpellVisualEventRow, startMinOffsetMs), 2, 1, I32 },
            { offsetof(SpellVisualEventRow, startMaxOffsetMs), 3, 1, I32 },
            { offsetof(SpellVisualEventRow, endMinOffsetMs), 4, 1, I32 },
            { offsetof(SpellVisualEventRow, endMaxOffsetMs), 5, 1, I32 },
            { offsetof(SpellVisualEventRow, targetType), 6, 1, I32, 0, 1 },
            { offsetof(SpellVisualEventRow, kitId), 7, 1, I32 },
        };
        return COLUMNS;
    }
};

/**
 * A kit: what is seen and heard at one moment of a spell. What it does is said by its SpellVisualKitEffect rows.
 *
 * Not read: 0 how much it fills the screen, 1 another kit to fall back on, 8 two words of flags, which are not those of a 3.3.5 kit.
 */
struct SpellVisualKitRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisualKit", .layout = 0xC069D9C4, .with = "SpellVisual" };

    uint32_t id = 0;
    /// The kit waits a time between the two before it plays.
    uint32_t delayMin = 0;
    uint32_t delayMax = 0;
    /// When the player asks for the fewest effects, and for fewer.
    DensityFilter minimumFilter;
    DensityFilter reducedFilter;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(SpellVisualKitRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(SpellVisualKitRow, delayMin), 2, 1, U32, 16 },
            { offsetof(SpellVisualKitRow, delayMax), 3, 1, U32, 16 },
            { offsetof(SpellVisualKitRow, minimumFilter) + offsetof(DensityFilter, type), 4, 1, U32 },
            { offsetof(SpellVisualKitRow, minimumFilter) + offsetof(DensityFilter, param), 5, 1, U32 },
            { offsetof(SpellVisualKitRow, reducedFilter) + offsetof(DensityFilter, type), 6, 1, U32 },
            { offsetof(SpellVisualKitRow, reducedFilter) + offsetof(DensityFilter, param), 7, 1, U32 },
        };
        return COLUMNS;
    }
};

/** One thing a newer kit does: a model put on the body, a sound, an animation, a procedure. */
struct SpellVisualKitEffectRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisualKitEffect", .layout = 0xE3206CA2, .with = "SpellVisual" };

    /// What `effect` names, by `effectType`.
    enum Type : uint32_t {
        TYPE_PROCEDURE = 1,     ///< a SpellProceduralEffect row
        TYPE_MODEL_ATTACH = 2,  ///< a SpellVisualKitModelAttach row
        TYPE_CAMERA = 3,        ///< a CameraEffect row (CameraEffectRows.h)
        TYPE_CAMERA_2 = 4,
        TYPE_SOUND = 5,         ///< a row of the table of sounds
        TYPE_ANIMATION = 6,     ///< a SpellVisualAnim row
        TYPE_SHADOWY = 7,       ///< a ShadowyEffect row (MaterialEffectRows.h)
        TYPE_EMISSION = 8,
        TYPE_OUTLINE = 9,
        TYPE_UNIT_SOUND = 10,   ///< a kind of sound of the unit, not a row
        TYPE_DISSOLVE = 11,     ///< a DissolveEffect row
        TYPE_EDGE_GLOW = 12,    ///< an EdgeGlowEffect row
        TYPE_BEAM = 13,
        TYPE_CLIENT_SCENE = 14,
        TYPE_CLONE = 15,
        TYPE_GRADIENT = 16,
        TYPE_BARRAGE = 17,
        TYPE_ROPE = 18,
        TYPE_SCREEN = 19,
        NUM_TYPES = 32,
    };

    uint32_t id = 0;
    /// The SpellVisualKit row it belongs to.
    uint32_t kitId = 0;
    uint32_t effectType = 0;
    uint32_t effect = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(SpellVisualKitEffectRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(SpellVisualKitEffectRow, kitId), Formats::COLUMN_PARENT, 1, U32 },
            { offsetof(SpellVisualKitEffectRow, effectType), 0, 1, U32 },
            { offsetof(SpellVisualKitEffectRow, effect), 1, 1, U32 },
        };
        return COLUMNS;
    }
};

/**
 * A model put on a kit: which one, where on the body, turned and sized how. A kit names its models by its SpellVisualKitEffect rows, and one
 * row can serve several kits.
 *
 * Not read: the parent, which is one of these kits; 17 flags, 18 the row with less detail, 20 and 21, of no known meaning.
 */
struct SpellVisualKitModelAttachRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisualKitModelAttach", .layout = 0x02CF8554, .with = "SpellVisual" };

    uint32_t id = 0;
    /// A SpellVisualEffectName row.
    uint32_t effectNameId = 0;
    float offset[3] = {};
    float yaw = 0.0f;
    float pitch = 0.0f;
    float roll = 0.0f;
    float offsetVariation[3] = {};
    float yawVariation = 0.0f;
    float pitchVariation = 0.0f;
    float rollVariation = 0.0f;
    /// The size of the model, times that of its SpellVisualEffectName row.
    float scale = 0.0f;
    float scaleVariation = 0.0f;
    uint32_t positionerId = 0;
    uint32_t animKitId = 0;
    /// Seconds before the model shows.
    float startDelay = 0.0f;
    /// Animations of the model itself; -1: none.
    int16_t startAnimId = 0;
    int16_t animId = 0;
    int16_t endAnimId = 0;
    /// The attachment of the model of the unit; -1: none, the model stands where the unit is.
    int16_t attachmentId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(SpellVisualKitModelAttachRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(SpellVisualKitModelAttachRow, offset), 0, 3, F32 },
            { offsetof(SpellVisualKitModelAttachRow, offsetVariation), 1, 3, F32 },
            { offsetof(SpellVisualKitModelAttachRow, effectNameId), 2, 1, U32 },
            { offsetof(SpellVisualKitModelAttachRow, attachmentId), 3, 1, I32, 8, 2 },
            { offsetof(SpellVisualKitModelAttachRow, positionerId), 4, 1, U32 },
            { offsetof(SpellVisualKitModelAttachRow, yaw), 5, 1, F32 },
            { offsetof(SpellVisualKitModelAttachRow, pitch), 6, 1, F32 },
            { offsetof(SpellVisualKitModelAttachRow, roll), 7, 1, F32 },
            { offsetof(SpellVisualKitModelAttachRow, yawVariation), 8, 1, F32 },
            { offsetof(SpellVisualKitModelAttachRow, pitchVariation), 9, 1, F32 },
            { offsetof(SpellVisualKitModelAttachRow, rollVariation), 10, 1, F32 },
            { offsetof(SpellVisualKitModelAttachRow, scale), 11, 1, F32 },
            { offsetof(SpellVisualKitModelAttachRow, scaleVariation), 12, 1, F32 },
            { offsetof(SpellVisualKitModelAttachRow, startAnimId), 13, 1, I32, 16, 2 },
            { offsetof(SpellVisualKitModelAttachRow, animId), 14, 1, I32, 16, 2 },
            { offsetof(SpellVisualKitModelAttachRow, endAnimId), 15, 1, I32, 16, 2 },
            { offsetof(SpellVisualKitModelAttachRow, animKitId), 16, 1, U32 },
            { offsetof(SpellVisualKitModelAttachRow, startDelay), 19, 1, F32 },
        };
        return COLUMNS;
    }
};

/**
 * The model of an effect.
 *
 * Not read: 1 the speed of a missile, 6 flags, 8 a radius, 11 the quality of its ribbons, 13 the place of the model, 14 and 15, of no
 * known meaning.
 */
struct SpellVisualEffectNameRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisualEffectName", .layout = 0x2245CEE6, .with = "SpellVisual" };

    /// What `genericId` names, by `type`.
    enum Type : uint32_t {
        TYPE_FILE = 0,    ///< nothing: the model is `modelFile`
        TYPE_ITEM = 1,    ///< an item
        TYPE_DISPLAY = 2, ///< a look of creature
        // The model of a missile, by what the caster has.
        TYPE_MAIN_HAND = 3,      ///< what it holds in its main hand
        TYPE_OFF_HAND = 4,       ///< in its other hand
        TYPE_RANGED = 5,         ///< its ranged weapon
        TYPE_AMMO = 6,           ///< the ammunition of the cast
        TYPE_AMMO_PREFERRED = 7, ///< the same
        // The same three weapons, those a caster who was disarmed of them wears too.
        TYPE_MAIN_HAND_WORN = 8,
        TYPE_OFF_HAND_WORN = 9,
        TYPE_RANGED_WORN = 10,
    };

    uint32_t id = 0;
    /// The model, by FileDataID.
    uint32_t modelFile = 0;
    float scale = 0.0f;
    float minAllowedScale = 0.0f;
    float maxAllowedScale = 0.0f;
    float alpha = 0.0f;
    /// A texture to put on the model, by FileDataID; 0: its own.
    uint32_t textureFile = 0;
    uint32_t type = 0;
    uint32_t genericId = 0;
    uint32_t dissolveEffectId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(SpellVisualEffectNameRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(SpellVisualEffectNameRow, modelFile), 0, 1, U32 },
            { offsetof(SpellVisualEffectNameRow, scale), 2, 1, F32 },
            { offsetof(SpellVisualEffectNameRow, minAllowedScale), 3, 1, F32 },
            { offsetof(SpellVisualEffectNameRow, maxAllowedScale), 4, 1, F32 },
            { offsetof(SpellVisualEffectNameRow, alpha), 5, 1, F32 },
            { offsetof(SpellVisualEffectNameRow, textureFile), 7, 1, U32 },
            { offsetof(SpellVisualEffectNameRow, type), 9, 1, U32 },
            { offsetof(SpellVisualEffectNameRow, genericId), 10, 1, U32 },
            { offsetof(SpellVisualEffectNameRow, dissolveEffectId), 12, 1, U32 },
        };
        return COLUMNS;
    }
};

/** The animation a kit asks of the unit; -1: none. */
struct SpellVisualAnimRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisualAnim", .layout = 0xF233613A, .with = "SpellVisual" };

    uint32_t id = 0;
    int32_t initialAnimId = 0;
    int32_t loopAnimId = 0;
    uint32_t animKitId = 0;
    /// The last field of the file, as it stores it: no meaning known.
    int32_t later3 = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(SpellVisualAnimRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(SpellVisualAnimRow, initialAnimId), 0, 1, I32, 16 },
            { offsetof(SpellVisualAnimRow, loopAnimId), 1, 1, I32, 16 },
            { offsetof(SpellVisualAnimRow, animKitId), 2, 1, U32, 16 },
            { offsetof(SpellVisualAnimRow, later3), 3, 1, I32 },
        };
        return COLUMNS;
    }
};

/** A procedure of a kit: a kind, and four numbers whose meaning the kind gives. */
struct SpellProceduralEffectRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellProceduralEffect", .layout = 0xB442AB81, .with = "SpellVisual" };
    static constexpr uint32_t VALUES = 4;

    /// The kinds of the 3.3.5 kits keep their numbers (SPELL_VISUAL_CHAR_PROC); these are newer.
    enum Type : uint32_t {
        /// A light of one colour added over the body of the unit while the kit lasts. Deduced from the values of the rows: the value 0 is
        /// its fade in and the value 1 its fade out, in seconds, the value 2 how much of it there is, from 0 to 1, and the value 3 its
        /// colour, 0xRRGGBB.
        TYPE_BODY_LIGHT = 22,
        TYPE_CHAIN = 26, ///< a chain: the value 0 names it, the value 3 says how it is held
    };

    uint32_t id = 0;
    uint32_t type = 0;
    float value[VALUES] = {};

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(SpellProceduralEffectRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(SpellProceduralEffectRow, type), 0, 1, U32, 8 },
            { offsetof(SpellProceduralEffectRow, value), 1, VALUES, F32 },
        };
        return COLUMNS;
    }
};

/**
 * Copies of a model that come down over an area (game/spells/AreaModels.h): a procedure of kind SPELL_VISUAL_CHAR_PROC_BLIZZARD names one
 * row with its value 0 and may name another with its value 1.
 *
 * Deduced from the values of the rows: the time is how long a copy stays, the rate how many come in a second, the spacing how far they are
 * from one another. Not read: 1 flags whose meaning is not known.
 */
struct SpellVisualKitAreaModelRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisualKitAreaModel", .layout = 0x73AFF8E4, .with = "SpellVisual" };

    uint32_t id = 0;
    uint32_t modelFile = 0;
    /// In milliseconds; 0: as long as the model says.
    uint32_t life = 0;
    /// 0: all at once.
    float rate = 0.0f;
    /// 0: anywhere in the area.
    float spacing = 0.0f;
    float scale = 1.0f;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(SpellVisualKitAreaModelRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(SpellVisualKitAreaModelRow, modelFile), 0, 1, U32 },
            { offsetof(SpellVisualKitAreaModelRow, life), 2, 1, U32, 16 },
            { offsetof(SpellVisualKitAreaModelRow, rate), 3, 1, F32 },
            { offsetof(SpellVisualKitAreaModelRow, spacing), 4, 1, F32 },
            { offsetof(SpellVisualKitAreaModelRow, scale), 5, 1, F32 },
        };
        return COLUMNS;
    }
};

/**
 * A sound of the newer table of sounds: how loud and how far. Its files are SoundKitEntry rows.
 *
 * Not read: 0 its type, 5 its echo, 7 to 10 how much louder, softer, higher and lower it may be, 11 the kind of speech, 12 its pitch, 13 the
 * bus it goes to, 14 how many play at once, 15 the group it is mixed with.
 */
struct SoundKitRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SoundKit", .layout = 0xA7FB0451, .with = "SpellVisual" };

    /// Flags the public descriptions of the table name.
    enum Flags : uint32_t {
        FLAG_NO_DUPLICATES = 0x20,
        FLAG_LOOPING = 0x200,
        FLAG_VARY_PITCH = 0x400,
        FLAG_VARY_VOLUME = 0x800,
    };

    uint32_t id = 0;
    float volume = 0.0f;
    uint32_t flags = 0;
    float minDistance = 0.0f;
    float distanceCutoff = 0.0f;
    uint32_t soundKitAdvancedId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(SoundKitRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(SoundKitRow, volume), 1, 1, F32 },
            { offsetof(SoundKitRow, flags), 2, 1, U32 },
            { offsetof(SoundKitRow, minDistance), 3, 1, F32 },
            { offsetof(SoundKitRow, distanceCutoff), 4, 1, F32 },
            { offsetof(SoundKitRow, soundKitAdvancedId), 6, 1, U32 },
        };
        return COLUMNS;
    }
};

/**
 * One file of a sound: one is drawn each time the sound plays, by its weight. The sounds keep what they need of these rows and let the
 * table go (SI2::InitSoundKitLookup).
 *
 * Not read: 3 how loud the file is, 4 a condition on the player.
 */
struct SoundKitEntryRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SoundKitEntry", .layout = 0x8F82FF7D, .with = "SpellVisual" };

    uint32_t id = 0;
    /// The SoundKit row it belongs to.
    uint32_t soundKitId = 0;
    /// The file, by FileDataID.
    uint32_t file = 0;
    uint8_t frequency = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(SoundKitEntryRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(SoundKitEntryRow, soundKitId), 0, 1, U32 },
            { offsetof(SoundKitEntryRow, file), 1, 1, U32 },
            { offsetof(SoundKitEntryRow, frequency), 2, 1, U32, 8, 1 },
        };
        return COLUMNS;
    }
};
