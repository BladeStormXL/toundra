#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/formats/tables/NewerRows.h"

/**
 * The rows of the newer tables that say where the model of a kit stands: SpellVisualKitModelAttachRow::positionerId names
 * a positioner, a positioner is a list of states, and a state names up to three entries, one for the place, one for
 * the way it is turned and one for its size. There are newer files alone. Positioners.h says how they are read.
 */

/** Where a model stands: the first of its states. */
struct PositionerRow {
    static constexpr Formats::TableFiles FILES = { .newer = "Positioner", .layout = 0xE0D4FD55, .with = "SpellVisual" };

    uint32_t id = 0;
    /// A PositionerStateRow.
    uint32_t firstStateId = 0;
    uint32_t flags = 0;
    float startLife = 0.0f;
    uint32_t startLifePercent = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(PositionerRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(PositionerRow, firstStateId), 0, 1, U32, 16 },
            { offsetof(PositionerRow, flags), 1, 1, U32, 8 },
            { offsetof(PositionerRow, startLife), 2, 1, F32 },
            { offsetof(PositionerRow, startLifePercent), 3, 1, U32, 8 },
        };
        return COLUMNS;
    }
};

/** One state of a positioner, in force until the next one. */
struct PositionerStateRow {
    static constexpr Formats::TableFiles FILES = { .newer = "PositionerState", .layout = 0x9CDFBF30, .with = "SpellVisual" };

    /// A flag: the place is taken once, in the world. In the data at hand it is on what is cast and stays on the ground. 0x2
    /// and 0x4 say the same of the turn and of the size, and are not read.
    static constexpr uint32_t PLACE_STAYS = 0x1;

    uint32_t id = 0;
    /// The state after this one; 0: none.
    uint32_t nextStateId = 0;
    /// A TransformMatrixRow, from the place the state says; 0: none.
    uint32_t transformMatrixId = 0;
    /// PositionerEntryRow rows; 0: none.
    uint32_t placeEntryId = 0;
    uint32_t turnEntryId = 0;
    uint32_t sizeEntryId = 0;
    uint32_t flags = 0;
    float endLife = 0.0f;
    uint32_t endLifePercent = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(PositionerStateRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(PositionerStateRow, nextStateId), 0, 1, U32, 16 },
            { offsetof(PositionerStateRow, transformMatrixId), 1, 1, U32, 16 },
            { offsetof(PositionerStateRow, placeEntryId), 2, 1, U32, 16 },
            { offsetof(PositionerStateRow, turnEntryId), 3, 1, U32, 16 },
            { offsetof(PositionerStateRow, sizeEntryId), 4, 1, U32, 16 },
            { offsetof(PositionerStateRow, flags), 5, 1, U32 },
            { offsetof(PositionerStateRow, endLife), 6, 1, F32 },
            { offsetof(PositionerStateRow, endLifePercent), 7, 1, U32, 8 },
        };
        return COLUMNS;
    }
};

/** A place, a turn or a size: from one point, or from one point to another. */
struct PositionerEntryRow {
    static constexpr Formats::TableFiles FILES = { .newer = "PositionerStateEntry", .layout = 0x855AA6BC, .with = "SpellVisual" };

    /// What the entry says, in entryType. A state names one of each.
    static constexpr int32_t TYPE_PLACE = 0;
    static constexpr int32_t TYPE_TURN = 1;
    static constexpr int32_t TYPE_SIZE = 2;
    /// How a place is found, in style: the source, or paramA of the way from the source to the destination.
    static constexpr int32_t PLACE_ON = 0;
    static constexpr int32_t PLACE_BETWEEN = 1;
    /// The model that hangs on the attachment of the source: the one of its attachments the destination names or, without a
    /// name, the first it has from 4 down to 0.
    static constexpr int32_t PLACE_ON_CHILD = 5;
    /// The ground at the source.
    static constexpr int32_t PLACE_ON_GROUND = 11;
    /// How a turn is found, in style: as the place is, or as the source is turned.
    static constexpr int32_t TURN_AS_PLACE = 0;
    static constexpr int32_t TURN_ON = 1;
    /// What a source or a destination is of: the unit the kit plays on. There are others, which nothing here reads.
    static constexpr int32_t FROM_UNIT = 0;
    /// Where the code of the client puts the model for the event, and how it turns it. In the data at hand it names no
    /// attachment where it is the source of a place.
    static constexpr int32_t FROM_ORIENTATION = 2;
    /// What its value is: an attachment of a model, or a PositionerRow. Where a row of a model on a kit names both an
    /// attachment and a positioner, the two say the same attachment in nearly every row.
    static constexpr int32_t VALUE_ATTACHMENT = 1;
    static constexpr int32_t VALUE_POSITIONER = 2;

    uint32_t id = 0;
    float paramA = 0.0f;
    float paramB = 0.0f;
    uint32_t curveId = 0;
    int32_t sourceValueType = 0;
    int32_t sourceValue = 0;
    int32_t destinationValueType = 0;
    int32_t destinationValue = 0;
    int32_t entryType = 0;
    int32_t style = 0;
    int32_t sourceType = 0;
    int32_t destinationType = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(PositionerEntryRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(PositionerEntryRow, paramA), 0, 1, F32 },
            { offsetof(PositionerEntryRow, paramB), 1, 1, F32 },
            { offsetof(PositionerEntryRow, curveId), 2, 1, U32 },
            { offsetof(PositionerEntryRow, sourceValueType), 3, 1, I32, 8 },
            { offsetof(PositionerEntryRow, sourceValue), 4, 1, I32, 16 },
            { offsetof(PositionerEntryRow, destinationValueType), 5, 1, I32, 8 },
            { offsetof(PositionerEntryRow, destinationValue), 6, 1, I32, 16 },
            { offsetof(PositionerEntryRow, entryType), 7, 1, I32, 8 },
            { offsetof(PositionerEntryRow, style), 8, 1, I32, 8 },
            { offsetof(PositionerEntryRow, sourceType), 9, 1, I32, 8 },
            { offsetof(PositionerEntryRow, destinationType), 10, 1, I32, 8 },
        };
        return COLUMNS;
    }
};
