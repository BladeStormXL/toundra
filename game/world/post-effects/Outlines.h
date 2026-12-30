#pragma once

class CBoundingBox;
struct WOWGUID;

/**
 * The lines around what the pointer is over, the target, and what can be looted or used, by the programs of the player's files
 * (OutlineRenderer.h), and the two that show the player's own character.
 *
 * Choices of the player, read each frame: OutlineEngineMode (0 none, 1, 2 where two things meet the nearer one keeps its line), which
 * graphicsOutlineMode gives; how long a line fades; findYourselfModeOutline and occludedSilhouettePlayer. Without a line nothing is drawn, no
 * memory is taken, and no other object is looked at.
 */
namespace Outlines {

/** Once, with the other settings of the world. */
void Register();

/**
 * This object can be looted or used from now on. It is forgotten once it is no longer so, by its own fields. Again for one that is known: nothing
 * happens.
 */
void AddUsable(const WOWGUID& guid);

/**
 * Whether what the pointer is over and the target are marked by a line: the setting asks for lines, and they can be drawn. Otherwise the model
 * itself is lit up (CGObject_C::ShowHighlightType).
 */
bool AreShown();

/**
 * Draws the lines of this frame over the world: once its picture is that of the window, before the names that are drawn after it and the
 * interface.
 *
 * @param viewport  the one the world was drawn in. That of now is the same afterwards
 */
void Draw(const CBoundingBox& viewport);

} // namespace Outlines
