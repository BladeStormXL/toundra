#pragma once

#include "engine/graphics/device/modern-programs/Frame.h"

class CGxTex;
class CImVector;

/** What the water is told of the second picture, all in one place: which height it is of, and how a point of the surface is found in it. */
struct MirrorReading {
    CGxTex* picture = nullptr;
    /// The view it was drawn with, from what is relative to the camera: ModernPrograms::WaterView::mirror.
    ModernPrograms::Matrix groundToView;
    /// Of the surface, in the world.
    float height = 0.0f;
    /// It is for the sheets of WaterDraw::SetMirroring, not for those of this height that reflect by their look.
    bool isOfAllWater = false;

    /// Whether a sheet between two heights is the surface it was drawn for.
    bool IsOf(float lowest, float highest) const;
};

/**
 * Draws the scene a second time, by the eye mirrored in a surface of the water, into a picture of its own: what that water mirrors
 * (ModernPrograms::WaterMirror::Scene).
 *
 * It runs for a view with a flat sheet that reflects (WaterDraw::FindReflecting) under the eye, for one height: the one that covers the
 * most of the screen. Any other view draws nothing more than before, and the picture is given back when none asked for it for a while. The
 * picture is whole before the first draw of the view itself, so the renderers, which know one view at a time, open that one after it.
 *
 * With reflectionAllWater every water may be that surface, the lakes, the rivers and that of the open groups of buildings, on the maps of the
 * older files too: MirrorHeight says at which height. The picture then has the grass, the particles and the ribbons of the view as well.
 *
 * It is turned left to right: the mirrored view is a plain turn so, and no triangle has its other face to the eye. The water finds a point
 * in it by the matrix it was drawn with.
 *
 * The player has it with modernWaterMirror, and waterDetail and reflectionMode at their highest; reflectionDownscale makes it smaller. On
 * the main thread.
 */
namespace MirrorDraw {

/** Once, with the other settings of the world. */
void Register();
/** Looks for the surface of the view, once its liquids are queued and before anything of it is drawn. */
void Find();
/**
 * Draws the picture where Find found a surface. Once the light, the fogs and the maps of the sun of the view are there.
 *
 * @param clear  what the view is cleared to
 */
void Draw(const CImVector& clear);
/// The picture of this frame, null without one.
const MirrorReading* Reading();
/// Gives the picture back.
void Close();

} // namespace MirrorDraw
