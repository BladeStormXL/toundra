#pragma once

#include "engine/math/C3Vector.h"

class CAaBox;
class CRect;

namespace CoarseGroundDraw {
class View;
}

/**
 * Has the view of the screen, and that of the water that mirrors it, end at the same distance on all sides, on the maps of
 * CMap::DrawsNewer.
 *
 * The far end of the projection is a plane: in the corners of the picture it is half as far again as in the middle, and what stands there
 * comes and goes as the camera turns. What is past World::farClip, measured flat from the eye, is left out of the culling, once its nearest
 * point is. Flat, so that it is the same for the eye mirrored in the water.
 *
 * The low detail of the map begins at the far end of the projection. Between the circle and that plane it is drawn too, a cell for each
 * chunk, where no square of the coarse ground (CoarseGroundDraw.h) stands: one that is past the circle as a whole is not drawn, and one
 * that is partly past it is drawn whole. The coarse ground itself does not end on the circle where it goes on to World::viewDistance: all of it
 * is there on every side.
 *
 * The fog need not be full on the circle: that is for the light of the place to say. On the other maps it goes by the depth, and there the
 * plane stays the end of the view.
 */
namespace RoundView {

/// Whether all of it is past the circle.
bool IsPast(const CAaBox& box);
bool IsPast(const C3Vector& centre, float radius);

/** In the culling of the view of the screen, with its occluders: finds the low detail before the far end of the projection. */
void CullCorners(const CRect& rect);
/** Draws what CullCorners found past the circle, once the ground of the view is drawn. */
void DrawCorners();
/**
 * Both at once, in the view that is set on the device, once its ground is drawn.
 *
 * @param part    of the picture, from its lowest row up, 0 to 1: nothing beside it is looked for
 * @param nearer  what the view has of the coarse ground
 */
void DrawCorners(const CRect& part, const CoarseGroundDraw::View& nearer);

} // namespace RoundView
