#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include "engine/math/C3Vector.h"
#include "engine/math/C44Matrix.h"
#include "game/entities/objects/WGUID.h"
#include "game/entities/units/Unit.h"

struct ModelAnimation;

/**
 * Models that stand in the world for show, each with the look of a creature: on a point of a unit, which they follow, or where they are
 * placed. Nothing can target, touch or hear them.
 *
 * Each is a model of the scene of the world of its own, never one attached to the body of its unit: for each picture its place is worked out
 * from the point of the body the unit has then. So a unit may change its body, its mount or its shape, and nothing has to be moved over.
 *
 * What belongs to a unit has its size and its opacity, is not drawn while the body is not, and goes with the unit.
 *
 * The numbers are given by who adds. Main thread.
 */
namespace WorldModels {

/** A place in the world: turned by `yaw` around z, then by `pitch`, the front down, then by `roll`, the left side up. */
struct Place {
    C3Vector position{ 0.0f, 0.0f, 0.0f };
    float yaw = 0.0f;
    float pitch = 0.0f;
    float roll = 0.0f;

    C44Matrix Matrix(float scale) const;
    /** That of a matrix, without its size. Of two sides that are mirrored the turn is that of the front. */
    static Place Of(const C44Matrix& matrix);
};

/** What a unit is in this picture. */
struct UnitLook {
    C3Vector feet{ 0.0f, 0.0f, 0.0f };
    float yaw = 0.0f;
    float height = 0.0f;  ///< of its body, 0 while it is not read
    float scale = 1.0f;   ///< of its body, whatever it sits on
    float opacity = 0.0f; ///< 0 while its body is not drawn, though nothing but the edge of the picture hides it
};

enum class PointAnswer { Found, NotLoaded, Missing, Unseen };

struct State {
    enum class What { Loading, Ready, Never };

    What what = What::Loading;
    bool isSeated = false;
    bool hasNoSeat = false;
    bool isEnded = false;
    bool isDrawn = false;
    uint32_t animation = 0;
};

/** How many there are, of all units and of none, and of one unit. */
size_t Count();
size_t CountOf(WOWGUID unit);
bool Has(uint64_t number);
/** The unit of a model, none for one that belongs to none. */
WOWGUID UnitOf(uint64_t number);

/** Whether a creature can have this look, and has a model then. */
bool HasLook(uint32_t display);
/** Drawn from the next picture on, once it has a place. */
void Add(uint64_t number, WOWGUID unit, uint32_t display, float scale);
void Remove(uint64_t number);
/** On a point of its unit. `away` is along the axes of the point, and grows with the unit. */
void Seat(uint64_t number, uint32_t point, const C3Vector& away);
void Put(uint64_t number, const Place& place);
void SetOpacity(uint64_t number, float opacity);
void Animate(uint64_t number, const ModelAnimation& animation);

struct Length {
    PointAnswer answer; ///< never Unseen
    uint32_t ms = 0;
};

/** How long an animation of the model itself is. */
Length LengthOf(uint64_t number, uint16_t animation, uint32_t variation);
State StateOf(uint64_t number);

/** Where a point of the body of a unit is: in the picture that is being made inside the function of SetBeforeDrawn, else in the last one. */
PointAnswer FindPoint(const Unit& unit, uint32_t point, Place& place);
UnitLook LookOf(const Unit& unit);

/**
 * The function called for each picture of the world, when all that is drawn in it is in its place and nothing has a pose yet. What it says of
 * a model is in that picture. Null for none.
 */
void SetBeforeDrawn(void (*fn)());

/** Once a frame, when nothing is being drawn: makes, places on the map and releases. */
void Tick();
/** The client does not have this object any more. */
void UnitLeft(WOWGUID unit);
/** Takes everything away. */
void Clear();

} // namespace WorldModels
