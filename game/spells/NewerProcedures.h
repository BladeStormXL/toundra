#pragma once

#include <functional>

class CEffect;
class SpellRec;
class Unit;
struct SpellProceduralEffectRow;
struct UnitProcedure;

/**
 * The procedures of a newer kit. Their kinds and their values are those of the procedures of a 3.3.5 kit, and the unit
 * shows them with the same code (Units::ShowProcedure): the tint, the flash of colour, the opacity and the trail of
 * the weapons, the pose that is held. One kind no 3.3.5 kit has: the trails of the newer tables (NewerTrails.h). The chains
 * (NewerChains.h) and the light over a body (MaterialEffects.h) are not among them. A tint and an opacity last until
 * the event that started their kit ends.
 */
namespace NewerProcedures {

/// Whether the client plays procedures of this kind for a newer kit.
bool Plays(const SpellProceduralEffectRow& row);

/// Whether it has no end of its own: a tint, an opacity, the look of an item and a pose that is held.
bool Lasts(const SpellProceduralEffectRow& row);

/**
 * Shows the procedure of a row on the unit, once the animation of its kit was asked for: a trail is drawn at once.
 *
 * @param procedure  what started it and the flags of its kit; the rest is taken from the row
 */
void Show(Unit unit, const SpellRec* spell, const SpellProceduralEffectRow& row, UnitProcedure procedure);

/** Ends the tints and the opacities of newer kits on the unit that `isOver` picks. */
void End(Unit unit, const std::function<bool(const CEffect&)>& isOver);

/** Once a frame: ends those whose starter (UnitProcedure::starter) is no longer there to end them. */
void EndLeft(Unit unit);

} // namespace NewerProcedures
