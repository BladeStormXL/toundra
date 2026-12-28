#pragma once

#include <cstdint>

/**
 * Where a positioner puts the model of a kit (PositionerRows.h): on an attachment of the unit the kit plays on, or between
 * two of them. A positioner is read when it has one state, without a matrix, and takes its place from attachments of
 * that unit. One that starts from another object, from the way a spell or a camera is turned, from the ground, or that
 * changes with time, is not read: the model then stands where it would without it.
 */
namespace Positioners {

struct Place {
    int32_t from = -1;   ///< the attachment, -1: the positioner says no place that is read
    int32_t to = -1;     ///< the other one, -1: none
    float share = 0.0f;  ///< how much of the way from the one to the other
    /// The model is turned as the unit is, not as the part of the body it is on.
    bool upright = false;
    /// The place is taken once, when the model comes, and the model stays there.
    bool still = false;

    bool IsRead() const { return this->from >= 0; }
};

/** What the positioner says; nothing for 0, and for one that is not read. */
Place Of(uint32_t positionerId);

} // namespace Positioners
