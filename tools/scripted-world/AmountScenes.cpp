#include "tools/scripted-world/ScriptedWorld.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "game/entities/objects/Types.h"
#include "game/entities/units/UnitCombatLog_C.h"
#include "game/entities/units/UnitCombat_C.h"
#include "game/extensions/Common.h"
#include "game/network/Types.h"
#include "game/spells/SpellEnums.h"
#include "tools/scripted-world/Fields.h"

// Scene "amounts": every message of a fight that shows a number, seen by the scripts in the combat log, the floating text
// and the portrait, and over the heads. What each says is written down with the kind of its numbers: a letter for the kind,
// then the real number. The same fight is played with no factors, with factors of 1, with another factor for each kind, so
// that a wrong kind is seen, with some past 32 bits, and once the extension is gone.

static const float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };

enum : uint32_t { SPELL_AUTO_SHOT = 75, SPELL_FIREBALL = 133, ENTRY_BOAR = 900041, UNTIL_IT_LANDS = 900 };

static Thing s_enemy;
static std::array<double, EXT_AMOUNT_KINDS> s_factors;
static std::string s_heads;

// ---- What is expected

static const std::map<char, uint32_t> KINDS = { { 'd', EXT_AMOUNT_DAMAGE }, { 'h', EXT_AMOUNT_HEALING }, { 'a', EXT_AMOUNT_ABSORB }, { 'm', EXT_AMOUNT_MANA } };

static std::string LuaNumber(double value) {
    char text[40];
    snprintf(text, sizeof(text), "%.14g", value);
    return text;
}

/** "{d100}" is 100 of the kind damage, as the scripts see it now. */
static std::string WithFactors(const std::string& expected) {
    std::string text;

    for (size_t at = 0; at < expected.size(); at++) {
        if (expected[at] != '{') {
            text += expected[at];
            continue;
        }

        const size_t end = expected.find('}', at);
        text += LuaNumber(s_factors[KINDS.at(expected[at + 1])] * strtod(expected.c_str() + at + 2, nullptr));
        at = end;
    }

    return text;
}

struct AmountMoment {
    const char* text;
    std::function<void()> action;
    const char* log;
    const char* floating;
    const char* portrait;
    const char* heads;
    // The blow of the character is shown when it lands.
    uint32_t wait = 50;
};

// ---- The messages

static uint64_t Me() {
    return g_server.player.guid;
}

struct Blow {
    uint32_t damage;
    int32_t overkill = -1;
    uint32_t absorbed = 0;
    uint32_t resisted = 0;
    uint32_t blocked = 0;
    uint32_t hitInfo = 0;
    uint32_t spell = SPELL_FIREBALL;
};

/** A blow on the character comes from a creature out of sight: the client shows it at once, with no movement to wait for. */
static std::function<void()> Swing(bool mine, uint32_t hitInfo, uint32_t damage, uint32_t held = 0) {
    return [=] { SendSwing(mine ? Me() : GuidUnit(ENTRY_BOAR, 6101), mine ? s_enemy.guid : Me(), hitInfo | HIT_INFO_FLAGS::HIT_INFO_FLAG_AFFECTS_VICTIM, damage, VS_WOUND, held); };
}

static std::function<void()> Spell(bool mine, const Blow& blow) {
    return [=] {
        Out out;
        out.Packed(mine ? s_enemy.guid : Me()).Packed(mine ? Me() : s_enemy.guid).U32(blow.spell).U32(blow.damage).U32(static_cast<uint32_t>(blow.overkill)).U8(4);
        out.U32(blow.absorbed).U32(blow.resisted).U8(0).U8(0).U32(blow.blocked).U32(blow.hitInfo).U8(0).Send(SMSG_SPELL_NON_MELEE_DAMAGE_LOG);
    };
}

static std::function<void()> Heal(bool mine, uint32_t amount, uint32_t overheal, uint32_t absorbed, bool crit) {
    return [=] {
        Out().Packed(mine ? s_enemy.guid : Me()).Packed(mine ? Me() : s_enemy.guid).U32(SPELL_FIREBALL).U32(amount).U32(overheal).U32(absorbed).U8(crit).U8(0).Send(SMSG_SPELL_HEAL_LOG);
    };
}

/** Power taken at once, and not by an aura. */
static std::function<void()> Drain(bool mine, uint32_t powerType, uint32_t amount, float kept) {
    return [=] {
        Out out;
        out.Packed(mine ? Me() : s_enemy.guid).U32(SPELL_FIREBALL).U32(1).U32(SPELL_EFFECT_POWER_DRAIN).U32(1);
        out.Packed(mine ? s_enemy.guid : Me()).U32(amount).U32(powerType).F32(kept).Send(SMSG_SPELL_EXECUTE_LOG);
    };
}

static std::function<void()> Energize(uint32_t powerType, uint32_t amount) {
    return [=] { Out().Packed(Me()).Packed(s_enemy.guid).U32(SPELL_FIREBALL).U32(powerType).U32(amount).Send(SMSG_SPELL_ENERGIZE_LOG); };
}

/** One tick of an aura: its kind, then what its kind says. */
static std::function<void()> Tick(bool mine, uint32_t aura, const Out& rest) {
    return [=] {
        Out().Packed(mine ? s_enemy.guid : Me()).Packed(mine ? Me() : s_enemy.guid).U32(SPELL_FIREBALL).U32(1).U32(aura).Raw(rest.bytes.data(), rest.bytes.size()).Send(SMSG_SPELL_PERIODIC_AURA_LOG);
    };
}

static void NotAmounts() {
    SendToCombatText(COMBAT_TEXT_TYPE::COMBAT_TEXT_HONOR_GAINED, 12);
    SendToCombatText(COMBAT_TEXT_TYPE::COMBAT_TEXT_ARENA_POINTS_GAINED, 13);
    SendToCombatText(COMBAT_TEXT_TYPE::COMBAT_TEXT_FACTION, "Stormwind", 14);
    SendToCombatText(COMBAT_TEXT_TYPE::COMBAT_TEXT_EXTRA_ATTACKS, 2);
}

static std::vector<AmountMoment> Fight() {
    using enum HIT_INFO_FLAGS;
    return {
        { "a blow", Swing(false, 0, 100), "SWING_DAMAGE {d100} 0 1 nil nil nil nil nil nil", "DAMAGE {d100}", "WOUND  {d100} 1", "" },
        { "a blow, a part absorbed", Swing(false, HIT_INFO_FLAG_PARTIAL_ABSORB, 100, 30), "SWING_DAMAGE {d100} 0 1 nil nil {a30} nil nil nil", "ABSORB {d100} {a30}", "WOUND  {d100} 1", "" },
        { "a blow, a part resisted", Swing(false, HIT_INFO_FLAG_PARTIAL_RESIST, 100, 20), "SWING_DAMAGE {d100} 0 1 {d20} nil nil nil nil nil", "RESIST {d100} {d20}", "WOUND  {d100} 1", "" },
        { "a blow, a part blocked", Swing(false, HIT_INFO_FLAG_BLOCK, 100, 40), "SWING_DAMAGE {d100} 0 1 nil {d40} nil nil nil nil", "BLOCK {d100} {d40}", "WOUND  {d100} 1", "" },
        { "a blow, all absorbed", Swing(false, HIT_INFO_FLAG_FULL_ABSORB, 0, 55), "SWING_MISSED ABSORB {a55}", "ABSORB", "WOUND ABSORB 0 1", "" },
        { "a blow, all resisted", Swing(false, HIT_INFO_FLAG_FULL_RESIST, 0, 66), "SWING_MISSED RESIST {d66}", "RESIST", "WOUND RESIST 0 1", "" },
        { "a critical blow of the character", Swing(true, HIT_INFO_FLAG_CRITICAL, 250), "SWING_DAMAGE {d250} 0 1 nil nil nil 1 nil nil", "", "", "d250", UNTIL_IT_LANDS },
        { "a spell, a part absorbed", Spell(false, { .damage = 100, .overkill = 12, .absorbed = 30 }), "SPELL_DAMAGE {d100} {d12} 4 nil nil {a30} nil nil nil", "SPELL_ABSORB {d100} {a30}", "WOUND  {d100} 4", "" },
        { "a spell, a part resisted", Spell(false, { .damage = 100, .resisted = 20 }), "SPELL_DAMAGE {d100} -1 4 {d20} nil nil nil nil nil", "SPELL_RESIST {d100} {d20}", "WOUND  {d100} 4", "" },
        { "a critical spell", Spell(false, { .damage = 100, .hitInfo = SPELL_HIT_TYPE_CRIT }), "SPELL_DAMAGE {d100} -1 4 nil nil nil 1 nil nil", "SPELL_DAMAGE_CRIT {d100}", "WOUND CRITICAL {d100} 4", "" },
        { "a spell, all blocked", Spell(false, { .damage = 0, .blocked = 44 }), "SPELL_MISSED BLOCK {d44}", "SPELL_BLOCK", "WOUND BLOCK 0 4", "" },
        { "a shot", Spell(false, { .damage = 100, .spell = SPELL_AUTO_SHOT }), "RANGE_DAMAGE {d100} -1 4 nil nil nil nil nil nil", "DAMAGE {d100}", "WOUND  {d100} 4", "" },
        { "a spell of the character", Spell(true, { .damage = 77 }), "SPELL_DAMAGE {d77} -1 4 nil nil nil nil nil nil", "", "", "d77" },
        { "a shared blow", Spell(false, { .damage = 88, .hitInfo = SPELL_HIT_TYPE_SPLIT }), "DAMAGE_SPLIT {d88} -1 4 nil nil nil nil nil nil", "DAMAGE {d88}/SPLIT_DAMAGE {d88}", "WOUND  {d88} 4", "" },
        { "a shield that burns", [] { Out().U64(s_enemy.guid).U64(Me()).U32(SPELL_FIREBALL).U32(33).U32(0).U32(4).Send(SMSG_SPELL_DAMAGE_SHIELD); }, "DAMAGE_SHIELD {d33} 0 4 nil nil nil nil nil nil", "DAMAGE_SHIELD {d33}", "WOUND  {d33} 4", "" },
        { "a fall", [] { Out().U64(Me()).U8(2).U32(90).U32(0).U32(0).Send(SMSG_ENVIRONMENTAL_DAMAGE_LOG); }, "ENVIRONMENTAL_DAMAGE FALLING {d90} 0 1 nil nil nil nil nil nil", "DAMAGE {d90}", "WOUND  {d90} 1", "" },
        { "a heal, a part absorbed", Heal(false, 200, 25, 15, false), "SPELL_HEAL {h200} {h25} {a15} nil", "HEAL_ABSORB Patient Boar {h200} {a15}", "HEAL  {h200} 1", "" },
        { "a heal", Heal(false, 200, 0, 0, false), "SPELL_HEAL {h200} 0 0 nil", "HEAL Patient Boar {h200}", "HEAL  {h200} 1", "" },
        { "a critical heal of the character", Heal(true, 210, 0, 0, true), "SPELL_HEAL {h210} 0 0 1", "", "", "+h210" },
        { "mana", Energize(0, 60), "SPELL_ENERGIZE {m60} 0", "ENERGIZE {m60} MANA", "", "" },
        { "rage", Energize(1, 100), "SPELL_ENERGIZE 10 1", "ENERGIZE 10 RAGE", "", "" },
        { "health given as a power", Energize(static_cast<uint32_t>(POWER_TYPE_HEALTH), 60), "SPELL_ENERGIZE 60 -2", "ENERGIZE 60 ", "", "" },
        { "mana taken at once", Drain(false, 0, 50, 0.0f), "SPELL_DRAIN {m50} 0 nil", "ENERGIZE {m-50} MANA", "", "" },
        { "mana taken at once by the character", Drain(true, 0, 50, 0.5f), "SPELL_LEECH {m50} 0 {m25}", "ENERGIZE {m25} MANA", "", "" },
        { "a tick of damage", Tick(false, SPELL_AURA_PERIODIC_DAMAGE, Out().U32(31).U32(0).U32(4).U32(0).U32(0).U8(0)), "SPELL_PERIODIC_DAMAGE {d31} 0 4 nil nil nil nil nil nil", "DAMAGE {d31}", "WOUND  {d31} 4", "" },
        { "a tick of a heal, a part absorbed", Tick(false, SPELL_AURA_PERIODIC_HEAL, Out().U32(41).U32(6).U32(7).U8(0)), "SPELL_PERIODIC_HEAL {h41} {h6} {a7} nil", "PERIODIC_HEAL_ABSORB Patient Boar {h41} {a7}", "HEAL  {h41} 1", "" },
        { "a tick of a heal", Tick(false, SPELL_AURA_PERIODIC_HEAL, Out().U32(41).U32(0).U32(0).U8(0)), "SPELL_PERIODIC_HEAL {h41} 0 0 nil", "PERIODIC_HEAL Patient Boar {h41}", "HEAL  {h41} 1", "" },
        { "a tick of mana", Tick(false, SPELL_AURA_PERIODIC_ENERGIZE, Out().U32(0).U32(24)), "SPELL_PERIODIC_ENERGIZE {m24} 0", "PERIODIC_ENERGIZE {m24} MANA", "", "" },
        { "mana taken", Tick(false, SPELL_AURA_PERIODIC_MANA_LEECH, Out().U32(0).U32(50).F32(0.0f)), "SPELL_PERIODIC_DRAIN {m50} 0 nil", "ENERGIZE {m-50} MANA", "", "" },
        { "mana taken by the character", Tick(true, SPELL_AURA_PERIODIC_MANA_LEECH, Out().U32(0).U32(50).F32(0.5f)), "SPELL_PERIODIC_LEECH {m50} 0 {m25}", "PERIODIC_ENERGIZE {m25} MANA", "", "" },
        { "energy taken by the character", Tick(true, SPELL_AURA_PERIODIC_MANA_LEECH, Out().U32(3).U32(50).F32(0.5f)), "SPELL_PERIODIC_LEECH 50 3 25", "PERIODIC_ENERGIZE 25 ENERGY", "", "" },
        { "honor, reputation and extra attacks", NotAmounts, "", "HONOR_GAINED 12/ARENA_POINTS_GAINED 13/FACTION Stormwind 14/EXTRA_ATTACKS 2", "", "" },
    };
}

// ---- The rounds

static std::string Global(const char* name) {
    std::string value;
    return LuaGlobal(name, value) ? value : "(nil)";
}

struct Round {
    const char* name;
    std::function<void()> begin;
    // The number over a head, from the kind and the real number of the moment.
    std::function<std::string(char kind, double amount)> overHead;
};

static std::function<void()> Give(const std::vector<double>& factors, uint32_t flags) {
    return [=] {
        s_factors.fill(1.0);
        std::copy(factors.begin(), factors.end(), s_factors.begin());
        const ext_amount_factors given = { sizeof(given), flags, factors.data(), static_cast<uint32_t>(factors.size()), " ", nullptr };
        Check(ExtensionTables::g_amounts.set_factors(&given) == 1, "the factors are taken");
    };
}

static std::string Plain(char kind, double amount) {
    return LuaNumber(s_factors[KINDS.at(kind)] * amount);
}

static std::string HeadsOf(const AmountMoment& moment, const Round& round) {
    const std::string heads = moment.heads;

    if (heads.empty()) {
        return heads;
    }

    const size_t kind = heads.find_first_of("dh");
    return heads.substr(0, kind) + round.overHead(heads[kind], strtod(heads.c_str() + kind + 1, nullptr));
}

static void Play(Script& script, const Round& round) {
    script.After(200, round.name, round.begin);

    for (const AmountMoment& moment : Fight()) {
        script.After(50, moment.text, [moment] {
            RunLua("AM_LOG, AM_FLOATING, AM_PORTRAIT = '', '', ''");
            s_heads.clear();
            moment.action();
        });
        script.After(moment.wait, "and then", [=] {
            const auto same = [&](const char* where, const std::string& seen, const std::string& expected) {
                Check(seen == expected, "%s, %s, %s: \"%s\" (%s)", round.name, moment.text, where, seen.c_str(), expected.c_str());
            };
            same("the log", Global("AM_LOG"), WithFactors(moment.log));

            // The same entry, as a script that reads the log later has it.
            if (*moment.log) {
                RunLua("AmountsReadEntry()");
                same("the entry", Global("AM_ENTRY"), WithFactors(moment.log));
            }

            same("the floating text", Global("AM_FLOATING"), WithFactors(moment.floating));
            same("the portrait", Global("AM_PORTRAIT"), WithFactors(moment.portrait));
            same("over the heads", s_heads, HeadsOf(moment, round));
        });
    }
}

static const char* const LISTEN = R"(
local function Add(name, ...)
    local text = _G[name]
    for i = 1, select('#', ...) do text = text .. ((i > 1 or text == '') and (i > 1 and ' ' or '') or '/') .. tostring((select(i, ...))) end
    _G[name] = text
end
local function Entry(name, ...)
    local what = select(2, ...)
    local own = (what:find('^SWING') or what:find('^ENVIRONMENTAL')) and 9 or 12
    Add(name, what, select(own, ...))
end
function AmountsReadEntry()
    AM_ENTRY = ''
    if CombatLogSetCurrentEntry(0, true) then Entry('AM_ENTRY', CombatLogGetCurrentEntry()) end
end
local frame = CreateFrame('Frame')
for _, event in ipairs({ 'COMBAT_LOG_EVENT_UNFILTERED', 'COMBAT_TEXT_UPDATE', 'UNIT_COMBAT' }) do frame:RegisterEvent(event) end
frame:SetScript('OnEvent', function(self, event, ...)
    if event == 'COMBAT_TEXT_UPDATE' then
        Add('AM_FLOATING', ...)
    elseif event == 'UNIT_COMBAT' then
        if (...) == 'player' then Add('AM_PORTRAIT', select(2, ...)) end
    else
        Entry('AM_LOG', ...)
    end
end)
SetCVar('CombatDamage', 1) SetCVar('CombatHealing', 1)
CombatTextSetActiveUnit('player')
)";

static void SceneAmounts(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    StepsEnterWorld(script);
    script.After(1000, "a creature comes", [] {
        s_enemy = MakeUnit(ENTRY_BOAR, 6100, "Patient Boar", PLACE[0] + 3.0f, PLACE[1] + 2.0f, PLACE[2], 0.0f);
        s_enemy.Set(F_UNIT_FACTIONTEMPLATE, 14);
        Update().Create(s_enemy).Send();
        s_factors.fill(1.0);
        g_onWorldText = [](const char* text) { s_heads += (s_heads.empty() ? "" : "/") + std::string(text); };
        RunLua(LISTEN);
    });
    script.After(1000, "it is there", [] {});

    // Each kind has a factor of its own, those a fight does not show included.
    const std::vector<double> primes = { 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47 };
    std::vector<double> large = primes;
    large[EXT_AMOUNT_DAMAGE] = 5e7;
    large[EXT_AMOUNT_HEALING] = 1.5;
    Play(script, { "no factors", [] {}, Plain });
    Play(script, { "factors of 1", Give(std::vector<double>(EXT_AMOUNT_KINDS, 1.0), EXT_AMOUNTS_SHORT | EXT_AMOUNTS_GROUPED), Plain });
    Play(script, { "a factor for each kind", Give(primes, 0), Plain });
    Play(script, { "past 32 bits, grouped", Give(large, EXT_AMOUNTS_GROUPED), [](char kind, double amount) { return std::string(kind == 'h' ? "315" : amount == 250 ? "12 500 000 000" : "3 850 000 000"); } });
    Play(script, { "past 32 bits, short", Give(large, EXT_AMOUNTS_SHORT | EXT_AMOUNTS_GROUPED), [](char kind, double amount) { return std::string(kind == 'h' ? "315" : amount == 250 ? "12B" : "3.8B"); } });
    Play(script, { "the extension goes", [] { ExtensionTables::AmountsForget(); s_factors.fill(1.0); }, Plain });
    script.After(0, "the texts are heard no more", [] { g_onWorldText = nullptr; });
    StepsLogout(script);
    StepsQuit(script);
}

static SceneEntry s_amounts("amounts", "the numbers of a fight in the combat log, the floating text, the portrait and over the heads, with the factors of an extension", SceneAmounts);
