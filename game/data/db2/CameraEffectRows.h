#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/formats/tables/NewerRows.h"

/**
 * The rows of the newer tables of what a kit of a spell does to the camera, and of the curves they follow. The 3.3.5
 * client has no file for them: its shakes are in CameraShakes.dbc, which is read as before and has nothing to do with
 * these rows. game/world/camera/CameraEffects.h says how they are played.
 */

/** An effect of the camera: its parts are the CameraEffectEntry rows that name it. */
struct CameraEffectRow {
    static constexpr Formats::TableFiles FILES = { .newer = "CameraEffect", .with = "SpellVisual" };

    enum Flags : uint32_t {
        /// Chosen, not proved: only the camera of who cast the spell feels it. It is on the strikes and the leaps of players.
        FLAG_CASTER_ONLY = 0x4,
    };

    uint32_t id = 0;
    /// No other flag has a meaning known.
    uint32_t flags = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CameraEffectRow, id), 1, U32 },
            { "Flags", offsetof(CameraEffectRow, flags), 1, U32 },
        };
        return COLUMNS;
    }
};

/**
 * One part of an effect of the camera, along or around one axis. The newer file holds the shakes of the 3.3.5 file too,
 * number for number: they are what says the meaning of the values named below, but for those said to be chosen. The
 * other values are in the file, and nothing at hand says what they do.
 */
struct CameraEffectEntryRow {
    static constexpr Formats::TableFiles FILES = { .newer = "CameraEffectEntry", .with = "CameraEffect", .neededBy = "CameraEffect" };

    /// What changes.
    enum Type : int32_t {
        TYPE_TURN = 0,
        TYPE_MOVE = 1,
        TYPE_FIELD_OF_VIEW = 2,
    };

    /// The axis of a part that moves, from the one the camera looks at; and chosen, the axis of the camera a part turns about.
    enum Direction : uint32_t {
        DIRECTION_DRAWN = 0, ///< chosen: drawn by chance, that of a move as the axis of a turn
        DIRECTION_ALSO_DRAWN = 1, ///< of a move. Chosen: as DRAWN
        DIRECTION_ABOUT_UP = 1,
        DIRECTION_ABOUT_SIDE = 2,
        DIRECTION_ABOUT_FORWARD = 3,

        DIRECTION_FORWARD = 2,
        DIRECTION_RIGHT = 3,
        DIRECTION_UP = 4,
    };

    enum Movement : int32_t {
        MOVEMENT_NOISE = 0,      ///< chosen
        MOVEMENT_FAST_NOISE = 1, ///< chosen. Nothing tells the two apart but their frequencies
        MOVEMENT_SINE = 2,
    };

    enum Attenuation : int32_t {
        ATTENUATION_DEFAULT = 0, ///< chosen: as LINEAR
        /// Whole up to radiusMin, nothing from radiusMax on, and evenly less between the two.
        ATTENUATION_LINEAR = 1,
    };

    uint32_t id = 0;
    /// The CameraEffect row it belongs to.
    uint32_t effectId = 0;
    uint32_t orderIndex = 0;
    /// A Curve row; 0: none.
    uint32_t amplitudeCurveId = 0;
    /// Seconds.
    float duration = 0.0f;
    float delay = 0.0f;
    /// How far into its movement a part starts, in turns. It takes nothing off the duration.
    float phase = 0.0f;
    /// Yards for a part that moves; degrees, chosen, for one that turns. The curve is a share of it, over the duration.
    float amplitude = 0.0f;
    float amplitudeB = 0.0f;
    /// Times a second.
    float frequency = 0.0f;
    /// Yards.
    float radiusMin = 0.0f;
    float radiusMax = 0.0f;
    uint32_t flags = 0;
    int32_t type = 0;
    uint32_t direction = 0;
    int32_t movement = 0;
    int32_t attenuation = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CameraEffectEntryRow, id), 1, U32 },
            { "CameraEffectID", offsetof(CameraEffectEntryRow, effectId), 1, U32 },
            { "OrderIndex", offsetof(CameraEffectEntryRow, orderIndex), 1, U32 },
            { "AmplitudeCurveID", offsetof(CameraEffectEntryRow, amplitudeCurveId), 1, U32 },
            { "Duration", offsetof(CameraEffectEntryRow, duration), 1, F32 },
            { "Delay", offsetof(CameraEffectEntryRow, delay), 1, F32 },
            { "Phase", offsetof(CameraEffectEntryRow, phase), 1, F32 },
            { "Amplitude", offsetof(CameraEffectEntryRow, amplitude), 1, F32 },
            { "AmplitudeB", offsetof(CameraEffectEntryRow, amplitudeB), 1, F32 },
            { "Frequency", offsetof(CameraEffectEntryRow, frequency), 1, F32 },
            { "RadiusMin", offsetof(CameraEffectEntryRow, radiusMin), 1, F32 },
            { "RadiusMax", offsetof(CameraEffectEntryRow, radiusMax), 1, F32 },
            { "Flags", offsetof(CameraEffectEntryRow, flags), 1, U32 },
            { "EffectType", offsetof(CameraEffectEntryRow, type), 1, I32 },
            { "DirectionType", offsetof(CameraEffectEntryRow, direction), 1, U32 },
            { "MovementType", offsetof(CameraEffectEntryRow, movement), 1, I32 },
            { "AttenuationType", offsetof(CameraEffectEntryRow, attenuation), 1, I32 },
        };
        return COLUMNS;
    }
};

/** A curve: its points are the CurvePoint rows that name it. Of those of the file the client keeps the ones another row names. */
struct CurveRow {
    static constexpr Formats::TableFiles FILES = { .newer = "Curve", .with = "CameraEffectEntry" };

    /// How the points are joined.
    enum Type : uint32_t {
        TYPE_LINEAR = 0,
        TYPE_CUBIC = 1,
        TYPE_BEZIER = 2,
        TYPE_COSINE = 3,
    };

    uint32_t id = 0;
    uint32_t type = 0;
    uint32_t flags = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CurveRow, id), 1, U32 },
            { "Type", offsetof(CurveRow, type), 1, U32 },
            { "Flags", offsetof(CurveRow, flags), 1, U32 },
        };
        return COLUMNS;
    }
};

/** One point of a curve. */
struct CurvePointRow {
    static constexpr Formats::TableFiles FILES = { .newer = "CurvePoint", .with = "Curve", .neededBy = "Curve" };

    uint32_t id = 0;
    /// The Curve row it belongs to.
    uint32_t curveId = 0;
    float position[2] = {};
    uint32_t orderIndex = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(CurvePointRow, id), 1, U32 },
            { "CurveID", offsetof(CurvePointRow, curveId), 1, U32 },
            { "Pos", offsetof(CurvePointRow, position), 2, F32 },
            { "OrderIndex", offsetof(CurvePointRow, orderIndex), 1, U32 },
        };
        return COLUMNS;
    }
};
