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
    static constexpr Formats::TableFiles FILES = { .newer = "CameraEffect", .layout = 0x1B09C75D, .with = "SpellVisual" };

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
            { offsetof(CameraEffectRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(CameraEffectRow, flags), 0, 1, U32 },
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
    static constexpr Formats::TableFiles FILES = { .newer = "CameraEffectEntry", .layout = 0x00CFA83A, .with = "SpellVisual" };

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
            { offsetof(CameraEffectEntryRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(CameraEffectEntryRow, effectId), Formats::COLUMN_PARENT, 1, U32 },
            { offsetof(CameraEffectEntryRow, orderIndex), 0, 1, U32, 8 },
            { offsetof(CameraEffectEntryRow, amplitudeCurveId), 1, 1, U32 },
            { offsetof(CameraEffectEntryRow, duration), 2, 1, F32 },
            { offsetof(CameraEffectEntryRow, delay), 3, 1, F32 },
            { offsetof(CameraEffectEntryRow, phase), 4, 1, F32 },
            { offsetof(CameraEffectEntryRow, amplitude), 5, 1, F32 },
            { offsetof(CameraEffectEntryRow, amplitudeB), 6, 1, F32 },
            { offsetof(CameraEffectEntryRow, frequency), 7, 1, F32 },
            { offsetof(CameraEffectEntryRow, radiusMin), 8, 1, F32 },
            { offsetof(CameraEffectEntryRow, radiusMax), 9, 1, F32 },
            { offsetof(CameraEffectEntryRow, flags), 10, 1, U32 },
            { offsetof(CameraEffectEntryRow, type), 11, 1, I32, 8 },
            { offsetof(CameraEffectEntryRow, direction), 12, 1, U32, 8 },
            { offsetof(CameraEffectEntryRow, movement), 13, 1, I32 },
            { offsetof(CameraEffectEntryRow, attenuation), 14, 1, I32, 8 },
        };
        return COLUMNS;
    }
};

/** A curve: its points are the CurvePoint rows that name it. Of those of the file the client keeps the ones a part of an effect or a chain follows. */
struct CurveRow {
    static constexpr Formats::TableFiles FILES = { .newer = "Curve", .layout = 0xD362535A, .with = "CameraEffectEntry" };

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
            { offsetof(CurveRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(CurveRow, type), 1, 1, U32, 8 },
            { offsetof(CurveRow, flags), 2, 1, U32 },
        };
        return COLUMNS;
    }
};

/** One point of a curve. */
struct CurvePointRow {
    static constexpr Formats::TableFiles FILES = { .newer = "CurvePoint", .layout = 0x7D4954A1, .with = "CameraEffectEntry" };

    uint32_t id = 0;
    /// The Curve row it belongs to.
    uint32_t curveId = 0;
    float position[2] = {};
    uint32_t orderIndex = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(CurvePointRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(CurvePointRow, curveId), 3, 1, U32 },
            { offsetof(CurvePointRow, position), 0, 2, F32 },
            { offsetof(CurvePointRow, orderIndex), 4, 1, U32 },
        };
        return COLUMNS;
    }
};
