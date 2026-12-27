#pragma once

#include <array>
#include <optional>
#include "engine/graphics/device/SunRaysRenderer.h"

class C44Matrix;
class CGxTex;
class CImVector;

/**
 * Has the glare of the sun drawn with its rays (SunRaysRenderer.h) on the maps of CMap::DrawsNewer, by the choice of the player, sunShafts.
 * It takes the glare from the day and night code, which keeps its own for all the rest: another map, a player without these programs, and while
 * they are on their way. On the main thread.
 */
namespace SunRayDraw {

/** Once, with the other settings of the world. */
void Register();

/** The rays of the view that is drawn now. */
struct Rays {
    ModernPrograms::SunRaySettings settings;
    ModernPrograms::SunRayValues values;
    ModernPrograms::SunRayChoice choice;
};

/// Nothing: the glare is the plain one. A choice that draws nothing is one of a sun whose rays have faded out of the picture.
std::optional<Rays> Choose();

/** The glare as the day and night code has it. */
struct Glare {
    /// Its square, 1 wide, two triangles as a strip.
    const std::array<ModernPrograms::Vector3, 4>& corners;
    const std::array<ModernPrograms::Vector2, 4>& texels;
    /// From the corners to the world around the eye.
    const C44Matrix& world;
    const CImVector& colour;
    /// In place of the alpha of the colour, 0 to 1.
    float alpha = 0.0f;
    CGxTex* texture = nullptr;
};

/// @return false when nothing was drawn: the plain glare is then to be
bool Draw(const Rays& rays, const Glare& glare);

} // namespace SunRayDraw
