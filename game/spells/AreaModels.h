#pragma once

#include <cstdint>
#include <functional>
#include <vector>
#include "engine/core/files/FileKey.h"
#include "engine/math/C3Vector.h"
#include "game/entities/objects/WGUID.h"

struct SpellVisualEventRow;

/**
 * Copies of a model that come down over an area: the blizzard and the rain of fire of the 3.3.5 visuals, the arrows of a newer one.
 *
 * Where. Each copy stands on the ground, or on the water, under a point of the area. Without a spacing the points are anywhere. With one
 * they are those of a grid of that step, turned and moved by chance, and at most one copy stands at each: a rain that does not last then
 * has one copy for each point, once.
 *
 * How long. A copy opens with its ANIM_STAND. One that has a life holds with its ANIM_EFFECT_HOLD, or opens again when it has none, until
 * the life is over; one without a life goes when it has opened. It goes with its ANIM_EFFECT_DECAY, when it has one. The copies of a rain
 * that lasts and has neither a rate nor a life stay until the rain ends.
 *
 * The setting spellEffectLevel makes a rain thinner. The place may be on a transport: all of it goes with it.
 *
 * Main thread.
 */
namespace AreaModels {

/** What started a rain. One without an event is ended by its number alone. */
struct Origin {
    const SpellVisualEventRow* event = nullptr;
    uint32_t spellId = 0;
    /// Who alone ends it.
    WOWGUID caster{};
    /// The object the event is on.
    WOWGUID holder{};
};

struct Asked {
    FileKey file;
    C3Vector place;         ///< the middle, seen from the transport when there is one
    WOWGUID transport{};
    float radius = 0.0f;
    float facing = 0.0f;
    float scale = 1.0f;
    float seen = 1.0f;      ///< how much of the copies is seen, 0 to 1
    float rate = 0.0f;      ///< how many come down in a second; 0: all at once
    float spacing = 0.0f;   ///< how far they are from one another; 0: anywhere
    uint32_t lifeMs = 0;    ///< 0: as long as the model says
    bool lasts = false;     ///< they come down until the rain is ended
    Origin origin;
};

/** Whether nothing would say when such a rain is over: it has a rate and no points, and does not last. */
bool HasNoEnd(const Asked& asked);

/** Starts a rain. @return its number for Stop, 0 when it has no end */
uint32_t Start(const Asked& asked);

/** Nothing more comes down; what is there goes by itself. A number of a rain that is over does nothing. */
void Stop(uint32_t rain);

/** Stops the lasting rains on an object that `isOver` picks. @return how many */
uint32_t End(WOWGUID holder, const std::function<bool(const Origin&)>& isOver);

/** Once a frame. */
void Tick();

/** Takes everything away at once. */
void Clear();

/** What there is of a rain, for checks. */
struct Shown {
    uint32_t rain = 0;
    FileKey file;
    uint32_t spellId = 0;
    size_t points = 0;     ///< of the grid; 0: anywhere
    uint32_t cameDown = 0; ///< all since the start
    size_t there = 0;
    bool isStopped = false;
    std::vector<C3Vector> places; ///< of the copies that are there
};

std::vector<Shown> All();

} // namespace AreaModels
