#pragma once

#include <cstdint>
#include <span>
#include "engine/math/C3Vector.h"
#include "engine/math/geometry/CAaSphere.h"

class CM2Model;

/**
 * The models that stand between the eye and what it follows let it be seen: each fades to a part of its opacity, and comes back once it is
 * out of the way.
 *
 * In a frame, all on the main thread: Look tests the models that were near the lines in the frame before, a few of them, and moves the fades
 * on; the walk over what is visible then gives those that are near, with Consider. A model is in the way when a line crosses a triangle that
 * is drawn and not blended, the holes of what is cut out included: a crown of leaves is one thing. Its box alone says nothing.
 *
 * The fade is a factor of what the view draws of the model, CM2Model::SightShare, beside its other fades and never in place of them. It is
 * not in CM2Model::m_alpha: the shadows, the clicks and the outlines are those of the whole model, and the decals it lays on the ground
 * stay whole too.
 *
 * A model that fades writes its depth still, for its insides not to show, and is sorted by where it stands. A tree whose trunk is beyond the
 * character, with its crown before it, would so hide what is blended of the character: while it fades it is sorted by SortDepth.
 */
namespace ModelSight {

/// Points past them are left out.
constexpr uint32_t MOST_POINTS = 8;

struct Settings {
    /// How much of a model in the way is seen, 0 to 1.
    float opacity = 1.0f;
    /// From whole to that and back. The way back begins as long after nothing was in the way any more: at the edge of a model that does not
    /// blink.
    float seconds = 0.0f;
};

/**
 * Once a frame, before the walk over what is visible.
 *
 * @param points   what has to be seen, close to each other. None: nothing is in the way, and what had faded comes back.
 * @param place    where the model that has to be seen stands: what is blended of it is sorted by that. Not read without points.
 * @param elapsed  in seconds, since the frame before
 */
void Look(const C3Vector& eye, std::span<const C3Vector> points, const C3Vector& place, const Settings& settings, float elapsed);

/// A model the view shows. It costs a distance when it is not near.
void Consider(CM2Model& model, const CAaSphere& bounds);

/**
 * The place in the order of what is blended, far to near, of what belongs to a model that fades: nearer than what has to be seen, in the
 * order these models had between them. Any thread, but not beside Look.
 *
 * @param depth  its own, the square of a distance from the eye
 */
float SortDepth(float depth);

/// The model goes.
void Forget(const CM2Model& model);

} // namespace ModelSight
