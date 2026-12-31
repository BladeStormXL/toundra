#include "game/extensions/Common.h"
#include <algorithm>
#include <cstring>
#include <span>
#include "engine/ui/script/FrameScript.h"
#include "game/data/Tables.h"
#include "game/data/records/SpellRec.h"
#include "game/data/records/TotemCategoryRec.h"
#include "game/entities/items/Bag_C.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/players/Player.h"
#include "game/entities/players/PlayerCombat.h"
#include "game/entities/players/PlayerState.h"
#include "game/ui/abilities/SpellBookFrame.h"
#include "game/ui/abilities/TradeSkillFrame.h"
#include "game/ui/action-bars/ActionBarFrame.h"
#include "game/ui/description-text/QuestTextParser.h"
#include "game/ui/framework/ScriptEvents.h"

// The table "spells": the text of a spell, the tools the player holds without an item for them, what the distance and a step
// change in a fight, and the conditions of the visuals. The spells that replace others and the charges have files of their own.

namespace ExtensionTables {
    // ---- The text

    struct Description {
        const SpellRec* spell;
        char text[1024];
    };

    static void DescriptionBody(lua_State*, void* user) {
        Description* asked = static_cast<Description*>(user);
        SpellParserParseText(asked->spell, asked->text, sizeof(asked->text), 0, 0, 0, 0, 1, 0);
    }

    // The first `length` bytes of a text without the letter they end in the middle of.
    static uint32_t WholeLetters(const char* text, uint32_t length) {
        uint32_t start = length;

        while (start && length - start < 4) {
            const uint8_t byte = static_cast<uint8_t>(text[--start]);

            if ((byte & 0xC0) != 0x80) {
                const uint32_t bytes = byte < 0xC0 ? 1 : byte < 0xE0 ? 2 : byte < 0xF0 ? 3 : 4;
                return start + bytes > length ? start : length;
            }
        }

        return length;
    }

    static uint32_t ApiDescription(uint32_t spell, char* out, uint32_t size) {
        // The sums of a text read the player, and its words are globals of the scripts.
        if (!out || !size || !OnMainThread() || !FrameScript_GetContext() || !ClntObjMgrGetActivePlayerObj()) {
            return 0;
        }

        Description asked;
        asked.spell = g_table<SpellRec>.Find(static_cast<int32_t>(spell));
        asked.text[0] = '\0';

        if (!asked.spell) {
            return 0;
        }

        const Taint found = TaintSetAside();
        const bool done = Guarded(FrameScript_GetContext(), DescriptionBody, &asked);
        TaintSet(found);

        if (!done) {
            return 0;
        }

        // The text may already be cut at the end of its own buffer.
        const uint32_t whole = static_cast<uint32_t>(strnlen(asked.text, sizeof(asked.text)));
        const uint32_t length = WholeLetters(asked.text, std::min(whole, size - 1));

        if (length) {
            memcpy(out, asked.text, length);
            out[length] = '\0';
        }

        return length;
    }

    // ---- The tools

    uint32_t g_heldTools;
    static int32_t s_heldTools[EXT_HELD_TOOLS_MOST];

    static std::span<const int32_t> HeldTools() {
        return { s_heldTools, g_heldTools };
    }

    bool HoldsToolWork(const CGBag_C* bag, const TotemCategoryRec& category, int32_t& mask) {
        const Player player = ClntObjMgrGetActivePlayerObj();

        if (!player || bag != &player.State().m_items.m_bag) {
            return false;
        }

        for (const int32_t id : HeldTools()) {
            const TotemCategoryRec* held = g_table<TotemCategoryRec>.Find(id);

            if (held && held->m_totemCategoryType == category.m_totemCategoryType) {
                mask &= ~held->m_totemCategoryMask;

                if (!mask) {
                    return true;
                }
            }
        }

        return false;
    }

    // What the client does when an item of these categories comes or goes.
    static void RefreshBody(lua_State*, void* user) {
        CGSpellBook::UpdateUsable();

        if (*static_cast<const bool*>(user)) {
            CGActionBar::UpdateMultiCastBar();
        }

        if (CGTradeSkillInfo::m_skillLineID) {
            FrameScript_SignalEvent(SCRIPT_EVENT_TRADE_SKILL_UPDATE, nullptr);
        }
    }

    // The client prepares the call of a script outside any protected call, where a step of the collector could run a
    // finalizer that raises: the collector is stopped for it, and what the memory running out would raise is caught.
    static void RefreshTools(bool totems) {
        if (!FrameScript_GetContext() || !ClntObjMgrGetActivePlayerObj()) {
            return;
        }

        const Taint found = TaintSetAside();
        Guarded(FrameScript_GetContext(), RefreshBody, &totems);
        TaintSet(found);
        AsideKeep();
    }

    static bool IsOfTotems(int32_t category) {
        return CGActionBar::GetMultiCastSlotMaskForTotemCategory(category) != 0;
    }

    static int ApiSetHeldTools(const uint32_t* categories, uint32_t count) {
        if (!OnMainThread() || count > EXT_HELD_TOOLS_MOST || (count && !categories)) {
            return 0;
        }

        int32_t asked[EXT_HELD_TOOLS_MOST];

        for (uint32_t i = 0; i < count; i++) {
            asked[i] = static_cast<int32_t>(categories[i]);

            if (!g_table<TotemCategoryRec>.Find(asked[i])) {
                return 0;
            }
        }

        const std::span<const int32_t> now(asked, count);

        if (std::ranges::equal(now, HeldTools())) {
            return 1;
        }

        const bool totems = std::ranges::any_of(now, IsOfTotems) || std::ranges::any_of(HeldTools(), IsOfTotems);
        std::ranges::copy(now, s_heldTools);
        g_heldTools = count;
        RefreshTools(totems);
        return 1;
    }

    // ---- The attack

    uint32_t g_attackPolicy;

    static void TakeAttackPolicy(uint32_t flags) {
        g_attackPolicy = flags;
        Players::AttackPolicyChanged();
    }

    static int ApiSetAttackPolicy(uint32_t flags) {
        if (!OnMainThread() || (flags & ~(EXT_ATTACK_KEEP_ASKED | EXT_ATTACK_SHOOT_MOVING | EXT_ATTACK_SHOTS_FIRST))) {
            return 0;
        }

        TakeAttackPolicy(flags);
        return 1;
    }

    // ---- The conditions of the visuals

    static int (*s_visualCondition)(uint32_t kind, uint32_t condition, uint64_t caster, uint64_t viewer);

    struct ConditionCall {
        uint32_t kind;
        uint32_t condition;
        uint64_t caster;
        bool holds;
    };

    static void ConditionBody(void* user) {
        ConditionCall* call = static_cast<ConditionCall*>(user);
        call->holds = s_visualCondition(call->kind, call->condition, call->caster, ClntObjMgrGetActivePlayer().m_guid) == 1;
    }

    bool VisualConditionHolds(uint32_t kind, uint32_t condition, WOWGUID caster) {
        if (!s_visualCondition || !OnMainThread()) {
            return false;
        }

        ConditionCall call = { kind, condition, caster.m_guid, false };
        // The unit is in the middle of what starts its cast or its aura.
        const RefusingMainThread refusing;
        RunFunction("spells", "set_visual_condition", ConditionBody, &call);
        return call.holds;
    }

    static int ApiSetVisualCondition(int (*fn)(uint32_t kind, uint32_t condition, uint64_t caster, uint64_t viewer)) {
        if (!OnMainThread()) {
            return 0;
        }

        s_visualCondition = fn;
        return 1;
    }

    void SpellsForget() {
        StopServing();
        s_visualCondition = nullptr;
        g_heldTools = 0;
        TakeAttackPolicy(0);
        ReplacementsForget();
        ChargesForget();
    }

    const ext_spells_api g_spells = {
        sizeof(ext_spells_api),
        EXT_SPELLS_VERSION,
        ApiDescription,
        ApiSetHeldTools,
        ApiSetReplacements,
        ApiReplacement,
        ApiSetReplacementsChanged,
        ApiSetAttackPolicy,
        ApiSetCharges,
        ApiCharges,
        ApiSetVisualCondition,
    };
}
