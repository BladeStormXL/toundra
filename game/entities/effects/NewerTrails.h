#pragma once

#include <cstdint>
#include <functional>
#include <vector>
#include "game/entities/objects/WGUID.h"

class CM2Scene;
class Unit;
struct SpellVisualEventRow;

/**
 * The trails the weapons of a unit leave by the rows of the newer tables (WeaponTrailRows.h): a strip of one to three textures along the
 * way the weapon took, in place of the plain colour of a 3.3.5 trail (WTOBJECT.h). Both follow the same two models of the hands.
 *
 * A spell names a trail. The rows of WeaponTrailParam say how it is drawn: one row is one strip, and a trail with several strikes has a
 * row for each. A trail without such rows is a look alone. Its times and its hands are then those of the trail the strike itself has:
 * WeaponTrailModelDef names one for an animation and the model that plays it. Such a look waits for the next animation that has one.
 *
 * A strip takes the two ends of the weapon while its time runs. What it has taken stays where it is in the world and goes at the end of
 * its life. Its first texture coordinate goes from 0 at the weapon to 1 at the end of that life, its second from 0 at the top of the
 * weapon to 1 at the bottom.
 *
 * When the event that started a trail ends, what has not begun of it never does: the strips whose time is still to come, and a look that
 * waits. A strip that has begun runs its time and fades as if nothing had ended.
 */
namespace NewerTrails {

/// The setting of the trails in the console and in the file of the settings.
void RegisterSettings();

/// Whether there is a trail of this number the client can draw: one with a texture. One that is a model alone is not drawn.
bool Has(uint32_t trail);

/** What started a trail. One without an event is ended by nothing. */
struct Origin {
    const SpellVisualEventRow* event = nullptr;
    uint32_t spellId = 0;
    /// Who alone ends it.
    WOWGUID caster{};
};

/// Shows a trail on the weapons of a unit from now on.
void Show(Unit unit, uint32_t trail, const Origin& origin = {});

/// Drops what has not begun of the trails of a unit that `isOver` picks. @return how many strips and looks
uint32_t End(WOWGUID unit, const std::function<bool(const Origin&)>& isOver);

/// Once a frame, when the models of the scene are posed and drawn: takes the places of the weapons, and draws all strips.
void Draw(const CM2Scene& scene);

/// Forgets all of them.
void Clear();

/** What a unit shows. */
struct Shown {
    uint32_t trail = 0;
    /// 0: the main hand, 1: the off hand.
    uint32_t hand = 0;
    /// No animation has given it its times yet: it has no hand either.
    bool waits = false;
    /// Its time has not come yet.
    bool isAhead = false;
    size_t edges = 0;
    /// The frames it was drawn in, by the programs of the newer ribbons or by those of the stock effects.
    uint32_t frames = 0;
};

std::vector<Shown> ShownOn(WOWGUID unit);

} // namespace NewerTrails
