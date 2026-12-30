#pragma once

#include <vector>
#include "engine/graphics/device/modern-programs/ScreenFog.h"
#include "game/world/buildings/BuildingData.h"

/**
 * The bodies of fog of a newer map, which stand in the file <map>_fogs.wdt beside the list of its tiles. A map without the file, or with an
 * empty one, has none.
 */
namespace MapFogs {

/// A body as the file gives it, and from how far it is seen.
struct Body {
    ModernPrograms::FogBody fog;
    /// The distance from the eye to its box at which nothing is left of it.
    float seenTo = 0.0f;
    /// Over how much of the way before that it goes out.
    float fadeLength = 0.0f;
};

/**
 * How much of a body is left for an eye, from 1 to 0.
 *
 * Each body has its own reach: a small light is lost after some hundred yards while a bank of mist shows for a thousand. The distance is to
 * the box and not to its middle: files have boxes of 500 yards with a reach of 200. The straight line is the simplest that fits three pictures
 * of one light, another curve is not ruled out.
 *
 * @param eye in the space of the places of the bodies
 */
float ShareAt(const Body& body, const ModernPrograms::Vector3& eye);

/**
 * Reads a file of fogs: a chunk with a record for each body, and up to two more chunks for each, which name it by its number. A chunk that
 * names no body is left.
 *
 * @param report  the reason when the file was refused
 * @return the bodies with their places in the world; none for a file that was refused
 */
std::vector<Body> Read(Bytes file, ReadReport& report);

/// With the map: those of the one before are gone.
void Load(const char* mapPath, const char* mapName);
void Unload();

/// Those of the map that is loaded.
const std::vector<Body>& Bodies();
/// Changes with each map.
uint32_t Generation();

} // namespace MapFogs
