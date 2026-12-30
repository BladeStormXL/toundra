#include "game/spells/SpellDensity.h"
#include <cstdlib>
#include "engine/console/ConsoleVar.h"
#include "engine/console/IConsole.h"
#include "engine/console/Types.h"
#include "game/data/Tables.h"
#include "game/data/db2/MissileRows.h"
#include "game/data/db2/SpellVisualRows.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/objects/DynamicObjects.h"
#include "game/ui/framework/GameUI.h"

// See SpellDensity.h.

namespace {

using SpellDensity::Played;

CVar* s_setting;
CVar* s_faint;

/// Between the least and the most there is a number that is no choice.
bool Accept(CVar* cvar, const char*, const char* text, void*) {
    const long value = strtol(text, nullptr, 10);

    if (value == SpellDensity::SETTING_ESSENTIAL || value == SpellDensity::SETTING_REDUCED || value == SpellDensity::SETTING_EVERYTHING) {
        return true;
    }

    ConsolePrintf("%s is 1, 2 or 4.", cvar->m_key.m_str);
    return false;
}

bool IsEverything() {
    return !s_setting || s_setting->m_intValue >= SpellDensity::SETTING_EVERYTHING;
}

bool IsFiltered(WOWGUID caster) {
    if (!caster.IsPlayer()) {
        const DynamicObject area = DynamicObject::Find(caster);

        if (!area) {
            return false;
        }

        caster = area.Fields().m_caster;
    }

    return SpellDensity::IsOfGroup(caster, ClntObjMgrGetActivePlayer());
}

template <class Row>
Played Of(const Row& row) {
    const DensityFilter& filter = s_setting->m_intValue < SpellDensity::SETTING_REDUCED ? row.minimumFilter : row.reducedFilter;
    return SpellDensity::Decide(row.id, filter, filter.type == DensityFilter::TYPE_OTHER_ROW && g_table<Row>.Find(filter.param), s_faint->m_floatValue);
}

} // namespace

Played SpellDensity::Decide(uint32_t rowId, const DensityFilter& filter, bool isOther, float faint) {
    switch (filter.type) {
        case DensityFilter::TYPE_LESS_VISIBLE:
            return { rowId, faint };
        case DensityFilter::TYPE_LEFT_OUT:
            return { rowId, 0.0f };
        case DensityFilter::TYPE_OTHER_ROW:
            // The other one is not asked for its own filter.
            return isOther ? Played{ filter.param, 1.0f } : Played{ rowId, faint };
        default:
            return { rowId, 1.0f };
    }
}

bool SpellDensity::IsOfGroup(WOWGUID guid, WOWGUID oneself) {
    return guid.IsPlayer() && guid.m_guid != oneself.m_guid && CGGameUI::IsPartyMember(guid);
}

Played SpellDensity::OfKit(uint32_t kitId, WOWGUID caster) {
    if (IsEverything()) {
        return { kitId };
    }

    const SpellVisualKitRow* const kit = IsFiltered(caster) ? g_table<SpellVisualKitRow>.Find(kitId) : nullptr;
    return kit ? Of(*kit) : Played{ kitId };
}

Played SpellDensity::OfMissile(const SpellVisualMissileRow& missile, WOWGUID caster) {
    return IsEverything() || !IsFiltered(caster) ? Played{ missile.id } : Of(missile);
}

void SpellDensity::Register() {
    s_setting = CVar::Register("spellVisualDensityFilterSetting", "How much is seen of the spells of the other players of the group or raid, where the newer tables say what may go: 1 the essential, 2 less, 4 everything. From the next spell on", CVAR_FLAGS::CVAR_ARCHIVE, "4", Accept,
        CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(SETTING_ESSENTIAL, SETTING_EVERYTHING));
    s_faint = CVar::Register("spellVisualDensityFilterAlpha", "How much is seen of a spell that spellVisualDensityFilterSetting makes less visible (0.05-1). From the next spell on", CVAR_FLAGS::CVAR_ARCHIVE, "0.35", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Between(0.05f, 1.0f));
}
