#pragma once

class BuildingScene;

/**
 * Has the prepass and the passes over the screen drawn on the maps of CMap::DrawsNewer (ScreenPassRenderer.h): the occlusion of the
 * corners, the mask of the shadows and the picture of the lamps, which the programs of the player's files read for the ground and the
 * solid surfaces of the buildings.
 *
 * What the programs of the game draw on such a map, a group of a building, a model or a chunk of ground, is not in the prepass. It reads no
 * picture of the passes, and where it is the nearest thing these hold what is behind it or that nothing is there: it is neither darkened by
 * what it hides nor does it darken what is beside it, and mist does not fade against it.
 *
 * They are choices of the player, read each frame: ssao, ssaoStrength and those of assao for the occlusion, shadowMode (0 for no shadow of
 * the sun on the ground and the walls, with the passes or without) and shadowBlendCascades, localLights (0 for no lamp but that of
 * the player) and lightBufferPacked for the picture of the lamps, prepassModels for the models in the prepass, DepthBasedOpacity for what fades against the depth of the prepass,
 * and prepassDepthEqual for how the colours are tested after the prepass. Where there is a lamp there is the picture
 * of the lamps.
 *
 * With all three passes off the prepass is drawn all the same, for the card to work out the colours of what is seen alone. The view is
 * drawn as without it: there is then no depth for DepthBasedOpacity to fade anything against.
 *
 * On a map the programs of the game draw, in a view that is a part of the target, or without the programs, nothing is asked of the device.
 * On the main thread.
 */
namespace ScreenPassDraw {

/** Once, with the other settings of the world. */
void Register();

/// Whether the next view may have a prepass with models in it: they are then to be culled before the ground is drawn.
bool AsksForModels();
/// The same, and the view before had its depth: the next one then most likely has it too, whatever DepthBasedOpacity says.
bool ExpectsDepth();

/**
 * Before the ground of a view is made ready: asks the device whether the prepass is drawn for it, with the passes the settings want.
 *
 * @return true when it is: the colours of the ground and the buildings wait for Draw
 */
bool Open();
/// Open said yes for the view being drawn.
bool IsOpen();
/// The setting shadowMode: whether the programs of the player's files give the ground and the walls the shadow of the sun, by the mask or
/// without it.
bool ShowsSunShadows();
/// The setting localLights: whether the lamps of the map give light. That of the player has its own (PlayerLamp).
bool ShowsLamps();
/// The setting maxLightDist, in yards: how far the lists of the lamps go (ModernPrograms::LightCells::farthest).
float LampDistance();
/// After an Open that said yes: a pass is drawn after the prepass, which is there for the depth of the colours alone otherwise.
bool HasPasses();
/// The settings ask for the occlusion.
bool HasOcclusion();
/// The setting prepassModels: the models drawn by the programs of the player's files give their depth and normal to the prepass.
bool HasModels();
/// What was in the prepass is drawn where its depth is equal.
bool TestsDepthEqual();

/**
 * Opens the prepass, with the ground in it. The caller draws the rest of it, then calls End.
 *
 * @return false without a prepass: there are no passes in this frame either
 */
bool Begin();
/** Closes the prepass and draws the passes there are, for the view and the light of a scene. */
void End(BuildingScene& scene);
/** The view is drawn, or will not be. */
void Close();

} // namespace ScreenPassDraw
