#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>
#include "engine/math/C3Vector.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/geometry/CAaBox.h"
#include "game/world/buildings/BuildingData.h"

/**
 * The models and the buildings of a tile of a newer map that are seen from far, as the last of its files lists them.
 *
 * It is the same list as the one of the full tile, less the small ones, and each object has the number it has there: the one that is near
 * and the one that is far are the same object.
 */

/** A model or a building, in the axes of the world. It is a line of a list that may have many thousands: 48 bytes. */
struct FarObject {
    /// Of `half`: the box may be this much larger than the one of the file, and is never smaller.
    static constexpr float BOX_STEP = 0.0625f;
    /// Of `scale`.
    static constexpr uint16_t SCALE_ONE = 1024;
    /// A model that is not longer than this goes away long before the full tiles end, near as it is: its list has none.
    static constexpr float LEAST_SIDE = 15.0f;

    C3Vector position;
    C3Vector centre;
    /// From the middle of its box to its sides, in steps of BOX_STEP.
    std::array<uint16_t, 3> half;
    uint16_t scale;
    /// x, y, z, w, of 32767.
    std::array<int16_t, 4> turn;
    uint32_t file;
    uint32_t uniqueId;

    CAaBox Box() const;
    /// Across its box, from corner to corner.
    float Size() const;
    float Scale() const { return static_cast<float>(this->scale) / static_cast<float>(SCALE_ONE); }
    /// From the axes of its file to the world.
    C44Matrix Placement() const;
};

static_assert(sizeof(FarObject) == 48);

struct FarObjects {
    /// Both by falling size: who looks for those that are large enough stops at the first that is not.
    std::vector<FarObject> models;
    std::vector<FarObject> buildings;

    size_t MemorySize() const { return sizeof(*this) + (this->models.capacity() + this->buildings.capacity()) * sizeof(FarObject); }
};

/**
 * Reads the file of a tile that says what is seen from far. Any thread may call it.
 *
 * A building that the server breaks and mends is left out: the map does not say in which state it is.
 *
 * @return  null when the file is refused; the report says why, and names what was left aside in a file that was read too
 */
std::unique_ptr<FarObjects> ReadFarObjects(Bytes file, ReadReport& report);
