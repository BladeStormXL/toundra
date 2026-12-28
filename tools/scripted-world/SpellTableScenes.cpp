#include "tools/scripted-world/ScriptedWorld.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include "engine/ui/script/FrameScript.h"
#include "game/data/Tables.h"
#include "game/data/dbc/DBClient.h"
#include "game/data/records/SpellRec.h"
#include "game/data/records/TotemCategoryRec.h"
#include "game/entities/items/Bag_C.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/objects/WGUID.h"
#include "game/entities/players/Player.h"
#include "game/entities/players/PlayerState.h"
#include "game/entities/units/Unit.h"
#include "game/extensions/Common.h"
#include "game/spells/Spell_C.h"
#include "third-party/lua-5.1/src/ldo.h"
#include "third-party/lua-5.1/src/lgc.h"
#include "third-party/lua-5.1/src/lstate.h"
#include "game/ui/abilities/TradeSkillFrame.h"
#include "game/ui/action-bars/ActionBarFrame.h"

// Scene "spells-table": the table "spells" of the extensions with a character in the world. The description of every spell
// of the data, whole and cut, with nothing sent to the server; then the tools the character holds without an item, as a
// cast, a tooltip, the window of a craft and the scripts see them.

static const float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };

// Spells of the stock data that need a tool of a category, and a craft whose recipes need one.
enum : int32_t {
    SPELL_FIREBALL = 133,
    SPELL_SEARING_TOTEM = 3599,
    SPELL_ENCHANTING = 7411,
    CATEGORY_COPPER_ROD = 41,
};

static const ext_spells_api& s_api = ExtensionTables::g_spells;

static std::string Global(const char* name) {
    std::string value;
    return LuaGlobal(name, value) ? value : "(nil)";
}

static uint32_t Number(const char* name) {
    return static_cast<uint32_t>(strtoul(Global(name).c_str(), nullptr, 10));
}

static uint32_t SentInAll() {
    uint32_t count = 0;

    for (uint32_t opcode = 0; opcode < 0x600; opcode++) {
        count += LinkSentCount(opcode);
    }

    return count;
}

static bool IsWholeUtf8(std::string_view text) {
    for (size_t i = 0; i < text.size();) {
        const uint8_t first = static_cast<uint8_t>(text[i]);
        const size_t bytes = first < 0x80 ? 1 : first < 0xC0 ? 0 : first < 0xE0 ? 2 : first < 0xF0 ? 3 : 4;

        if (!bytes || i + bytes > text.size()) {
            return false;
        }

        for (size_t next = 1; next < bytes; next++) {
            if ((static_cast<uint8_t>(text[i + next]) & 0xC0) != 0x80) {
                return false;
            }
        }

        i += bytes;
    }

    return true;
}

static std::string Description(uint32_t spell, uint32_t size = 2048) {
    std::array<char, 2048> out;
    out.fill('#');
    const uint32_t length = s_api.description(spell, out.data(), size);
    // Nothing past the ending zero is written, and nothing at all for 0.
    const bool isRight = length ? length < size && !out[length] && out[length + 1] == '#' && !memchr(out.data(), 0, length) : out[0] == '#';
    return isRight ? std::string(out.data(), length) : "(wrong)";
}

static void CheckDescriptions() {
    const uint32_t before = SentInAll();
    uint32_t told = 0, wrong = 0, longest = 0, without = 0;

    for (int32_t i = 0; i < g_spellDB.GetNumRecords(); i++) {
        SpellRec spell;

        if (!g_spellDB.GetRecordByIndex(i, &spell)) {
            continue;
        }

        const std::string text = Description(static_cast<uint32_t>(spell.m_ID));
        const bool has = spell.m_description_lang && *spell.m_description_lang;

        if (text == "(wrong)" || !IsWholeUtf8(text) || text.size() > 1023 || (!has && !text.empty())) {
            wrong++;
            Log("spell %d: \"%s\"", spell.m_ID, text.c_str());
        }

        told += !text.empty();
        without += has && text.empty();
        longest = std::max(longest, static_cast<uint32_t>(text.size()));
    }

    Log("%d spells, %u with a text, %u whose text came to nothing, the longest of %u bytes", g_spellDB.GetNumRecords(), told, without, longest);
    Check(told > 1000 && !wrong, "the descriptions of all the spells are whole texts: %u, %u wrong", told, wrong);
    Check(Description(0).empty() && Description(0x7FFFFFFF).empty() && Description(0xFFFFFFFF).empty(), "a number that is no spell has none");
    Check(SentInAll() == before, "the server was asked nothing");

    const std::string fireball = Description(SPELL_FIREBALL);
    Log("fireball: \"%s\"", fireball.c_str());
    Check(fireball.find_first_of("0123456789") != std::string::npos && fireball.find('$') == std::string::npos, "its numbers are worked out");

    // Every length a buffer may have: the start of the same text, and never a part of a letter.
    bool isStart = true;
    uint32_t shorter = 0;

    for (uint32_t size = 0; size <= fireball.size() + 2; size++) {
        const std::string cut = Description(SPELL_FIREBALL, size);
        isStart = isStart && fireball.starts_with(cut) && IsWholeUtf8(cut) && cut.size() + (size > 4 ? 4 : size) >= std::min<size_t>(size, fireball.size());
        shorter += size && cut.size() + 1 < size && cut.size() < fireball.size();
    }

    Check(isStart, "a small buffer gets the start of the text, cut between two letters");
    Log("%u sizes fell inside a letter", shorter);
}

static int Hold(std::initializer_list<uint32_t> categories) {
    return s_api.set_held_tools(categories.begin(), static_cast<uint32_t>(categories.size()));
}

static bool HasTokens(int32_t id) {
    SpellRec spell;
    return g_spellDB.GetRecord(id, &spell) && Spell_C_HaveSpellTokens(ClntObjMgrGetActivePlayerObj(), &spell, false, nullptr);
}

// What each reader answers of the fire totem, a letter for each that finds it: the cast, the tooltip, the scripts, the bags.
static std::string FireTotem() {
    std::string seen;
    seen += HasTokens(SPELL_SEARING_TOTEM) ? "c" : "-";
    RunLua("GameTooltip:SetOwner(UIParent, 'ANCHOR_NONE') GameTooltip:SetHyperlink('spell:3599') ST_TIP = '' for i = 1, GameTooltip:NumLines() do ST_TIP = ST_TIP .. (_G['GameTooltipTextLeft' .. i]:GetText() or '') .. '\\n' end GameTooltip:Hide() ST_TOTEM = tostring((GetTotemInfo(1)))");
    const std::string tip = Global("ST_TIP");
    const std::string name = g_table<TotemCategoryRec>.Find(TOTEM_CATEGORY_FIRE_TOTEM)->m_name;
    const size_t at = tip.find(name);
    const bool isRed = at != std::string::npos && at >= 10 && tip.compare(at - 10, 2, "|c") == 0;
    seen += at == std::string::npos ? "?" : isRed ? "-" : "t";
    seen += Global("ST_TOTEM") == "true" ? "s" : "-";
    seen += ClntObjMgrGetActivePlayerObj().State().m_items.m_bag.FindTotemCategory(TOTEM_CATEGORY_FIRE_TOTEM, BAG_SEARCH_BANK) ? "b" : "-";
    return seen;
}

// How many recipes of the open craft find their tools, and how many miss one.
static std::string Craft() {
    RunLua("local yes, no = 0, 0 for i = 1, GetNumTradeSkills() do local _, kind = GetTradeSkillInfo(i) if kind ~= 'header' then local t = { GetTradeSkillTools(i) } local n = select('#', GetTradeSkillTools(i)) for k = 1, n, 2 do if t[k + 1] then yes = yes + 1 else no = no + 1 end end end end ST_YES, ST_NO = yes, no");
    return Global("ST_YES") + " there, " + Global("ST_NO") + " missing";
}

static void HoldRod(lua_State*, void* answer) {
    *static_cast<int*>(answer) = Hold({ CATEGORY_COPPER_ROD });
}

// The craft is open and an addon calls, with a finalizer of an addon that raises due at the next allocation: nothing
// crosses the call, and the finalizer runs after it.
static void CheckFinalizer() {
    lua_State* L = FrameScript_GetContext();
    global_State* g = G(L);
    RunLua("collectgarbage() ST_GC, ST_CRAFT = 0, 0 do local p = newproxy(true) getmetatable(p).__gc = function() ST_GC = ST_GC + 1 error('in a finalizer') end end");
    const int granularity = g->gcstepmul;
    // One small step at a time: the sweep that ends a cycle returns before the first finalizer.
    g->gcstepmul = 1;

    for (int i = 0; i < 40000000 && !(g->gcstate == GCSfinalize && g->tmudata); i++) {
        luaC_step(L);
    }

    g->gcstepmul = granularity;
    g->GCthreshold = g->totalbytes;
    const bool isArmed = g->gcstate == GCSfinalize && g->tmudata;
    const ExtensionTables::Taint before = ExtensionTables::TaintNow();
    ExtensionTables::TaintSet({ "Addon", 0, 0 });
    int answer = -1;
    const int status = luaD_rawrunprotected(L, HoldRod, &answer);
    const ExtensionTables::Taint after = ExtensionTables::TaintNow();
    ExtensionTables::TaintSet(before);
    // The finalizer is still due: the reads of the scene are outside any protected call, so it waits for them.
    const lu_mem threshold = g->GCthreshold;
    g->GCthreshold = MAX_LUMEM;
    const uint32_t inside = Number("ST_GC");
    const uint32_t told = Number("ST_CRAFT");
    g->GCthreshold = threshold;
    Check(isArmed && !status && answer == 1 && told == 1, "with a finalizer that raises due, the list is taken and the window told: armed %d, raised %d, answer %d", isArmed, status, answer);
    Check(after.tainted && !strcmp(after.tainted, "Addon") && !after.expected && !after.closure, "the taint is the one before the call");
    // The first of these runs it and ends with its error.
    RunLua("local t = {}");
    RunLua("collectgarbage()");
    Check(inside == 0 && Number("ST_GC") == 1, "the finalizer ran after the call, once");
}

static void SceneSpellsTable(Script& script) {
    static std::string s_craft;
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    StepsEnterWorld(script);
    script.After(2000, "the descriptions of all the spells", CheckDescriptions);

    script.After(500, "no tool is held", [] {
        RunLua("ST_USABLE, ST_BAR, ST_CRAFT = 0, 0, 0 local f = CreateFrame('Frame') f:RegisterEvent('ACTIONBAR_UPDATE_USABLE') f:RegisterEvent('UPDATE_MULTI_CAST_ACTIONBAR') f:RegisterEvent('TRADE_SKILL_UPDATE') "
               "f:SetScript('OnEvent', function(_, event) if event == 'TRADE_SKILL_UPDATE' then ST_CRAFT = ST_CRAFT + 1 elseif event == 'UPDATE_MULTI_CAST_ACTIONBAR' then ST_BAR = ST_BAR + 1 else ST_USABLE = ST_USABLE + 1 end end)");
        CGActionBar::SetAction(0, SPELL_SEARING_TOTEM, 0, 1);
        CGActionBar::UpdateUsable();
        const std::string seen = FireTotem();
        Check(seen == "----", "the fire totem is missing for the cast, the tooltip, the scripts and the bags: %s", seen.c_str());
    });
    script.After(500, "an extension says a rod is held", [] {
        RunLua("ST_USABLE, ST_BAR, ST_CRAFT = 0, 0, 0");
        Check(Hold({ CATEGORY_COPPER_ROD }) == 1 && FireTotem() == "----", "another kind of tool is no totem");
    });
    script.After(500, "then a fire totem", [] {
        Check(Number("ST_BAR") == 0 && Number("ST_CRAFT") == 0 && Number("ST_USABLE") == 0 && !CGActionBar::m_slotUsable[0], "the bars and the craft were not told of a rod");
        Check(Hold({ TOTEM_CATEGORY_FIRE_TOTEM }) == 1, "the list is taken");
        Check(CGActionBar::m_slotUsable[0] && Number("ST_USABLE") == 1, "the button of the totem is usable, and the bars are told at once");
        const std::string seen = FireTotem();
        Check(seen == "ctsb", "the cast, the tooltip, the scripts and the bags find it: %s", seen.c_str());
        Check(!ClntObjMgrGetActivePlayerObj().State().m_items.m_bag.FindTotemCategory(TOTEM_CATEGORY_AIR_TOTEM, BAG_SEARCH_BANK), "the air totem is still missing");
    });
    script.After(500, "the bars were told", [] {
        Check(Number("ST_BAR") == 1, "the totem bar was told in the next frame");
        Check(Hold({ TOTEM_CATEGORY_MASTER_TOTEM }) == 1 && FireTotem() == "ctsb", "the totem that stands for all four is one for fire too");
        Check(Hold({ TOTEM_CATEGORY_MASTER_TOTEM, 999999 }) == 0 && FireTotem() == "ctsb", "a list with an unknown number changes nothing");
        Check(Hold({}) == 1 && FireTotem() == "----" && !CGActionBar::m_slotUsable[0], "an empty list takes them away");
    });

    script.After(500, "the window of a craft is open", [] {
        const char* const all = "////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////";
        // The link says which recipes are known; its length is the one the client asks for.
        for (size_t length = strlen(all); length && !CGTradeSkillInfo::m_skillLineID; length--) {
            CGTradeSkillInfo::SetTradeSkill(SPELL_ENCHANTING, WOWGUID{ g_server.player.guid }, all + strlen(all) - length, 450, 450);
        }

        Check(CGTradeSkillInfo::m_skillLineID != 0, "it is open");
    });
    script.After(2000, "without a rod, then with one", [] {
        s_craft = Craft();
        // What a recipe is made next to counts as a tool that is there.
        const uint32_t places = Number("ST_YES");
        const uint32_t missing = Number("ST_NO");
        Check(missing > 10, "no recipe finds its rod: %s", s_craft.c_str());
        RunLua("ST_CRAFT = 0");
        Check(Hold({ CATEGORY_COPPER_ROD }) == 1 && Number("ST_CRAFT") == 1, "the window is told at once");
        const std::string with = Craft();
        Check(Number("ST_YES") > places && Number("ST_NO") > 0 && Number("ST_YES") + Number("ST_NO") == places + missing, "those of a copper rod find it, the others do not: %s", with.c_str());
        Check(Hold({}) == 1 && Craft() == s_craft, "an empty list takes it away");
        CheckFinalizer();
        Hold({});
        CGTradeSkillInfo::Close();
    });
    StepsLogout(script);
    script.After(0, "nobody is in the world", [] { Check(Description(SPELL_FIREBALL).empty(), "no text without a character"); });
    StepsQuit(script);
}

static SceneEntry s_spellsTable("spells-table", "the table of the extensions about spells: the description of every spell, and the tools held without an item as a cast, a tooltip, a craft and the scripts see them", SceneSpellsTable);
