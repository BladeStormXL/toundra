#include "game/spells/Positioners.h"

#include "engine/models/Attachment.h"
#include "game/data/Tables.h"
#include "game/data/db2/ChainRows.h"
#include "game/data/db2/PositionerRows.h"

namespace {

using Entry = PositionerEntryRow;

/// A positioner may take its place from another, and that one from a third.
constexpr int32_t MOST_STEPS = 8;

/// A value of an entry that names none: it has 16 bits in the file.
constexpr int32_t NO_ATTACHMENT = 0xFFFF;

/// Whether an entry that would name an attachment names none.
bool IsNone(int32_t valueType, int32_t value) {
    return valueType != Entry::VALUE_ATTACHMENT || value < 0 || value == NO_ATTACHMENT;
}

bool OnUnit(int32_t type, int32_t valueType, int32_t value) {
    return type == Entry::FROM_UNIT && valueType == Entry::VALUE_ATTACHMENT && value >= 0;
}

/// Where the event puts what it shows.
bool ByEvent(const Entry& place) {
    return place.style == Entry::PLACE_ON && place.sourceType == Entry::FROM_ORIENTATION && place.sourceValueType != Entry::VALUE_POSITIONER && IsNone(place.sourceValueType, place.sourceValue);
}

/// The ground under the unit, once, and no turn of its own.
bool OnGroundUnder(const PositionerStateRow& state, const Entry& place) {
    const bool named = !IsNone(place.sourceValueType, place.sourceValue);
    const bool under = place.sourceType == Entry::FROM_ORIENTATION ? !named : place.sourceType == Entry::FROM_UNIT && (!named || place.sourceValue == MODEL_ATTACHMENT_ID::ATTACH_UNITEFFECT_BASE);
    return place.style == Entry::PLACE_ON_GROUND && under && !state.turnEntryId && (state.flags & PositionerStateRow::PLACE_STAYS);
}

/// Whether the matrix of a state is none, or one that only moves: that way is added to `offset`.
bool OnlyMoves(uint32_t matrixId, C3Vector& offset) {
    if (!matrixId) {
        return true;
    }

    const TransformMatrixRow* matrix = g_table<TransformMatrixRow>.Find(matrixId);

    if (!matrix || matrix->yaw != 0.0f || matrix->pitch != 0.0f || matrix->roll != 0.0f || matrix->scale != 1.0f) {
        return false;
    }

    offset = offset + C3Vector(matrix->position[0], matrix->position[1], matrix->position[2]);
    return true;
}

} // namespace

Positioners::Place Positioners::Of(uint32_t positionerId) {
    C3Vector offset;

    for (int32_t step = 0; positionerId && step < MOST_STEPS; step++) {
        const PositionerRow* positioner = g_table<PositionerRow>.Find(positionerId);
        const PositionerStateRow* state = positioner ? g_table<PositionerStateRow>.Find(positioner->firstStateId) : nullptr;
        const Entry* place = state && !state->nextStateId && OnlyMoves(state->transformMatrixId, offset) ? g_table<PositionerEntryRow>.Find(state->placeEntryId) : nullptr;

        if (!place || place->entryType != Entry::TYPE_PLACE || place->curveId) {
            return {};
        }

        if (place->style == Entry::PLACE_ON && place->sourceValueType == Entry::VALUE_POSITIONER && place->sourceValue > 0) {
            positionerId = static_cast<uint32_t>(place->sourceValue);
            continue;
        }

        if (OnGroundUnder(*state, *place)) {
            Place found;
            found.still = found.onGround = true;
            found.offset = offset;
            return found;
        }

        Place found;

        if (ByEvent(*place)) {
            found.byEvent = found.upright = true;
            found.still = (state->flags & PositionerStateRow::PLACE_STAYS) != 0;
            found.offset = offset;
            return found;
        }

        if (!OnUnit(place->sourceType, place->sourceValueType, place->sourceValue)) {
            return {};
        }

        if (place->style == Entry::PLACE_BETWEEN) {
            if (!OnUnit(place->destinationType, place->destinationValueType, place->destinationValue) || !(place->paramA >= 0.0f && place->paramA <= 1.0f)) {
                return {};
            }

            found.to = place->destinationValue;
            found.share = place->paramA;
            found.upright = true;
        } else if (place->style == Entry::PLACE_ON_CHILD) {
            if (place->destinationType != Entry::FROM_UNIT || place->destinationValueType != Entry::VALUE_ATTACHMENT) {
                return {};
            }

            found.onChild = true;
            found.ofChild = IsNone(place->destinationValueType, place->destinationValue) ? -1 : place->destinationValue;
        } else if (place->style != Entry::PLACE_ON) {
            return {};
        }

        found.from = place->sourceValue;
        found.offset = offset;
        found.still = (state->flags & PositionerStateRow::PLACE_STAYS) != 0;

        // Turned by the same attachment, or by nothing of its own, the model hangs on it as any other.
        if (const Entry* turn = state->turnEntryId ? g_table<PositionerEntryRow>.Find(state->turnEntryId) : nullptr) {
            const bool same = turn->style == Entry::TURN_AS_PLACE || (turn->style == Entry::TURN_ON && OnUnit(turn->sourceType, turn->sourceValueType, turn->sourceValue) && turn->sourceValue == found.from);
            found.upright = found.upright || !same;
        }

        return found;
    }

    return {};
}
