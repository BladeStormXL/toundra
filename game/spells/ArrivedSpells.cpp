#include "game/spells/ArrivedSpells.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/players/Player.h"
#include "game/entities/players/PlayerSpells.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitAuras.h"
#include "game/ui/abilities/SpellBookFrame.h"
#include "game/ui/action-bars/ActionBarFrame.h"
#include "game/ui/tooltips/Tooltip.h"

static int32_t ShowAuras(WOWGUID guid, void* param) {
    if (Unit unit = Unit::Find(guid)) {
        Units::OnSpellsArrived(unit, *static_cast<const std::span<const int32_t>*>(param));
    }

    return 1;
}

void ArrivedSpells::Show(std::span<const int32_t> spells) {
    if (!ClntObjMgrGetCurrent()) {
        return;
    }

    // The buttons after the spells, the usable ones of which the player must know.
    if (Player player = ClntObjMgrGetActivePlayerObj()) {
        Players::OnSpellsArrived(player, spells);
        CGSpellBook::OnPetSpellsArrived(spells);
        CGActionBar::OnSpellsArrived(spells);
    }

    ClntObjMgrEnumVisibleObjects(ShowAuras, &spells);
    CGSpellBook::UpdateUsable();
    CGTooltip::OnSpellsArrived(spells);
}

void ArrivedSpells::Forget(std::span<const int32_t> spells) {
    if (ClntObjMgrGetCurrent()) {
        CGActionBar::OnSpellsRefused(Players::ForgetAwaitedSpells(spells));
    }
}
