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
 * Without one of SpellVisualEvent, SpellVisualKit, SpellVisualKitEffect, SpellVisualKitModelAttach, SpellVisualEffectName,
 * SpellVisualMissile and SpellVisualAnim a spell would have no kit, no model, no missile or no gesture where the 3.3.5 rows give it one:
 * the visuals are then those of the 3.3.5 file. Of any other table that nobody gives only what names its rows is left out: the
 * procedures, the chains and the beams, the sounds, the kits of animations, the surfaces, the camera, the places a positioner works out.
 *
 * These tables have hundreds of thousands of rows: a column no code reads is no member. Each type names those it leaves out, as
 * their public definitions do.
 */

/**
 * A visual of spell.
 *
 * Not read: StateKit, the kit of the event that starts with the aura; AnimEventSoundID; MissileTargetingKit, the kit of the event that
 * starts when the missile leaves; DamageNumberDelay; RaidSpellVisualMissileSetID; and the visuals to play in place of this one:
 * HostileSpellVisualID against an enemy, CasterSpellVisualID for the caster's own eyes, LowViolenceSpellVisualID with less blood,
 * ReducedUnexpectedCameraMovementSpellVisualID with less movement of the camera.
 */
struct SpellVisualRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisual" };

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
            { "ID", offsetof(SpellVisualRow, id), 1, U32 },
            { "MissileCastOffset", offsetof(SpellVisualRow, missileCastOffset), 3, F32 },
            { "MissileImpactOffset", offsetof(SpellVisualRow, missileImpactOffset), 3, F32 },
            { "Flags", offsetof(SpellVisualRow, flags), 1, U32 },
            { "MissileAttachment", offsetof(SpellVisualRow, missileAttachment), 1, I32 },
            { "MissileDestinationAttachment", offsetof(SpellVisualRow, missileDestinationAttachment), 1, I32 },
            { "MissileCastPositionerID", offsetof(SpellVisualRow, missileCastPositionerId), 1, U32 },
            { "MissileImpactPositionerID", offsetof(SpellVisualRow, missileImpactPositionerId), 1, U32 },
            { "SpellVisualMissileSetID", offsetof(SpellVisualRow, missileSetId), 1, U32 },
        };
        return COLUMNS;
    }
};

/**
 * A kit starts at one moment of a spell and ends at another, on the caster, the target or a place.
 *
 * Not read: StartEmpowerStage and EndEmpowerStage, the stages of a spell held to grow stronger, between which the event counts; 0 and
 * 0: always.
 */
struct SpellVisualEventRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisualEvent", .with = "SpellVisual", .neededBy = "SpellVisual" };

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
            { "ID", offsetof(SpellVisualEventRow, id), 1, U32 },
            { "SpellVisualID", offsetof(SpellVisualEventRow, visualId), 1, U32 },
            { "StartEvent", offsetof(SpellVisualEventRow, startEvent), 1, U32, 1 },
            { "EndEvent", offsetof(SpellVisualEventRow, endEvent), 1, U32, 1 },
            { "StartMinOffsetMs", offsetof(SpellVisualEventRow, startMinOffsetMs), 1, I32 },
            { "StartMaxOffsetMs", offsetof(SpellVisualEventRow, startMaxOffsetMs), 1, I32 },
            { "EndMinOffsetMs", offsetof(SpellVisualEventRow, endMinOffsetMs), 1, I32 },
            { "EndMaxOffsetMs", offsetof(SpellVisualEventRow, endMaxOffsetMs), 1, I32 },
            { "TargetType", offsetof(SpellVisualEventRow, targetType), 1, I32, 1 },
            { "SpellVisualKitID", offsetof(SpellVisualEventRow, kitId), 1, I32 },
        };
        return COLUMNS;
    }
};

/**
 * A kit: what is seen and heard at one moment of a spell. What it does is said by its SpellVisualKitEffect rows.
 *
 * Not read: ClutterLevel, how much it fills the screen; FallbackSpellVisualKitID; Flags, two words which are not those of a 3.3.5 kit.
 */
struct SpellVisualKitRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisualKit", .with = "SpellVisual", .neededBy = "SpellVisual" };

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
            { "ID", offsetof(SpellVisualKitRow, id), 1, U32 },
            { "DelayMin", offsetof(SpellVisualKitRow, delayMin), 1, U32 },
            { "DelayMax", offsetof(SpellVisualKitRow, delayMax), 1, U32 },
            { "MinimumSpellVisualDensityFilterType", offsetof(SpellVisualKitRow, minimumFilter) + offsetof(DensityFilter, type), 1, U32 },
            { "MinimumSpellVisualDensityFilterParam", offsetof(SpellVisualKitRow, minimumFilter) + offsetof(DensityFilter, param), 1, U32 },
            { "ReducedSpellVisualDensityFilterType", offsetof(SpellVisualKitRow, reducedFilter) + offsetof(DensityFilter, type), 1, U32 },
            { "ReducedSpellVisualDensityFilterParam", offsetof(SpellVisualKitRow, reducedFilter) + offsetof(DensityFilter, param), 1, U32 },
        };
        return COLUMNS;
    }
};

/** One thing a newer kit does: a model put on the body, a sound, an animation, a procedure. */
struct SpellVisualKitEffectRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisualKitEffect", .with = "SpellVisual", .neededBy = "SpellVisual" };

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
            { "ID", offsetof(SpellVisualKitEffectRow, id), 1, U32 },
            { "ParentSpellVisualKitID", offsetof(SpellVisualKitEffectRow, kitId), 1, U32 },
            { "EffectType", offsetof(SpellVisualKitEffectRow, effectType), 1, U32 },
            { "Effect", offsetof(SpellVisualKitEffectRow, effect), 1, U32 },
        };
        return COLUMNS;
    }
};

/**
 * A model put on a kit: which one, where on the body, turned and sized how. A kit names its models by its SpellVisualKitEffect rows, and one
 * row can serve several kits.
 *
 * Not read: ParentSpellVisualKitID, which is one of these kits; Flags; LowDefModelAttachID, the row with less detail; and two of no known
 * meaning.
 */
struct SpellVisualKitModelAttachRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisualKitModelAttach", .with = "SpellVisual", .neededBy = "SpellVisual" };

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
            { "ID", offsetof(SpellVisualKitModelAttachRow, id), 1, U32 },
            { "Offset", offsetof(SpellVisualKitModelAttachRow, offset), 3, F32 },
            { "OffsetVariation", offsetof(SpellVisualKitModelAttachRow, offsetVariation), 3, F32 },
            { "SpellVisualEffectNameID", offsetof(SpellVisualKitModelAttachRow, effectNameId), 1, U32 },
            { "AttachmentID", offsetof(SpellVisualKitModelAttachRow, attachmentId), 1, I32, 2 },
            { "PositionerID", offsetof(SpellVisualKitModelAttachRow, positionerId), 1, U32 },
            { "Yaw", offsetof(SpellVisualKitModelAttachRow, yaw), 1, F32 },
            { "Pitch", offsetof(SpellVisualKitModelAttachRow, pitch), 1, F32 },
            { "Roll", offsetof(SpellVisualKitModelAttachRow, roll), 1, F32 },
            { "YawVariation", offsetof(SpellVisualKitModelAttachRow, yawVariation), 1, F32 },
            { "PitchVariation", offsetof(SpellVisualKitModelAttachRow, pitchVariation), 1, F32 },
            { "RollVariation", offsetof(SpellVisualKitModelAttachRow, rollVariation), 1, F32 },
            { "Scale", offsetof(SpellVisualKitModelAttachRow, scale), 1, F32 },
            { "ScaleVariation", offsetof(SpellVisualKitModelAttachRow, scaleVariation), 1, F32 },
            { "StartAnimID", offsetof(SpellVisualKitModelAttachRow, startAnimId), 1, I32, 2 },
            { "AnimID", offsetof(SpellVisualKitModelAttachRow, animId), 1, I32, 2 },
            { "EndAnimID", offsetof(SpellVisualKitModelAttachRow, endAnimId), 1, I32, 2 },
            { "AnimKitID", offsetof(SpellVisualKitModelAttachRow, animKitId), 1, U32 },
            { "StartDelay", offsetof(SpellVisualKitModelAttachRow, startDelay), 1, F32 },
        };
        return COLUMNS;
    }
};

/**
 * The model of an effect.
 *
 * Not read: BaseMissileSpeed, Flags, EffectRadius, RibbonQualityID, ModelPosition, and two of no known meaning.
 */
struct SpellVisualEffectNameRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisualEffectName", .with = "SpellVisual", .neededBy = "SpellVisual" };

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
            { "ID", offsetof(SpellVisualEffectNameRow, id), 1, U32 },
            { "ModelFileDataID", offsetof(SpellVisualEffectNameRow, modelFile), 1, U32 },
            { "Scale", offsetof(SpellVisualEffectNameRow, scale), 1, F32 },
            { "MinAllowedScale", offsetof(SpellVisualEffectNameRow, minAllowedScale), 1, F32 },
            { "MaxAllowedScale", offsetof(SpellVisualEffectNameRow, maxAllowedScale), 1, F32 },
            { "Alpha", offsetof(SpellVisualEffectNameRow, alpha), 1, F32 },
            { "TextureFileDataID", offsetof(SpellVisualEffectNameRow, textureFile), 1, U32 },
            { "Type", offsetof(SpellVisualEffectNameRow, type), 1, U32 },
            { "GenericID", offsetof(SpellVisualEffectNameRow, genericId), 1, U32 },
            { "DissolveEffectID", offsetof(SpellVisualEffectNameRow, dissolveEffectId), 1, U32 },
        };
        return COLUMNS;
    }
};

/** The animation a kit asks of the unit; -1: none. */
struct SpellVisualAnimRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisualAnim", .with = "SpellVisual", .neededBy = "SpellVisual" };

    uint32_t id = 0;
    int32_t initialAnimId = 0;
    int32_t loopAnimId = 0;
    uint32_t animKitId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(SpellVisualAnimRow, id), 1, U32 },
            { "InitialAnimID", offsetof(SpellVisualAnimRow, initialAnimId), 1, I32 },
            { "LoopAnimID", offsetof(SpellVisualAnimRow, loopAnimId), 1, I32 },
            { "AnimKitID", offsetof(SpellVisualAnimRow, animKitId), 1, U32 },
        };
        return COLUMNS;
    }
};

/** A procedure of a kit: a kind, and four numbers whose meaning the kind gives. */
struct SpellProceduralEffectRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellProceduralEffect", .with = "SpellVisual" };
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
            { "ID", offsetof(SpellProceduralEffectRow, id), 1, U32 },
            { "Type", offsetof(SpellProceduralEffectRow, type), 1, U32 },
            { "Value", offsetof(SpellProceduralEffectRow, value), VALUES, F32 },
        };
        return COLUMNS;
    }
};

/**
 * Copies of a model that come down over an area (game/spells/AreaModels.h): a procedure of kind SPELL_VISUAL_CHAR_PROC_BLIZZARD names one
 * row with its value 0 and may name another with its value 1.
 *
 * Deduced from the values of the rows: the time is how long a copy stays, the rate how many come in a second, the spacing how far they are
 * from one another. Not read: Flags, whose meaning is not known.
 */
struct SpellVisualKitAreaModelRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SpellVisualKitAreaModel", .with = "SpellVisual" };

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
            { "ID", offsetof(SpellVisualKitAreaModelRow, id), 1, U32 },
            { "ModelFileDataID", offsetof(SpellVisualKitAreaModelRow, modelFile), 1, U32 },
            { "LifeTime", offsetof(SpellVisualKitAreaModelRow, life), 1, U32 },
            { "EmissionRate", offsetof(SpellVisualKitAreaModelRow, rate), 1, F32 },
            { "Spacing", offsetof(SpellVisualKitAreaModelRow, spacing), 1, F32 },
            { "ModelScale", offsetof(SpellVisualKitAreaModelRow, scale), 1, F32 },
        };
        return COLUMNS;
    }
};

/**
 * A sound of the newer table of sounds: how loud and how far. Its files are SoundKitEntry rows.
 *
 * Not read: SoundType; EAXDef, its echo; the four variations of its volume and of its pitch; DialogType; PitchAdjust; BusOverwriteID;
 * MaxInstances, how many play at once; SoundMixGroupID.
 */
struct SoundKitRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SoundKit", .with = "SpellVisual" };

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
            { "ID", offsetof(SoundKitRow, id), 1, U32 },
            { "VolumeFloat", offsetof(SoundKitRow, volume), 1, F32 },
            { "Flags", offsetof(SoundKitRow, flags), 1, U32 },
            { "MinDistance", offsetof(SoundKitRow, minDistance), 1, F32 },
            { "DistanceCutoff", offsetof(SoundKitRow, distanceCutoff), 1, F32 },
            { "SoundKitAdvancedID", offsetof(SoundKitRow, soundKitAdvancedId), 1, U32 },
        };
        return COLUMNS;
    }
};

/**
 * One file of a sound: one is drawn each time the sound plays, by its weight. The sounds keep what they need of these rows and let the
 * table go (SI2::InitSoundKitLookup).
 *
 * Not read: Volume, PlayerConditionID.
 */
struct SoundKitEntryRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SoundKitEntry", .with = "SoundKit", .neededBy = "SoundKit" };

    uint32_t id = 0;
    /// The SoundKit row it belongs to.
    uint32_t soundKitId = 0;
    /// The file, by FileDataID.
    uint32_t file = 0;
    uint8_t frequency = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(SoundKitEntryRow, id), 1, U32 },
            { "SoundKitID", offsetof(SoundKitEntryRow, soundKitId), 1, U32 },
            { "FileDataID", offsetof(SoundKitEntryRow, file), 1, U32 },
            { "Frequency", offsetof(SoundKitEntryRow, frequency), 1, U32, 1 },
        };
        return COLUMNS;
    }
};
