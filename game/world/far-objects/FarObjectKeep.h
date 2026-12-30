#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/math/C3Vector.h"
#include "game/world/far-objects/FarObjectTiles.h"

/**
 * Keeps the far objects of the tiles around the camera (FarObjectTiles), for who draws them.
 *
 * Nothing is opened, read or kept with a reach of nothing, nor on a map whose file does not name the files of its tiles by number. A tile
 * without such a file, or whose file is refused, has no far object.
 *
 * The files are read and checked by the job threads, and no frame waits for one. All the rest is for the main thread.
 */
namespace FarObjectKeep {

/**
 * Asks for the tiles that come within the reach, the nearest first, takes those that were read, and drops those that are a tile farther than
 * the reach. Once a frame.
 *
 * @param reach  in yards over the ground, from the eye to the nearest place of a tile; less than 0 for nothing: all of it is dropped
 */
void Update(const C3Vector& eye, float reach);

/** The map is closed: everything goes. */
void Unload();

/// Good until the next Update or Unload.
std::span<const FarObjectTiles::Tile> Tiles();
/// Whether a tile that is there lists a model with this number.
bool HasModel(uint32_t uniqueId);
/// The building with this number, null when no tile that is there lists it. As good as Tiles.
const FarObject* FindBuilding(uint32_t uniqueId);

struct Counts {
    uint32_t tiles = 0;
    uint32_t waiting = 0;
    size_t bytes = 0;
};

Counts Count();

} // namespace FarObjectKeep
