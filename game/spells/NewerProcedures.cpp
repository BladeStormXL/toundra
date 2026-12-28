#include "game/spells/NewerProcedures.h"
#include <algorithm>
#include <cmath>
#include "game/data/db2/SpellVisualRows.h"
#include "game/entities/effects/Effect_C.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitEffects.h"
#include "game/entities/units/UnitFrame.h"
#include "game/entities/units/UnitState.h"
#include "game/entities/units/UnitWeapons.h"

/// Ends those of a list that `isOver` picks, and says whether there was one.
static bool EndIn(CEffect* effect, const std::function<bool(const CEffect&)>& isOver) {
    bool ended = false;

    while (effect) {
        CEffect* next = effect->m_next;

        if (effect->m_newerEvent && isOver(*effect)) {
            effect->Release();
            ended = true;
        }

        effect = next;
    }

    return ended;
}

bool NewerProcedures::Plays(const SpellProceduralEffectRow& row) {
    return Lasts(row) || row.type == SPELL_VISUAL_CHAR_PROC_WEAPON_TRAIL || row.type == SPELL_VISUAL_CHAR_PROC_FLASH_COLOR;
}

bool NewerProcedures::Lasts(const SpellProceduralEffectRow& row) {
    return row.type == SPELL_VISUAL_CHAR_PROC_COLOR_TINT || row.type == SPELL_VISUAL_CHAR_PROC_ALPHA;
}

void NewerProcedures::Show(Unit unit, const SpellRec* spell, const SpellProceduralEffectRow& row, UnitProcedure procedure) {
    if (!Plays(row)) {
        return;
    }

    procedure.type = static_cast<SPELL_VISUAL_CHAR_PROC>(row.type);
    // The rows hold numbers that mean nothing where their kind reads none: each has to fit a whole number.
    std::transform(std::begin(row.value), std::end(row.value), std::begin(procedure.value), [](float value) { return std::isfinite(value) ? std::clamp(value, -1.0e6f, 1.0e9f) : 0.0f; });
    Units::ShowProcedure(unit, spell, procedure);

    if (uint32_t& duration = unit.State().m_weapons.m_pendingWeaponTrailDuration) {
        Units::UpdateWeaponTrails(unit, &unit.State().m_weapons.m_pendingWeaponTrailColor, duration);
        duration = 0;
    }
}

void NewerProcedures::End(Unit unit, const std::function<bool(const CEffect&)>& isOver) {
    EndIn(Units::Effects(unit).m_procEffects, isOver);

    if (EndIn(Units::Effects(unit).m_auraEffects, isOver)) {
        Units::ApplyModelFade(unit);
    }
}
