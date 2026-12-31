#include "game/spells/NewerProcedures.h"
#include <algorithm>
#include <cmath>
#include "game/data/db2/SpellVisualRows.h"
#include "game/data/records/SpellRec.h"
#include "game/data/records/SpellVisualKitRec.h"
#include "game/entities/effects/Effect_C.h"
#include "game/entities/effects/NewerTrails.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/objects/ObjectFade.h"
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
    if (row.type == SPELL_VISUAL_CHAR_PROC_NEWER_WEAPON_TRAIL) {
        return row.value[0] > 0.0f && row.value[0] < 1.0e6f && NewerTrails::Has(static_cast<uint32_t>(row.value[0]));
    }

    return Lasts(row) || row.type == SPELL_VISUAL_CHAR_PROC_WEAPON_TRAIL || row.type == SPELL_VISUAL_CHAR_PROC_FLASH_COLOR;
}

bool NewerProcedures::Lasts(const SpellProceduralEffectRow& row) {
    return row.type == SPELL_VISUAL_CHAR_PROC_COLOR_TINT || row.type == SPELL_VISUAL_CHAR_PROC_ALPHA || row.type == SPELL_VISUAL_CHAR_PROC_ITEM_VISUAL || row.type == SPELL_VISUAL_CHAR_PROC_FREEZE_ANIMATION;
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
        // The opacity that is left says whether the mount fades with its rider.
        const CEffect* left = Units::Effects(unit).m_auraEffects;
        unit->m_fade->m_skipMountAlpha = left && left->m_kitRec && (left->m_kitRec->m_flags & SpellVisualKitRec::KIT_FLAGS::SKIP_MOUNT_ALPHA);
        Units::ApplyModelFade(unit);
    }
}

void NewerProcedures::EndLeft(Unit unit) {
    if (Units::Effects(unit).m_procEffects || Units::Effects(unit).m_auraEffects) {
        NewerProcedures::End(unit, [](const CEffect& effect) { return effect.m_newerStarter && !ClntObjMgrObjectPtr(effect.m_newerStarter, TYPE_OBJECT, __FILE__, __LINE__); });
    }
}
