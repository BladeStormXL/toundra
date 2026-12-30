#pragma once

#include <cstdint>
#include "engine/math/C3Vector.h"

/**
 * Where a positioner puts the model of a kit (PositionerRows.h): on an attachment of the unit the kit plays on, or between
 * two of them, on what the unit holds there, or where the event itself puts it. A positioner is read when it has one state, whose
 * matrix, if any, only moves the model, and takes its place from attachments of that unit, leaves it to the event, or puts it on the
 * ground under the unit and leaves it there. One that starts from another object or from the camera, that follows the ground, or that
 * changes with time, is not read: the model then stands where it would without it. The size a positioner gives is not read.
 */
namespace Positioners {

struct Place {
    int32_t from = -1;   ///< the attachment, -1: the positioner says no place that is read
    int32_t to = -1;     ///< the other one, -1: none
    float share = 0.0f;  ///< how much of the way from the one to the other
    /// The place is on the model that hangs on `from`, a weapon in the hand, and on `from` itself without one.
    bool onChild = false;
    int32_t ofChild = -1; ///< the attachment of that model, -1: the first it has from 4 down to 0
    /// The event says the place: an impact is where the missile reaches the unit it strikes. `from` is then none, and IsRead false.
    bool byEvent = false;
    /// From there, as the offset of an attachment row: the model over a head stands on the feet and says how high.
    C3Vector offset;
    /// The model is turned as the unit is, not as the part of the body it is on.
    bool upright = false;
    /// The place is taken once, when the model comes, and the model stays there.
    bool still = false;
    /// The model comes on the ground under the unit and stays there. It then has no attachment, and IsRead is false.
    bool onGround = false;

    bool IsRead() const { return this->from >= 0; }
    /// Whether the place is another than that of the attachment the model hangs on.
    bool Moves() const { return this->upright || this->onChild; }
};

/** What the positioner says; nothing for 0, and for one that is not read. */
Place Of(uint32_t positionerId);

} // namespace Positioners
