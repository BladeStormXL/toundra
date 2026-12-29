#pragma once

#include <cstdint>
#include <span>

class CMapChunk;

/**
 * Has the grass and the flowers of the ground, on the maps of CMap::DrawsNewer, drawn with the programs of the player's files
 * (GrassRenderer.h): they take the light, the shadows and the fogs of the ground they stand on, the light of the lamps, and sway in the wind.
 *
 * On a map of the older files the plants stay those of CMapChunk::CreateDetailDoodads: the same models at the same places, turned and as
 * large as they are there. On a map of the newer files they are those its rows name (GroundPlants.h), when the player has these rows.
 *
 * A layer whose effect only the older rows have keeps the plants the game sets on it, and without the newer rows the whole map does.
 *
 * What a chunk has is kept by its place on the map, longer than its CDetailDoodadInst, which the game frees soon after it went out of view:
 * who turns around finds the plants there. Without memory for them the game draws the view of an older map as before; GrassRoom
 * says when the card is asked again, and how many plants are kept from then on.
 *
 * They are choices of the player, read each frame: groundEffectDensity and groundEffectDist as the
 * grass of the game has them, groundEffectFade, modernGrassFarDensity, modernGrassShadows, modernGrassLamps, modernGrassLampSize and
 * grassWind. Nothing waits: a view that is not ready has the grass of the game. On the main thread.
 *
 * Up to GROUND_PLANTS_NEAR the plants are those the settings name. Past it, up to half of the way the world is seen, there are fewer the farther
 * they are (GrassThinning), and the card is given no more of a chunk than it needs: more as the eye comes nearer. The chunks out there wait
 * for their turn. Without memory for all of them the farthest go first.
 */
namespace GrassDraw {

/** Once, with the other settings of the world. */
void Register();
/// Lets go of the models of the newer rows, before the scene of the models goes.
void Destroy();
/// Once the chunks of the map are gone.
void Unload();
/// The density, the distance or the rows changed: all plants are to be made again.
void Clear();
/// A new culling starts.
void StartView();
/// How far there is grass in this view: what groundEffectDist asks for, less where the world is not seen far enough or the card has no room for it.
float Distance();

/**
 * Whether these programs draw the grass of this frame, so that groundEffectDist and groundEffectDensity hold as they are. Else it is that of the
 * game, which goes no farther than CDetailDoodad::MOST_DIST and MOST_DENSITY. Found once a frame.
 */
bool IsTaken();

/**
 * For a chunk in view, near enough for grass: gives the view the plants the newer rows name for it.
 *
 * @return false when the game is to set plants on it first: where these rows are not used, or for a layer they do not know
 */
bool Keep(CMapChunk& chunk);
/// Draws the grass of the view, CSortTable::visDetailDoodadList. @return false when the game is to draw it
bool Draw();
/**
 * Draws the grass of the view the water mirrors, before that of the screen: the view and the targets are those of the device. It has the plants
 * the screen has set already and sets none. The lamps do not light them, as they do not light the mirrored ground.
 *
 * @param chunks  before the mirrored eye
 */
void DrawMirrored(std::span<CMapChunk* const> chunks);

/** What became of the last view. */
struct Counts {
    /// The chunks near enough for grass.
    uint32_t chunks = 0;
    /// Those whose plants are not there yet though they would be seen, and those far enough to have faded nearly out or to be thinned.
    uint32_t waiting = 0;
    uint32_t fadedWaiting = 0;
    /// The plants set in this frame.
    uint32_t set = 0;
    /// The game drew it.
    bool isFormer = false;
};

const Counts& LastView();

} // namespace GrassDraw
