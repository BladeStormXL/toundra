#pragma once

#include <cstdint>
#include "engine/math/C3Vector.h"

class CFrustum;
class CMapDoodadDef;
class CMapObjDef;

namespace DetailLevels {
struct Values;
}

/**
 * Draws the models and the buildings of a newer map past those of the full tiles, up to World::viewDistance or to where the fogs leave nothing of
 * them, as far as the ground goes there (CoarseGroundDraw.h).
 *
 * The full tiles have their own objects near the camera, and keep them. Past the distance they give up an object at, the same one is drawn here,
 * with the programs, the level of detail and the share of the near one at that distance, so that nothing shows where one becomes the other.
 * Before that distance an object is drawn here too, for as long as the full tiles do not have it ready: never both, and never neither.
 *
 * What is far stands still: no bones move, nothing shines, sounds, casts a shadow or can be clicked, and there is no object of the world for
 * it. Models are drawn by their file, many at once, and buildings from the outside, at their coarsest level.
 *
 * For the view of the screen alone: what the water mirrors and the maps of the shadows end where they did. On a map without such files, and
 * with a view distance that ends with the full tiles, nothing is read, kept or drawn, and the client does what it did.
 *
 * On the main thread; the choice of what is seen is made on the job threads.
 */
namespace FarObjectsDraw {

/** Once a frame, after CoarseGroundDraw::Update. */
void Update(const C3Vector& eye);
/** The map is closed. */
void Unload();
/** The view of the screen has far objects now. */
bool IsDrawn();

/// Whether a model of the full tiles is drawn here from the end of its class on (CWorldView::s_fadeDistSqr): it has not to fade before.
bool GoesOnFor(const CMapDoodadDef& doodad);
/// Whether a building of the full tiles that is not ready has another in its place in this view: its outside is not to be drawn.
bool StandsFor(const CMapObjDef& building);
/// Whether a building of the low detail of the map is drawn here, with its own materials: it is not to be drawn in one colour too.
bool Replaces(const CMapObjDef& building);

/** The culling of the view starts: nothing is seen yet. */
void StartView();
/**
 * Finds what the view shows, in the culling, once its occluders are there.
 *
 * @param nearer  up to the far end of the projection
 * @param beyond  of the part past it (CWorldScene::BuildHorizonProjection)
 * @param linesPerYard  as for DetailLevels::ShareSeen
 */
void Cull(CFrustum& nearer, CFrustum& beyond, const DetailLevels::Values& details, float linesPerYard);
/** Draws what stands in for objects of the full tiles, once the solid buildings of the view are drawn. */
void DrawNearer();
/** Draws the rest, once the far ground is drawn, and looks how far the fogs let the next frame see. */
void DrawBeyond();

/** Of the last view. */
struct Counts {
    /// In the part up to the far end of the projection, and past it.
    uint32_t models[2] = {};
    uint32_t buildings[2] = {};
    uint64_t triangles[2] = {};
    uint32_t draws = 0;
    /// Files that are there, and that are on their way.
    uint32_t files = 0;
    uint32_t waiting = 0;
    /// Seen, but their file is not ready.
    uint32_t missing = 0;
    /// In yards, how far they are drawn.
    float reach = 0.0f;
};

const Counts& LastView();

/** For the tools: false has the client do what it does on a map without such files. */
void SetEnabled(bool enabled);

} // namespace FarObjectsDraw
