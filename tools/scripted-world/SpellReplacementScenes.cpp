#include "tools/scripted-world/ScriptedWorld.h"

#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include "engine/ui/frames/CSimpleTop.h"
#include "game/data/records/SpellRec.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/players/Player.h"
#include "game/entities/units/AuraData.h"
#include "game/entities/units/UnitAuras.h"
#include "game/extensions/Common.h"
#include "game/extensions/SpellReplacements.h"
#include "game/network/Types.h"
#include "game/spells/Spell_C.h"
#include "game/spells/Types.h"
#include "game/ui/action-bars/ActionBarFrame.h"
#include "game/ui/framework/GameUI.h"
#include "tools/scripted-world/ChangedRows.h"
#include "tools/scripted-world/Fields.h"

// Scene "spell-replacements": the auras by which the server puts a spell in the place of another, as the buttons, the book, a
// macro and the server see them. The stock data has no such aura: three of its spells are made into one in memory.

static const float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };
static const float OTHER_PLACE[4] = { 1629.36f, -4373.39f, 31.26f, 3.5f };

enum : int32_t {
    // Cast on oneself, without a target.
    SPELL_OWN = 168,     // Frost Armor
    SPELL_NEW = 6117,    // Mage Armor
    SPELL_AREA = 2120,   // Flamestrike
    SPELL_PLACE = 10,    // Blizzard, which needs a place too
    SPELL_OTHER = 7302,  // Ice Armor
    // The auras.
    AURA_NEW = 1459,
    AURA_BACK = 1460,
    AURA_AREA = 1461,
};

static const ext_spells_api& s_api = ExtensionTables::g_spells;
static uint32_t s_told;
static uint32_t s_placed;

static std::string Ask(const std::string& expression) {
    RunLua(("SR = tostring(" + expression + ")").c_str());
    std::string value;
    return LuaGlobal("SR", value) ? value : "(nil)";
}

static void MakeAura(int32_t id, int32_t kind, int32_t newSpell, int32_t replaced) {
    SpellRec& spell = RowToChange<SpellRec>(id);
    spell.m_effectAura[0] = kind;
    spell.m_effectBasePoints[0] = newSpell - 1;
    spell.m_effectDieSides[0] = 1;
    spell.m_effectMiscValue[0] = replaced;
}

static void Give(uint8_t slot, uint32_t aura, uint8_t flags = 0) {
    SendAuras(g_server.player.guid, { { slot, aura, static_cast<uint8_t>(aura ? AURA_FLAG_EFFECT_0 | AURA_FLAG_SELF_CAST | flags : 0), 80, 1, 0, 0 } }, false);
}

static void Learn(uint32_t spell) {
    Out().U32(spell).U16(0).Send(SMSG_LEARNED_SPELL);
}

// The messages of a step reach the client after it: what they did is looked at in the next one.
static void Then(Script& script, const char* text, std::function<void()> action) {
    script.After(200, text, std::move(action));
}

// What a button shows: the spell of its picture, its tooltip and GetActionInfo, when the three agree.
static int32_t Shown(int32_t button) {
    int32_t petSpell;
    const int32_t spell = CGActionBar::GetSpell(button - 1, petSpell);
    const std::string number = std::to_string(button), id = std::to_string(spell);
    const std::string agrees = Ask("(function() local _, _, picture = GetSpellInfo(" + id + ") GameTooltip:SetOwner(UIParent, 'ANCHOR_NONE') GameTooltip:SetAction(" + number + ") local name = GameTooltipTextLeft1:GetText() GameTooltip:Hide() "
                                   "return GetActionTexture(" + number + ") == picture and name == (GetSpellInfo(" + id + ")) and select(4, GetActionInfo(" + number + ")) == " + id + " end)()");
    return agrees == "true" ? spell : -1;
}

// The first line of the tooltip of a button.
static std::string Title(int32_t button) {
    return Ask("(function() GameTooltip:SetOwner(UIParent, 'ANCHOR_NONE') GameTooltip:SetAction(" + std::to_string(button) + ") local name = GameTooltipTextLeft1:GetText() GameTooltip:Hide() return name end)()");
}

static std::string Name(int32_t spell) {
    return Ask("(GetSpellInfo(" + std::to_string(spell) + "))");
}

static int32_t Held(int32_t button) {
    int32_t petSpell;
    return CGActionBar::GetSlotSpell(button - 1, petSpell);
}

static uint32_t Changes() {
    return static_cast<uint32_t>(strtoul(Ask("SR_CHANGES").c_str(), nullptr, 10));
}

// The spell the server is asked for by this press, 0 when it is asked nothing; it refuses it, so that the next can start.
static uint32_t CastBy(const char* source) {
    const uint32_t before = LinkSentCount(CMSG_CAST_SPELL);
    RunLua(source);

    if (LinkSentCount(CMSG_CAST_SPELL) != before + 1) {
        return 0;
    }

    const std::vector<uint8_t>& body = LinkSent(CMSG_CAST_SPELL).back();
    In in(body.data(), static_cast<uint32_t>(body.size()));
    const uint8_t count = in.Get<uint8_t>();
    const uint32_t spell = in.Get<uint32_t>();
    Out().U8(count).U32(spell).U8(static_cast<uint8_t>(SpellCastResult::SPELL_FAILED_INTERRUPTED)).Send(SMSG_CAST_FAILED);
    return spell;
}

static void Press(Script& script, const char* what, const char* source, uint32_t expected) {
    static uint32_t s_cast;
    script.After(2500, what, [source, what, expected] {
        s_cast = CastBy(source);
        Check(s_cast == expected, "%s: the server is asked for %u", what, s_cast);
    });
}

static void SceneSpellReplacements(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    StepsEnterWorld(script);
    script.After(2000, "the character learns three spells, and has them on buttons and in a macro", [] {
        MakeAura(AURA_NEW, ExtensionTables::AURA_REPLACE_ACTION_SPELLS, SPELL_NEW, SPELL_OWN);
        MakeAura(AURA_BACK, ExtensionTables::AURA_REPLACE_ACTION_SPELLS_INSTANT, SPELL_OWN, SPELL_NEW);
        MakeAura(AURA_AREA, ExtensionTables::AURA_REPLACE_ACTION_SPELLS, SPELL_OTHER, SPELL_AREA);
        Update().Values(g_server.player.guid, { { F_UNIT_POWER1, 90000 }, { F_UNIT_MAXPOWER1, 90000 } }).Send();
        Learn(SPELL_OWN);
        Learn(SPELL_AREA);
        CGActionBar::SetAction(0, SPELL_OWN, 0, 1);
        CGActionBar::SetAction(1, SPELL_AREA, 0, 1);
        RunLua("SR_CHANGES = 0 local f = CreateFrame('Frame') f:RegisterEvent('ACTIONBAR_SLOT_CHANGED') f:SetScript('OnEvent', function() SR_CHANGES = SR_CHANGES + 1 end) "
               "PickupMacro(CreateMacro('Swap', 1, '#showtooltip\\n/cast ' .. GetSpellInfo(168), 1)) PlaceAction(3) ClearCursor()");
    });

    // ---- Switched off: as without such auras.
    script.After(500, "the aura comes while the client does nothing with it", [] {
        s_placed = LinkSentCount(CMSG_SET_ACTION_BUTTON);
        RunLua("SR_CHANGES = 0");
        Give(0, AURA_NEW);
    });
    Then(script, "it is there", [] {
        Check(Units::HasAuraBySpellId(ClntObjMgrGetActivePlayerObj(), AURA_NEW) && Changes() == 0 && Shown(1) == SPELL_OWN && Held(3) == SPELL_OWN && Title(3) == Name(SPELL_OWN) && !ExtensionTables::g_replacements, "no button changes");
    });
    Press(script, "off, a button", "UseAction(1)", SPELL_OWN);

    // ---- Switched on.
    script.After(500, "an extension switches it on", [] {
        RunLua("SR_CHANGES = 0");
        Check(s_api.set_replacements_changed([] {
            s_told++;
            // The buttons were told, and the table serves.
            int32_t petSpell;
            Check(s_api.replacement(SPELL_OWN) == static_cast<uint32_t>(CGActionBar::GetSpell(0, petSpell)), "the button already shows what the extension is told of");
        }) == 1 && s_api.set_replacements(1) == 1, "it is taken");
        Check(Shown(1) == SPELL_NEW && Held(1) == SPELL_OWN && Changes() == 2 && s_told == 0, "the button and the one of the macro are told, and show the new spell: %d, %u changes", Shown(1), Changes());
        int32_t petSpell;
        Check(Title(3) == Name(SPELL_NEW) && Name(SPELL_NEW) != Name(SPELL_OWN), "the tooltip of the macro is of the new spell: %s", Title(3).c_str());
        Check(CGActionBar::GetSpell(2, petSpell) == SPELL_NEW && Shown(2) == SPELL_AREA && s_api.replacement(SPELL_NEW) == SPELL_NEW, "the macro answers for the new spell, the others stay");
    });
    Press(script, "on, a button, for a spell the character does not know", "UseAction(1)", SPELL_NEW);
    Press(script, "on, the macro", "UseAction(3)", SPELL_NEW);
    Press(script, "on, by name", "CastSpellByName((GetSpellInfo(168)))", SPELL_NEW);
    Press(script, "on, by name and never off", "CastSpellByName('!' .. (GetSpellInfo(168)))", SPELL_NEW);
    Press(script, "on, from the book", "for i = 1, 500 do if GetSpellName(i, 'spell') == (GetSpellInfo(168)) then CastSpell(i, 'spell') break end end", SPELL_NEW);
    Press(script, "on, by its number", "CastSpellByID(168)", SPELL_OWN);

    script.After(500, "the button is moved and moved back", [] {
        Check(LinkSentCount(CMSG_SET_ACTION_BUTTON) == s_placed, "nothing was sent for the buttons");
        RunLua("PickupAction(1) PlaceAction(5) PickupAction(5) PlaceAction(1) ClearCursor()");
        const auto& sent = LinkSent(CMSG_SET_ACTION_BUTTON);
        bool isOwn = true;

        for (size_t i = s_placed; i < sent.size(); i++) {
            In in(sent[i].data(), static_cast<uint32_t>(sent[i].size()));
            in.Get<uint8_t>();
            const uint32_t action = in.Get<uint32_t>();
            isOwn = isOwn && (!action || action == SPELL_OWN);
        }

        Check(sent.size() == s_placed + 4 && isOwn, "the server is told of the spell of the slot: %u messages", static_cast<uint32_t>(sent.size()) - s_placed);
        Check(Held(1) == SPELL_OWN && Shown(1) == SPELL_NEW && !Held(5), "the slot has it back, and shows the new one");
    });

    // ---- Two auras that swap two spells.
    script.After(500, "the character learns the new spell, and an aura puts the old one in its place", [] {
        Learn(SPELL_NEW);
    });
    Then(script, "the new spell has a button of its own", [] {
        CGActionBar::SetAction(3, SPELL_NEW, 0, 1);
        Check(Shown(4) == SPELL_NEW, "the new spell is itself on its own button");
        s_told = 0;
        Give(1, AURA_BACK);
    });
    Then(script, "the second aura is there", [] {
        Check(Shown(1) == SPELL_NEW && Shown(4) == SPELL_OWN && s_told == 1, "they are swapped: %d and %d, told %u times", Shown(1), Shown(4), s_told);
    });
    Press(script, "swapped, the first", "UseAction(1)", SPELL_NEW);
    Press(script, "swapped, the second", "UseAction(4)", SPELL_OWN);
    script.After(500, "the character forgets the new spell", [] {
        s_told = 0;
        Out().U32(SPELL_NEW).Send(SMSG_UNLEARNED_SPELLS);
    });
    Then(script, "it is forgotten", [] {
        Check(!Held(4) && s_told == 1 && s_api.replacement(SPELL_NEW) == SPELL_NEW && Shown(1) == SPELL_NEW, "what it does not know is not replaced");
        Give(1, 0);
    });

    // ---- A target being chosen.
    script.After(2500, "the place of a spell is chosen", [] {
        RunLua("UseAction(2)");
        Check(Spell_C_GetTargetingSpell() == SPELL_AREA, "the client waits for the place");
        Give(1, AURA_BACK);
    });
    Then(script, "an aura about another spell came", [] {
        Check(Spell_C_GetTargetingSpell() == SPELL_AREA, "an aura about another spell does not end it");
        Give(2, AURA_AREA);
    });
    Then(script, "the aura about this one came", [] {
        Check(!Spell_C_GetTargetingSpell() && Shown(2) == SPELL_OTHER, "another spell takes its place: the choice is over");
        Give(2, 0);
        Give(1, 0);
    });
    Then(script, "the auras went", [] {
        Check(Shown(2) == SPELL_AREA, "the aura ends");
        // The new spell of the first button becomes one that a press ends while its aura is there.
        MakeAura(AURA_AREA, ExtensionTables::AURA_REPLACE_ACTION_SPELLS, SPELL_PLACE, SPELL_AREA);
        RowToChange<SpellRec>(SPELL_NEW).m_activeIconID = 1;
        Give(2, AURA_AREA);
        Give(3, SPELL_NEW, AURA_FLAG_CANCELABLE);
    });
    script.After(2500, "the place of the new spell is chosen, and another button is pressed", [] {
        RunLua("UseAction(2)");
        Check(Shown(2) == SPELL_PLACE && Spell_C_GetTargetingSpell() == SPELL_PLACE, "the client waits for the place of the new spell: %d", Spell_C_GetTargetingSpell());
        const uint32_t ended = LinkSentCount(CMSG_CANCEL_AURA);
        const uint32_t cast = LinkSentCount(CMSG_CAST_SPELL);
        RunLua("UseAction(1)");
        Check(LinkSentCount(CMSG_CANCEL_AURA) == ended + 1 && LinkSentCount(CMSG_CAST_SPELL) == cast && Spell_C_GetTargetingSpell() == SPELL_PLACE, "the other press only ends an aura, and the client still waits");
        Give(2, 0);
    });
    Then(script, "the aura that replaced it went", [] {
        Check(!Spell_C_GetTargetingSpell() && Shown(2) == SPELL_AREA, "the choice is over, whatever was pressed since: %d", Spell_C_GetTargetingSpell());
        Give(3, 0);
        RowToChange<SpellRec>(SPELL_NEW).m_activeIconID = 0;
    });

    // ---- A fight, the end of the aura, another map.
    script.After(500, "a fight holds the protected actions", [] {
        CGGameUI::SetRegenEnabled(0);
        Check(s_api.set_replacements(0) == 0 && s_api.set_replacements(1) == 1 && Shown(1) == SPELL_NEW, "nothing switches it then");
        s_told = 0;
        Give(0, 0);
    });
    Then(script, "the aura went", [] {
        Check(Shown(1) == SPELL_OWN && s_told == 1, "the server does");
    });
    Press(script, "just after the end of the aura", "UseAction(1)", SPELL_OWN);
    script.After(500, "the aura comes again, and the server moves the character", [] {
        CGGameUI::SetRegenEnabled(1);
        Give(0, AURA_NEW);
    });
    Then(script, "the character goes to another map with it", [] {
        Check(Shown(1) == SPELL_NEW, "it is there");
        ServerChangeMap(1, OTHER_PLACE[0], OTHER_PLACE[1], OTHER_PLACE[2], OTHER_PLACE[3]);
    });
    script.When("the character is on the other map", [] { return InWorld() && LinkSentCount(MSG_MOVE_WORLDPORT_ACK) && HasObject(g_server.player.guid); }, 120000);
    script.After(1000, "without the aura there", [] {
        Check(!ExtensionTables::g_replacements && ExtensionTables::g_readReplacements, "nothing is left of the first map");
        Learn(SPELL_OWN);
        Give(0, AURA_NEW);
    });
    Then(script, "with the aura there", [] {
        CGActionBar::SetAction(0, SPELL_OWN, 0, 1);
        Check(Shown(1) == SPELL_NEW, "the aura counts there too");
    });
    script.After(500, "the extension goes", [] {
        RunLua("SR_CHANGES = 0");
        s_told = 0;
        ExtensionTables::SpellsForget();
        Check(Shown(1) == SPELL_OWN && Changes() == 2 && s_told == 0 && !s_api.replacement(SPELL_OWN), "the buttons show their own spells again: %d, %u changes, told %u times", Shown(1), Changes(), s_told);
    });
    Press(script, "after it went", "UseAction(1)", SPELL_OWN);

    // ---- The character leaves in a fight: nothing is held once it is gone.
    script.After(500, "a fight begins", [] {
        Update().Values(g_server.player.guid, { { F_UNIT_FLAGS, UNIT_FLAGS::UNIT_FLAG_IN_COMBAT } }).Send();
    });
    Then(script, "the fight is there", [] {
        Check(!CSimpleTop::s_instance->m_allowProtectedActions, "it holds the protected actions, and with them the switch");
    });
    StepsLogout(script);
    script.After(500, "at the login screens", [] {
        Check(CSimpleTop::s_instance && CSimpleTop::s_instance->m_allowProtectedActions, "they are free, and the switch with them");
    });
    StepsQuit(script);
}

static SceneEntry s_spellReplacements("spell-replacements", "the auras by which the server puts a spell in the place of another: the buttons, a macro, the book, what is sent, a target being chosen, another map", SceneSpellReplacements);
