#include "game/entities/units/UnitAuras.h"
#include <algorithm>
#include <cstdint>
#include <ranges>
#include <cstring>
#include <malloc.h>
#include <windows.h>
#include "engine/base/BitField.h"
#include "engine/base/CDataStore.h"
#include "engine/models/data/ModelData.h"
#include "engine/platform/TimeManager.h"
#include "engine/storm/storm.h"
#include "engine/storm/stpl.h"
#include "engine/ui/script/FrameScript.h"
#include "game/data/Tables.h"
#include "game/data/records/SpellDispelTypeRec.h"
#include "game/data/records/SpellRec.h"
#include "game/data/records/SpellVisualKitRec.h"
#include "game/data/records/SpellVisualRec.h"
#include "game/ecs/Ecs.h"
#include "game/entities/effects/Effect_C.h"
#include "game/entities/effects/Missile_C.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/objects/ObjectFade.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/objects/WGUID.h"
#include "game/entities/players/Player.h"
#include "game/entities/players/PlayerSpells.h"
#include "game/entities/players/PlayerState.h"
#include "game/entities/players/Players.h"
#include "game/entities/units/AuraData.h"
#include "game/entities/units/Types.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitAnimation.h"
#include "game/entities/units/UnitCast.h"
#include "game/entities/units/UnitCombatLog_C.h"
#include "game/entities/units/UnitEffects.h"
#include "game/entities/units/UnitMount.h"
#include "game/entities/units/UnitReactions.h"
#include "game/entities/units/UnitReplacedAnims.h"
#include "game/entities/units/UnitSpellRules.h"
#include "game/entities/units/UnitState.h"
#include "game/entities/units/UnitWeapons.h"
#include "game/entities/units/Units.h"
#include "game/extensions/Tables.h"
#include "game/network/Types.h"
#include "game/spells/ArrivedSpells.h"
#include "game/spells/NewerVisuals.h"
#include "game/spells/Spell.h"
#include "game/spells/SpellEnums.h"
#include "game/spells/Spell_C.h"
#include "game/ui/abilities/SpellBookFrame.h"
#include "game/ui/action-bars/ActionBarFrame.h"
#include "game/ui/character/StableInfo.h"
#include "game/ui/framework/GameUI.h"
#include "game/ui/framework/ScriptEvents.h"
#include "game/ui/framework/WorldFrame.h"
#include "game/ui/map/MinimapFrame.h"
#include "game/ui/pvp/BattlefieldInfo.h"
#include "game/world/camera/Camera.h"
#include "game/world/time/FrameTime.h"

uint32_t Units::GetAuraCount(Unit unit) {
    return unit.State().m_auras ? unit.State().m_auras->m_data.Count() : 0;
}

// A unit that never had a slot has no array to read; what is asked of it is an empty slot.
const AuraData& Units::AuraAt(Unit unit, uint32_t index) {
    static const AuraData s_empty = {};
    return unit.State().m_auras ? unit.State().m_auras->m_data[index] : s_empty;
}

int32_t Units::GetAuraSpellId(Unit unit, uint32_t index) {
    return Units::AuraAt(unit, index).m_spellId;
}

AuraData* Units::GetAura(Unit unit, uint32_t index) {
    if (index >= Units::GetAuraCount(unit)) {
        return nullptr;
    }

    return &unit.State().m_auras->m_data[index];
}

uint8_t Units::GetAuraFlags(Unit unit, uint32_t index) {
    return Units::AuraAt(unit, index).m_flags;
}

uint64_t Units::GetAuraCaster(Unit unit, uint32_t index) {
    const WOWGUID& creator = Units::AuraAt(unit, index).m_creator;
    return creator.m_guid;
}

bool Units::HasAuraBySpellId(Unit unit, int32_t spellId) {
    uint32_t count = Units::GetAuraCount(unit);

    for (uint32_t i = 0; i < count; i++) {
        if (unit.State().m_auras->m_data[i].m_spellId == spellId) {
            return true;
        }
    }

    return false;
}

bool Units::HasAuraActive(Unit unit, int32_t spellId) {
    uint32_t count = Units::GetAuraCount(unit);

    for (uint32_t i = 0; i < count; i++) {
        AuraData* aura = Units::GetAura(unit, i);

        if (aura->m_spellId == spellId && aura->IsActive()) {
            return true;
        }
    }

    return false;
}

int32_t Units::GetAuraIndex(Unit unit, int32_t spellId) {
    uint32_t count = Units::GetAuraCount(unit);

    for (uint32_t i = 0; i < count; i++) {
        if (unit.State().m_auras->m_data[i].m_spellId == spellId) {
            return i;
        }
    }

    return -1;
}

void Units::UpdateAuraEffectMask(Unit unit) {
    auto& mask = unit.State().m_auraEffectMask;
    mask.reset();

    for (uint32_t i = 0; i < Units::GetAuraCount(unit); i++) {
        AuraData* aura = Units::GetAura(unit, i);
        const SpellRec* spell = g_table<SpellRec>.Find(aura->m_spellId);

        if (!spell) {
            continue;
        }

        for (uint32_t effect = 0; effect < spell->Effects().size(); effect++) {
            const auto kind = static_cast<uint32_t>(spell->Effect(effect).aura);

            if (aura->HasEffect(effect) && kind < mask.size()) {
                mask.set(kind);
            }
        }
    }
}

bool Units::HasAuraEffect(Unit unit, SPELL_AURA auraType) {
    const auto& mask = unit.State().m_auraEffectMask;
    const auto kind = static_cast<uint32_t>(auraType);
    return kind < mask.size() && mask[kind];
}

uint8_t Units::GetAuraLevel(Unit unit, uint32_t index) {
    return Units::AuraAt(unit, index).m_level;
}

uint8_t Units::GetAuraStackCount(Unit unit, uint32_t index) {
    return Units::AuraAt(unit, index).m_stackCount;
}

BOOL Packet_AuraUpdate(void* param, NETMESSAGE msgId, uint32_t time, CDataStore* msg) {
    SmartGUID guid;
    *msg >> guid;
    Unit unit = Unit::Find(guid);

    if (!unit) {
        msg->m_read = msg->m_size;
        return FALSE;
    }

    Units::OnAuraUpdate(unit, msg, msgId == SMSG_AURA_UPDATE_ALL);
    return TRUE;
}

void AuraData::Unpack(Unit unit, uint32_t time, CDataStore* msg) {
    msg->Get(reinterpret_cast<uint32_t&>(this->m_spellId));

    if (!this->m_spellId) {
        return;
    }

    msg->Get(this->m_flags);
    msg->Get(this->m_level);
    msg->Get(this->m_stackCount);

    // The effects above the third have no bit in the flags: a mask of all of them follows.
    if (this->m_flags & AURA_FLAG_EFFECTS_FOLLOW) {
        this->m_effects = 0;
        msg->Get(this->m_effects);
    } else {
        this->m_effects = this->m_flags & AURA_FLAG_EFFECT_MASK;
    }

    SmartGUID creator;

    if (this->m_flags & AURA_FLAG_SELF_CAST) {
        creator.m_guid = unit->m_obj->m_guid.m_guid;
    } else {
        *msg >> creator;
    }

    this->m_creator = creator;

    if (!(this->m_flags & AURA_FLAG_HAS_DURATION)) {
        this->m_duration = 0;
        this->m_endTime = 0;
        return;
    }

    msg->Get(reinterpret_cast<uint32_t&>(this->m_duration));
    uint32_t remaining;
    msg->Get(remaining);
    this->m_endTime = remaining + time;

    if (!this->m_endTime) {
        this->m_endTime = 1;
    }
}

// The box of the slots is made with the first slot, and stays to the end of the unit: the number of slots never
// goes down, and an emptied slot keeps what it held but its spell. The entity of the unit owns the box when there is
// one; a unit without entity frees it itself.
void Units::MakeAuras(Unit unit) {
    unit.State().m_auras = new UnitAuras();

    if (unit->m_entity) {
        bool attached = Ecs::BoxAttach(unit->m_entity, Ecs::BOX_AURAS, unit.State().m_auras);
        STORM_ASSERT(attached);
        static_cast<void>(attached);
    }
}

void Units::AddAuraSlot(Unit unit, uint8_t slot) {
    uint32_t count = Units::GetAuraCount(unit);

    if (count > slot) {
        return;
    }

    if (!unit.State().m_auras) {
        Units::MakeAuras(unit);
    }

    unit.State().m_auras->m_data.SetCount(slot + 1);

    // A new slot holds no spell, and nothing of what its memory held before.
    for (uint32_t i = count; i <= slot; i++) {
        unit.State().m_auras->m_data[i] = AuraData{};
    }

    for (uint32_t j = 0; j < sizeof(unit.State().m_auras->m_sorted) / sizeof(unit.State().m_auras->m_sorted[0]); j++) {
        unit.State().m_auras->m_sorted[j].SetCount(slot + 1);

        for (uint32_t i = count; i <= slot; i++) {
            unit.State().m_auras->m_sorted[j][i].m_auraIndex = 256;
            unit.State().m_auras->m_sorted[j][i].m_spellId = 0;
        }
    }

    unit.State().m_auras->m_handItemSpellIds.SetCount(slot + 1);
    unit.State().m_auras->m_shownCreators.SetCount(slot + 1);

    for (uint32_t i = count; i <= slot; i++) {
        unit.State().m_auras->m_handItemSpellIds[i] = 0;
        unit.State().m_auras->m_shownCreators[i] = WOWGUID();
    }
}

void Units::OnAuraUpdate(Unit unit, CDataStore* msg, bool updateAll) {
    uint32_t time = OsGetAsyncTimeMs();
    uint32_t oldCount = Units::GetAuraCount(unit);
    AuraData* oldAuras = static_cast<AuraData*>(alloca(sizeof(AuraData) * oldCount));
    uint8_t updated[256];

    if (oldCount) {
        memcpy(oldAuras, &unit.State().m_auras->m_data[0], sizeof(AuraData) * oldCount);
    }

    if (updateAll) {
        if (oldCount) {
            memset(&unit.State().m_auras->m_data[0], 0, sizeof(AuraData) * oldCount);
        }

        memset(updated, 1, sizeof(updated));
    } else {
        memset(updated, 0, sizeof(updated));
    }

    while (msg->remaining()) {
        uint8_t slot;
        msg->Get(slot);
        updated[slot] = 1;
        Units::AddAuraSlot(unit, slot);
        unit.State().m_auras->m_data[slot].Unpack(unit, time, msg);
    }

    unit.State().m_clientFlags &= ~UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_SORTED_AURAS_VALID;
    Units::UpdateAuraEffectMask(unit);
    const bool replacesAnims = Units::UpdateReplacementSets(unit);
    // The auras are whole here, and no script has heard of the message yet.
    Ecs::AurasChanged(unit->m_entity);
    bool changed = false;

    for (uint32_t i = 0; i < oldCount; i++) {
        if (!updated[i]) {
            continue;
        }

        int32_t oldSpellId = oldAuras[i].m_spellId;
        int32_t spellId = unit.State().m_auras->m_data[i].m_spellId;
        bool wasActive = oldSpellId && oldAuras[i].IsActive();
        bool stillActive = oldSpellId == spellId && unit.State().m_auras->m_data[i].IsActive();

        if ((wasActive && !stillActive) || !spellId) {
            if (updateAll) {
                const SpellRec* spell = g_table<SpellRec>.Find(oldSpellId);

                if (spell) {
                    Units::RemoveAuraEffect(unit, i, spell);
                }
            } else {
                Units::OnAuraRemoved(unit, i, oldAuras[i].m_flags >> AURA_HARMFUL_FLAG_SHIFT, &oldAuras[i], oldSpellId);
                changed = true;
            }
        }
    }

    for (uint32_t i = 0; i < Units::GetAuraCount(unit); i++) {
        if (!updated[i]) {
            continue;
        }

        bool hadOld = i < oldCount;
        int32_t oldSpellId = hadOld ? oldAuras[i].m_spellId : 0;
        AuraData& aura = unit.State().m_auras->m_data[i];
        int32_t spellId = aura.m_spellId;
        bool same = oldSpellId == spellId && hadOld && oldAuras[i].IsActive();

        if (!spellId || !aura.IsActive()) {
            continue;
        }

        if (updateAll) {
            const SpellRec* spell = g_table<SpellRec>.Find(spellId);

            if (spell) {
                Units::AddAuraEffect(unit, i, spell);
            }

            if (Units::IsActivePlayer(unit)) {
                CGActionBar::OnAuraChanged(spellId);

                if (CGSpellBook::IsTrackingSpell(spellId)) {
                    CGMinimapFrame::SetTrackingSpell(spellId);
                }
            }
        } else if (!same) {
            Units::OnAuraAdded(unit, i, aura.m_flags >> AURA_HARMFUL_FLAG_SHIFT, &aura, spellId);
            changed = true;
        } else if (hadOld) {
            if (oldAuras[i].m_stackCount != aura.m_stackCount) {
                UnitCombatLogAuraDose(unit, &aura, spellId, oldAuras[i].m_stackCount, aura.m_stackCount, aura.m_flags >> AURA_HARMFUL_FLAG_SHIFT);
            } else if (oldAuras[i].m_endTime != aura.m_endTime) {
                UnitCombatLogAuraRefreshed(unit, &aura, aura.m_spellId, aura.m_flags >> AURA_HARMFUL_FLAG_SHIFT);
            }
        }
    }

    if (replacesAnims) {
        Units::PlayReplacedAnims(unit);
    }

    if (Units::IsActivePlayer(unit)) {
        ExtensionTables::ReplacementsRead();
    }

    WOWGUID guid = unit->m_obj->m_guid;
    int32_t arenaIndex;
    int32_t arenaOpponent = CGBattlefieldInfo::GetArenaOpponentIndex(guid, &arenaIndex);

    if ((changed && (guid == ClntObjMgrGetActivePlayer() || unit.Fields().unitFieldCharmedby == ClntObjMgrGetActivePlayer() || *Units::GetOwnerGUID(unit) == ClntObjMgrGetActivePlayer() || unit->m_obj->m_guid == CGGameUI::m_lockedTarget || unit->m_obj->m_guid == CGGameUI::m_focusTarget)) || arenaOpponent) {
        CGSpellBook::UpdateUsable();

        if (unit->m_obj->m_guid == CGGameUI::m_lockedTarget || unit->m_obj->m_guid == CGGameUI::m_focusTarget || arenaOpponent) {
            const SpellRec* spell;

            if ((Units::Cast(unit).m_castingSpellId && (spell = g_table<SpellRec>.Find(Units::Cast(unit).m_castingSpellId))) || (Units::Cast(unit).m_channelSpellId && (spell = g_table<SpellRec>.Find(Units::Cast(unit).m_channelSpellId)))) {
                if (spell->m_preventionType == SPELL_PREVENTION_TYPE_SILENCE) {
                    bool notInterruptible = Units::IsCastNotInterruptible(unit);

                    if (notInterruptible != Units::ProcessCastNotInterruptible(unit, spell)) {
                        Units::UpdateSpellCastBars(unit, FrameTime::s_curTimeMs);
                        Script_SendUnitSignal(unit->m_obj->m_guid, Units::IsCastNotInterruptible(unit) ? SCRIPT_EVENT_UNIT_SPELLCAST_NOT_INTERRUPTIBLE : SCRIPT_EVENT_UNIT_SPELLCAST_INTERRUPTIBLE);
                    }
                }
            }
        }
    }

    Script_SendUniqueSignal(unit->m_obj->m_guid, SCRIPT_EVENT_UNIT_AURA);
}

bool Units::AffectedByAura(Unit unit, int32_t auraType, const SpellRec* spell) {
    for (uint32_t i = 0; i < Units::GetAuraCount(unit); i++) {
        const AuraData* aura = &unit.State().m_auras->m_data[i];
        const SpellRec* auraSpell = g_table<SpellRec>.Find(aura->m_spellId);

        if (!auraSpell) {
            continue;
        }

        for (uint32_t effect = 0; effect < auraSpell->Effects().size(); effect++) {
            if (auraSpell->Effect(effect).aura == auraType && aura->HasEffect(effect) && SpellRec::IsAffectedBy(spell, auraSpell, effect)) {
                return true;
            }
        }
    }

    return false;
}

bool Units::HasDispellableAura(Unit unit, int32_t dispelType, int32_t harmful, bool mechanic, bool steal) {
    uint32_t mask = 0;

    if (!mechanic) {
        const SpellDispelTypeRec* rec = g_table<SpellDispelTypeRec>.Find(dispelType);
        mask = rec && rec->m_mask ? rec->m_mask : BitOf(dispelType);
    }

    bool charmed = false;

    if (unit.Fields().unitFieldCharmedby && !unit->m_obj->m_guid.IsVehicle()) {
        if (!harmful) {
            return false;
        }

        if (harmful == 1) {
            harmful = 0;
            charmed = true;
        }
    }

    for (uint32_t i = 0; i < Units::GetAuraCount(unit); i++) {
        uint32_t count = Units::GetAuraCount(unit);
        AuraData* aura = i < count ? &unit.State().m_auras->m_data[i] : nullptr;

        if (harmful == 1 && (aura->m_flags & AURA_FLAG_HARMFUL)) {
            continue;
        }

        const SpellRec* spell = g_table<SpellRec>.Find(unit.State().m_auras->m_data[i].m_spellId);

        if (!spell || (spell->m_attributes & SPELL_ATTR0::SPELL_ATTR0_PASSIVE)) {
            continue;
        }

        bool area = false;

        for (uint32_t j = 0; j < spell->Effects().size(); j++) {
            if (aura->HasEffect(j) && Spell_IsAreaAuraEffect(spell->Effect(j).kind)) {
                area = true;
                break;
            }
        }

        if (area) {
            continue;
        }

        if (charmed) {
            bool charm = false;

            for (uint32_t j = 0; j < spell->Effects().size(); j++) {
                const int32_t kind = spell->Effect(j).kind;
                charm |= (kind == SPELL_AURA_MOD_CHARM || kind == SPELL_AURA_AOE_CHARM || kind == SPELL_AURA_MOD_POSSESS) && aura->HasEffect(j);
            }

            if (!charm) {
                continue;
            }
        }

        if (steal && ((spell->m_attributesEx & (SPELL_ATTR1::SPELL_ATTR1_IS_CHANNELLED | SPELL_ATTR1::SPELL_ATTR1_IS_SELF_CHANNELLED)) || (spell->m_attributesExD & SPELL_ATTR4::SPELL_ATTR4_CANNOT_BE_STOLEN))) {
            continue;
        }

        if (mechanic) {
            if (spell->m_mechanic == dispelType) {
                return true;
            }

            if (std::ranges::any_of(spell->Effects(), [&](const SpellEffect& effect) { return effect.kind && effect.mechanic == dispelType; })) {
                return true;
            }
        } else if (BitOf(spell->m_dispelType) & mask) {
            return true;
        }
    }

    return false;
}

void Units::InsertSortedAura(Unit unit, uint32_t sortedAurasIndex, uint32_t auraSlot, int32_t sortedAurasSlot) {
    STORM_ASSERT(auraSlot < Units::GetAuraCount(unit));
    STORM_ASSERT(static_cast<uint32_t>(sortedAurasSlot) < unit.State().m_auras->m_sorted[sortedAurasIndex].Count());

    AuraData* aura = auraSlot < Units::GetAuraCount(unit) ? &unit.State().m_auras->m_data[auraSlot] : nullptr;
    WOWGUID player = ClntObjMgrGetActivePlayer();
    TSCGrowableArray<SortedAuraInfo, 16>& sorted = unit.State().m_auras->m_sorted[sortedAurasIndex];

    if (sortedAurasSlot) {
        if (CGSpellBook::IsAuraCaster(player, &aura->m_creator)) {
            int32_t i = sortedAurasSlot - 1;

            for (; i >= 0; i--) {
                uint32_t otherIndex = sorted[i].m_auraIndex;
                AuraData* other = otherIndex < Units::GetAuraCount(unit) ? &unit.State().m_auras->m_data[otherIndex] : nullptr;

                if (CGSpellBook::IsAuraCaster(player, &other->m_creator)) {
                    break;
                }

                sorted[i + 1] = sorted[i];
            }

            sortedAurasSlot = i + 1;
        } else if (CGSpellBook::CanApplyAura(aura)) {
            int32_t i = sortedAurasSlot - 1;

            for (; i >= 0; i--) {
                AuraData* other = Units::GetAura(unit, sorted[i].m_auraIndex);

                if (CGSpellBook::IsAuraCaster(player, &other->m_creator) || CGSpellBook::CanApplyAura(other)) {
                    break;
                }

                sorted[i + 1] = sorted[i];
            }

            sortedAurasSlot = i + 1;
        }
    }

    sorted[sortedAurasSlot].m_auraIndex = auraSlot;
    sorted[sortedAurasSlot].m_spellId = aura->m_spellId;
}

void Units::SortAuras(Unit unit) {
    if (!unit.State().m_auras) {
        // No slot, nothing to sort.
        unit.State().m_clientFlags |= UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_SORTED_AURAS_VALID;
        return;
    }

    for (uint32_t list = 0; list < 2; list++) {
        TSCGrowableArray<SortedAuraInfo, 16>& sorted = unit.State().m_auras->m_sorted[list];
        uint32_t i = 0;

        while (i < Units::GetAuraCount(unit) && sorted[i].m_spellId) {
            AuraData& aura = unit.State().m_auras->m_data[sorted[i].m_auraIndex];

            if (aura.m_spellId == sorted[i].m_spellId && aura.IsActive()) {
                i++;
                continue;
            }

            uint32_t last = Units::GetAuraCount(unit) - 1;

            if (i < last) {
                memcpy(&sorted[i], &sorted[i + 1], sizeof(SortedAuraInfo) * (last - i));
            }

            sorted[last].m_auraIndex = 256;
            sorted[last].m_spellId = 0;
        }
    }

    for (uint32_t index = Units::GetAuraCount(unit); index; ) {
        index--;

        AuraData* aura = index < Units::GetAuraCount(unit) ? &unit.State().m_auras->m_data[index] : nullptr;
        const SpellRec* spell;

        if (!aura->m_spellId || !aura->IsActive() || !(spell = g_table<SpellRec>.Find(aura->m_spellId))) {
            continue;
        }

        if (!CGSpellBook::CanShowAura(spell, &aura->m_creator, (unit.State().m_auras->m_data[index].m_flags & AURA_FLAG_SELF_CAST) != 0)) {
            continue;
        }

        for (uint32_t j = 0; j < Units::GetAuraCount(unit); j++) {
            if (unit.State().m_auras->m_sorted[0][j].m_spellId <= 0) {
                Units::InsertSortedAura(unit, 0, index, j);
                break;
            }

            if (unit.State().m_auras->m_sorted[0][j].m_spellId == aura->m_spellId && unit.State().m_auras->m_sorted[0][j].m_auraIndex == index) {
                break;
            }
        }

        if ((!(aura->m_flags & AURA_FLAG_HARMFUL) && CGSpellBook::FindRaidBuff(aura->m_spellId)) || ((aura->m_flags & AURA_FLAG_HARMFUL) && CGSpellBook::FindRaidDispel(spell->m_dispelType))) {
            for (uint32_t j = 0; j < Units::GetAuraCount(unit); j++) {
                if (unit.State().m_auras->m_sorted[1][j].m_spellId <= 0) {
                    Units::InsertSortedAura(unit, 1, index, j);
                    break;
                }

                if (unit.State().m_auras->m_sorted[1][j].m_spellId == aura->m_spellId && unit.State().m_auras->m_sorted[1][j].m_auraIndex == index) {
                    break;
                }
            }
        }
    }

    unit.State().m_clientFlags |= UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_SORTED_AURAS_VALID;
}

uint32_t Units::GetSortedAuraSlot(Unit unit, int32_t index, const char* name, const char* rank, uint32_t filter) {
    if (index < 0 && !name) {
        return 0xFFFFFFFF;
    }

    if (!(unit.State().m_clientFlags & UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_SORTED_AURAS_VALID)) {
        Units::SortAuras(unit);
    }

    WOWGUID player = ClntObjMgrGetActivePlayer();
    bool helpful = filter & BUFF_FILTER_HELPFUL;
    bool playerOnly = (filter & BUFF_FILTER_PLAYER) != 0;
    int32_t found = 0;

    if (!Units::GetAuraCount(unit)) {
        return 0xFFFFFFFF;
    }

    TSCGrowableArray<SortedAuraInfo, 16>& sorted = unit.State().m_auras->m_sorted[(filter & BUFF_FILTER_RAID) != 0];

    for (uint32_t i = 0; i < Units::GetAuraCount(unit); i++) {
        uint32_t auraIndex = sorted[i].m_auraIndex;
        AuraData* aura = auraIndex < Units::GetAuraCount(unit) ? &unit.State().m_auras->m_data[auraIndex] : nullptr;

        if (!aura || !aura->m_spellId || helpful != !(aura->m_flags & AURA_FLAG_HARMFUL)) {
            continue;
        }

        if (playerOnly && !CGSpellBook::IsAuraCaster(player, &aura->m_creator)) {
            continue;
        }

        if ((aura->m_flags & AURA_FLAG_CANCELABLE) ? (filter & BUFF_FILTER_NOT_CANCELABLE) : (filter & BUFF_FILTER_CANCELABLE)) {
            continue;
        }

        if (index >= 0) {
            if (index == found) {
                return auraIndex;
            }

            found++;
            continue;
        }

        const SpellRec* spell = g_table<SpellRec>.Find(Units::GetAuraSpellId(unit, auraIndex));

        if (spell && !SStrCmpUTF8I(name, spell->m_name_lang, STORM_MAX_STR) && (!rank || !SStrCmpUTF8I(rank, spell->m_nameSubtext_lang, STORM_MAX_STR))) {
            return auraIndex;
        }
    }

    return 0xFFFFFFFF;
}

void Units::ReleaseAurasBySpell(Unit unit, int32_t spellId) {
    CEffect* effect = Units::Effects(unit).m_auraEffects;

    while (effect) {
        CEffect* next = effect->m_next;

        if (effect->m_spellId == static_cast<uint32_t>(spellId)) {
            unit->m_fade->m_skipMountAlpha = effect->m_kitRec && (effect->m_kitRec->m_flags & SpellVisualKitRec::KIT_FLAGS::SKIP_MOUNT_ALPHA);
            effect->Release();
        }

        effect = next;
    }
}

void Units::OnSpellsArrived(Unit unit, std::span<const int32_t> spells) {
    const auto isArrived = [&](uint32_t index) { return ArrivedSpells::Has(spells, Units::GetAuraSpellId(unit, index)); };
    const auto slots = std::views::iota(0u, Units::GetAuraCount(unit));

    if (std::ranges::none_of(slots, isArrived)) {
        return;
    }

    unit.State().m_clientFlags &= ~UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_SORTED_AURAS_VALID;
    Units::UpdateAuraEffectMask(unit);
    const bool replacesAnims = Units::UpdateReplacementSets(unit);
    Ecs::AurasChanged(unit->m_entity);

    for (const uint32_t index : slots) {
        const int32_t spellId = Units::GetAuraSpellId(unit, index);

        if (!isArrived(index) || !Units::AuraAt(unit, index).IsActive()) {
            continue;
        }

        // It was put down as shown when it came without its spell.
        unit.State().m_auras->m_handItemSpellIds[index] = 0;
        Units::AddAuraEffect(unit, index, g_table<SpellRec>.Find(spellId));

        if (Units::IsActivePlayer(unit) && CGSpellBook::IsTrackingSpell(spellId)) {
            CGMinimapFrame::SetTrackingSpell(spellId);
        }
    }

    if (replacesAnims) {
        Units::PlayReplacedAnims(unit);
    }

    if (Units::IsActivePlayer(unit)) {
        ExtensionTables::ReplacementsRead();
    }

    Script_SendUniqueSignal(unit->m_obj->m_guid, SCRIPT_EVENT_UNIT_AURA);
}

/** The row of the spell of an aura. The server may put an aura the client has no spell for: its row says nothing. */
static const SpellRec* RowOfAura(int32_t spellId) {
    static const SpellRec s_nothing = {};
    const SpellRec* spell = g_table<SpellRec>.Find(spellId);
    return spell ? spell : &s_nothing;
}

void Units::OnAuraRemoved(Unit unit, uint32_t index, uint8_t harmful, AuraData* aura, int32_t spellId) {
    const SpellRec* spell = RowOfAura(spellId);
    Units::RemoveAuraEffect(unit, index, spell);

    if (Units::IsActivePlayer(unit)) {
        CGActionBar::OnAuraChanged(spellId);

        if (CGSpellBook::IsTrackingSpell(spellId)) {
            CGMinimapFrame::SetTrackingSpell(0);
        }

        if (CGSpellBook::IsShapeshiftSpell(spellId) && !SpellRec::HasAura(spell, SPELL_AURA_MOD_SHAPESHIFT)) {
            FrameScript_SignalEvent(SCRIPT_EVENT_UPDATE_SHAPESHIFT_FORM, nullptr);
        }
    }

    UnitCombatLogAuraAddedOrRemoved(unit, aura, spell, harmful, 0);
}

void Units::OnAuraAdded(Unit unit, uint32_t index, uint8_t harmful, AuraData* aura, int32_t spellId) {
    const SpellRec* spell = RowOfAura(spellId);
    Units::AddAuraEffect(unit, index, spell, true);
    UnitCombatLogAuraAddedOrRemoved(unit, aura, spell, harmful, 1);

    if (Units::IsActivePlayer(unit)) {
        CGActionBar::OnAuraChanged(spellId);

        if (spellId != CGMinimapFrame::s_trackingSpell && CGSpellBook::IsTrackingSpell(spellId)) {
            CGMinimapFrame::SetTrackingSpell(spellId);
        }

        if (CGSpellBook::IsShapeshiftSpell(spellId) && !SpellRec::HasAura(spell, SPELL_AURA_MOD_SHAPESHIFT)) {
            FrameScript_SignalEvent(SCRIPT_EVENT_UPDATE_SHAPESHIFT_FORM, nullptr);
        }
    }
}

void Units::AuraVisionUpdated(Unit unit, uint8_t vision) {
    bool changed = false;

    for (uint32_t i = 0; i < Units::GetAuraCount(unit); i++) {
        const SpellRec* spell = g_table<SpellRec>.Find(unit.State().m_auras->m_data[i].m_spellId);

        if (!spell) {
            continue;
        }

        int32_t requiredAuraVisionBitmask = static_cast<int32_t>(GetRequiredAuraVisionBitmask(spell));
        if (!(static_cast<uint8_t>(requiredAuraVisionBitmask) & vision)) {
            continue;
        }

        Player player = ClntObjMgrGetActivePlayerObj();

        STORM_ASSERT(player);

        if (static_cast<uint8_t>(requiredAuraVisionBitmask) & player.PlayerData().m_auraVision) {
            Units::AddAuraEffect(unit, i, spell);
        } else {
            Units::RemoveAuraEffect(unit, i, spell);
        }

        changed = true;
    }

    if (changed) {
        Script_SendUniqueSignal(unit->m_obj->m_guid, SCRIPT_EVENT_UNIT_AURA);
    }
}

void Units::ScanAuraSpellsOnDisplayUpdate(Unit unit) {
    for (uint32_t i = Units::GetAuraCount(unit); i; ) {
        i--;

        int32_t spellId = unit.State().m_auras->m_data[i].m_spellId;
        const SpellRec* spell = g_table<SpellRec>.Find(spellId);

        if (spellId && spell) {
            Units::AddAuraEffect(unit, i, spell);
        }
    }
}

void Units::AddAuraEffect(Unit unit, uint32_t index, const SpellRec* spell, bool comes) {
    uint32_t count = Units::GetAuraCount(unit);

    if (index >= count) {
        return;
    }

    int32_t spellId = unit.State().m_auras->m_data[index].m_spellId;
    bool hasSpell = spell != nullptr;

    if (unit.State().m_auras->m_handItemSpellIds[index]) {
        if (!hasSpell) {
            goto store;
        }

        if (unit.State().m_auras->m_handItemSpellIds[index] == static_cast<uint32_t>(spell->m_ID)) {
            return;
        }

        const SpellRec* current = g_table<SpellRec>.Find(unit.State().m_auras->m_handItemSpellIds[index]);

        if (current && current->m_spellPriority > spell->m_spellPriority) {
            return;
        }
    }

    if (hasSpell) {
        uint32_t mask = GetRequiredAuraVisionBitmask(spell);

        if (mask) {
            Player player = ClntObjMgrGetActivePlayerObj();

            if (!player || !(static_cast<uint8_t>(mask) & player.PlayerData().m_auraVision)) {
                return;
            }
        }
    }

store:
    unit.State().m_auras->m_handItemSpellIds[index] = spellId;
    unit.State().m_auras->m_shownCreators[index] = unit.State().m_auras->m_data[index].m_creator;

    if (!hasSpell) {
        return;
    }

    const int32_t* visualIds = spell->m_spellVisualID;

    if (!visualIds) {
        return;
    }

    if (Units::IsActivePlayer(unit)) {
        for (uint32_t i = 0; i < spell->Effects().size(); i++) {
            switch (spell->Effect(i).aura) {
                case SPELL_AURA_FAR_SIGHT:
                    CGWorldFrame::GetActiveCamera()->SetTelescope(spell->Effect(i).misc);
                    break;

                case SPELL_AURA_CHANGE_MODEL_FOR_ALL_HUMANOIDS:
                    EnumVisibleForAuraEffect(spell, spell->Effect(i).misc, spell->Effect(i).miscB);
                    break;

                case SPELL_AURA_SCREEN_EFFECT:
                    CGWorldFrame::UpdateScreenEffect();
                    break;

                case SPELL_AURA_ABILITY_IGNORE_AURASTATE:
                case SPELL_AURA_MOD_IGNORE_SHAPESHIFT:
                    CGSpellBook::UpdateUsable();
                    break;

                case SPELL_AURA_X_RAY:
                    Players::UpdateXRayVision(spell);
                    break;

                default:
                    break;
            }
        }
    }

    for (uint32_t i = 0; i < spell->Effects().size(); i++) {
        if (spell->Effect(i).aura == SPELL_AURA_MOUNTED) {
            CGSpellBook::SendCompanionUpdate(COMPANION_TYPE_MOUNT);

            if (visualIds[0]) {
                const SpellVisualRec* visual = g_table<SpellVisualRec>.Find(visualIds[0]);
                const SpellVisualKitRec* kit = visual ? g_table<SpellVisualKitRec>.Find(visual->m_stateKit) : nullptr;

                if (kit && kit->m_animID >= 0) {
                    Units::SetMountAnimBehaviorId(unit, kit->m_animID);
                }
            }
        } else if (spell->Effect(i).aura == SPELL_AURA_INITIALIZE_IMAGES) {
            WOWGUID guid = unit->m_obj->m_guid;
            CGGameUI::UnitNameUpdate(guid);
        }
    }

    Player player = ClntObjMgrGetActivePlayerObj();

    if (Units::GetControllingPlayer(unit) == player || Units::IsActivePlayer(unit)) {
        for (uint32_t i = 0; i < spell->Effects().size(); i++) {
            if (spell->Effect(i).aura == SPELL_AURA_PERIODIC_TRIGGER_SPELL_FROM_CLIENT) {
                int32_t period = spell->Effect(i).auraPeriod;
                Spell_C_ModifySpellValue(spell, period, SPELLMOD_ACTIVATION_TIME);
                Spell_C_AddPeriodicClientTrigger(unit->m_obj->m_guid, spell->m_ID, spell->Effect(i).triggerSpell, period);
            }
        }
    }

    const SpellVisualRec* visual = GetSpellVisual(spell);

    if (!visual) {
        NewerVisuals::AuraStart(unit, spell, unit.State().m_auras->m_data[index].m_creator, comes);
        return;
    }

    if (visual->m_hasMissile) {
        for (CMissile* missile = Units::Effects(unit).m_missileList; missile; missile = missile->m_next) {
            if (missile->m_spellID == static_cast<uint32_t>(spellId)) {
                return;
            }
        }
    }

    const SpellVisualKitRec* kit = g_table<SpellVisualKitRec>.Find(visual->m_stateKit);

    if (!kit) {
        return;
    }

    for (uint32_t i = 0; i < NUM_SPELL_VISUAL_CHAR_PROCS; i++) {
        if (kit->m_charProc[i] == SPELL_VISUAL_CHAR_PROC_FREEZE_ANIMATION && !unit->m_worldModel->IsLoaded(0, 0)) {
            unit.State().m_spells.m_pendingModelAuraSpellId = spell->m_ID;
            goto handItems;
        }
    }

    {
        PlaySpellVisuaKitData data(spell, kit, SPELL_VISUAL_KIT_STATE);
        data.m_someGUID = unit.State().m_auras->m_data[index].m_creator;
        unit->PlaySpellVisualKit(data);
    }

handItems:
    if (visual->m_flags & SPELL_VISUAL_FLAG_HAND_EFFECTS_ACT_LIKE_ITEMS) {
        Units::ShowHandItemSpellEffects(unit, TRUE, TRUE);
    }
}

void Units::RemoveAuraEffect(Unit unit, uint32_t index, const SpellRec* spell) {
    uint32_t count = Units::GetAuraCount(unit);

    if (index >= count) {
        return;
    }

    if (Units::IsActivePlayer(unit)) {
        for (uint32_t i = 0; i < spell->Effects().size(); i++) {
            switch (spell->Effect(i).aura) {
                case SPELL_AURA_FAR_SIGHT:
                    CGWorldFrame::GetActiveCamera()->SetTelescope(0);
                    break;

                case SPELL_AURA_MOUNTED: {
                    CGSpellBook::SendCompanionUpdate(COMPANION_TYPE_MOUNT);

                    if (spell->m_spellVisualID[0]) {
                        const SpellVisualRec* visual = g_table<SpellVisualRec>.Find(spell->m_spellVisualID[0]);

                        if (visual) {
                            const SpellVisualKitRec* kit = g_table<SpellVisualKitRec>.Find(visual->m_stateKit);

                            if (kit && kit->m_animID >= 0 && Units::Mount(unit).m_animBehaviorId == kit->m_animID) {
                                Units::SetMountAnimBehaviorId(unit, ANIM_MOUNT);
                            }
                        }
                    }

                    break;
                }

                case SPELL_AURA_CHANGE_MODEL_FOR_ALL_HUMANOIDS:
                    EnumVisibleForAuraEffect(spell, 0, 0);
                    break;

                case SPELL_AURA_SCREEN_EFFECT:
                    CGWorldFrame::UpdateScreenEffect();
                    break;

                case SPELL_AURA_ABILITY_IGNORE_AURASTATE:
                case SPELL_AURA_MOD_IGNORE_SHAPESHIFT:
                    CGSpellBook::UpdateUsable();
                    break;

                case SPELL_AURA_X_RAY:
                    Players::UpdateXRayVision(spell);
                    break;

                case SPELL_AURA_OPEN_STABLE:
                    CGStableInfo::CloseStables(true);
                    break;

                default:
                    break;
            }
        }
    }

    for (uint32_t i = 0; i < spell->Effects().size(); i++) {
        if (spell->Effect(i).aura == SPELL_AURA_INITIALIZE_IMAGES) {
            WOWGUID guid = unit->m_obj->m_guid;
            CGGameUI::UnitNameUpdate(guid);
        }
    }

    Player player = ClntObjMgrGetActivePlayerObj();

    if (Units::GetControllingPlayer(unit) == player || Units::IsActivePlayer(unit)) {
        for (uint32_t i = 0; i < spell->Effects().size(); i++) {
            if (spell->Effect(i).aura == SPELL_AURA_PERIODIC_TRIGGER_SPELL_FROM_CLIENT) {
                Spell_C_RemovePeriodicClientTrigger(unit->m_obj->m_guid, spell->m_ID);
            }
        }
    }

    if (!unit.State().m_auras->m_handItemSpellIds[index]) {
        return;
    }

    // What a newer visual shows ends below, by its own rule: another aura of the spell may still show it on this unit,
    // and the spell may also show what another unit still channels on it.
    const bool ofNewer = NewerVisuals::Of(spell) != nullptr;

    if (!ofNewer) {
        Units::ReleaseAurasBySpell(unit, unit.State().m_auras->m_handItemSpellIds[index]);
    }

    float alpha = unit->GetBaseAlpha();
    uint32_t time = 1000;

    if (Units::Effects(unit).m_auraEffects) {
        alpha *= Units::Effects(unit).m_auraEffects->m_alpha;

        if (Units::Effects(unit).m_auraEffects->m_fadeTime) {
            time = Units::Effects(unit).m_auraEffects->m_fadeTime;
        }
    }

    unit->DoFade(alpha, time);

    uint32_t auraSpellId = unit.State().m_auras->m_handItemSpellIds[index];

    if (!ofNewer) {
        Units::ReleaseEffectsBySpell(unit, auraSpellId);
        unit->ClearSpellEffect(unit.State().m_auras->m_handItemSpellIds[index], 1);
    }

    const SpellVisualRec* visual = GetSpellVisual(spell);
    bool held = false;
    AskedAnim anim;

    if (visual) {
        const SpellVisualKitRec* kit = g_table<SpellVisualKitRec>.Find(visual->m_stateDoneKit);

        if (kit) {
            PlaySpellVisuaKitData data(nullptr, kit, SPELL_VISUAL_KIT_STATE_DONE);
            unit->PlaySpellVisualKit(data);
        }
    } else {
        held = NewerVisuals::AuraAnim(unit, &anim);

        if (unit.State().m_animation.m_openingAura == static_cast<uint32_t>(spell->m_ID)) {
            unit.State().m_animation.m_openingAura = 0;
        }

        bool last = true;

        for (uint32_t i = 0; i < count; i++) {
            last = last && (i == index || unit.State().m_auras->m_handItemSpellIds[i] != auraSpellId);
        }

        // The aura no longer holds the unit, whose end may have an animation of its own. An update of all the auras has already
        // emptied the slot of what it held.
        unit.State().m_auras->m_handItemSpellIds[index] = 0;
        NewerVisuals::AuraEnd(unit, spell, unit.State().m_auras->m_shownCreators[index], last);
    }

    unit.State().m_auras->m_handItemSpellIds[index] = 0;
    AskedAnim left;

    if (held && (!NewerVisuals::AuraAnim(unit, &left) || left != anim)) {
        Units::EndHeldAnimation(unit, anim.id);
    }
}
