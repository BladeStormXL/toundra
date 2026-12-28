#include "tools/scripted-world/ScriptedWorld.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include "game/data/dbc/DBClient.h"
#include "game/data/records/SpellRec.h"
#include "game/entities/objects/Types.h"
#include "game/extensions/Common.h"
#include "game/spells/SpellEnums.h"
#include "game/ui/description-text/QuestTextParser.h"

// Scene "amounts-spells": the numbers of the texts of the spells and of the line of the cost, with the factors of an
// extension. A case says the kind of each number of its text in their order, a letter for each and '-' for a real one: what
// is expected is the text without factors with these numbers multiplied, whatever the language of the data.

static const float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };

enum : int32_t { SPELL_BLIZZARD = 10, SPELL_FIREBALL = 133, SPELL_RENEW = 139 };

using Factors = std::array<double, EXT_AMOUNT_KINDS>;

static const Factors PRIMES = { 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47 };

static const std::map<char, uint32_t> KINDS = {
    { 'd', EXT_AMOUNT_DAMAGE }, { 'h', EXT_AMOUNT_HEALING }, { 'a', EXT_AMOUNT_ABSORB }, { 't', EXT_AMOUNT_STAT },
    { 'r', EXT_AMOUNT_RATING }, { 'p', EXT_AMOUNT_ATTACK_POWER }, { 's', EXT_AMOUNT_SPELL_POWER }, { 'A', EXT_AMOUNT_ARMOR },
    { 'R', EXT_AMOUNT_RESISTANCE }, { 'H', EXT_AMOUNT_HEALTH }, { 'm', EXT_AMOUNT_MANA },
};

static void Give(const Factors& factors, uint32_t flags = 0, const char* thousands = nullptr, const char* decimal = nullptr) {
    const ext_amount_factors given = { sizeof(given), flags, factors.data(), EXT_AMOUNT_KINDS, thousands, decimal };
    Check(ExtensionTables::g_amounts.set_factors(&given) == 1, "the factors are taken");
}

static Factors AllOf(double factor) {
    Factors factors;
    factors.fill(factor);
    return factors;
}

/** The text with its numbers multiplied by PRIMES, "?" when it has not as many as `kinds` says. */
static std::string Multiplied(const std::string& real, const std::string& kinds) {
    std::string text;
    size_t count = 0;

    for (size_t at = 0; at < real.size();) {
        if (real[at] < '0' || real[at] > '9') {
            text += real[at++];
            continue;
        }

        size_t next = std::min(real.find_first_not_of("0123456789", at), real.size());

        if (next + 1 < real.size() && real[next] == '.' && isdigit(static_cast<uint8_t>(real[next + 1]))) {
            next = std::min(real.find_first_not_of("0123456789", next + 1), real.size());
        }

        const std::string number = real.substr(at, next - at);
        at = next;

        if (count == kinds.size()) {
            return "?";
        }

        const char kind = kinds[count++];

        if (kind == '-') {
            text += number;
            continue;
        }

        std::array<char, 40> written;
        snprintf(written.data(), written.size(), "%.15g", std::round(strtod(number.c_str(), nullptr) * PRIMES[KINDS.at(kind)] * 10.0) / 10.0);
        text += written.data();
    }

    return count == kinds.size() ? text : "?";
}

// ---- Spells made here

struct Effect {
    int32_t effect;
    int32_t aura;
    int32_t misc;
    int32_t low;
    int32_t high;
};

/** A spell of the data with other effects: nothing of the character changes its numbers. */
static SpellRec MakeSpell(const std::vector<Effect>& effects) {
    SpellRec spell;
    g_spellDB.GetRecord(SPELL_FIREBALL, &spell);
    spell.m_spellClassSet = 0;
    spell.m_descriptionVariablesID = 0;
    spell.m_powerType = POWER_TYPE_MANA;
    spell.m_manaCost = 30;
    spell.m_manaCostPct = 0;
    spell.m_manaCostPerLevel = 0;
    spell.m_manaPerSecond = 4;
    spell.m_manaPerSecondPerLevel = 0;

    for (size_t i = 0; i < NUM_SPELL_EFFECTS; i++) {
        const Effect effect = i < effects.size() ? effects[i] : Effect();
        spell.m_effect[i] = effect.effect;
        spell.m_effectAura[i] = effect.aura;
        spell.m_effectMiscValue[i] = effect.misc;
        spell.m_effectBasePoints[i] = effect.low - 1;
        spell.m_effectDieSides[i] = effect.high - effect.low + 1;
        spell.m_effectRealPointsPerLevel[i] = 0.0f;
        spell.m_effectAuraPeriod[i] = effect.aura ? 2000 : 0;
    }

    return spell;
}

static std::string TextOf(SpellRec spell, const char* description, int32_t stacks = 1) {
    std::array<char, 1024> text;
    spell.m_description_lang = description;
    SpellParserParseText(&spell, text.data(), text.size(), 0, 0, 0, 0, stacks, 0);
    return text.data();
}

static std::string TextOf(int32_t id) {
    SpellRec spell;
    return g_spellDB.GetRecord(id, &spell) ? TextOf(spell, spell.m_description_lang) : "(none)";
}

static const std::vector<Effect> EFFECTS = {
    { SPELL_EFFECT_SCHOOL_DAMAGE, 0, 0, 10, 22 },
    { SPELL_EFFECT_APPLY_AURA, SPELL_AURA_PERIODIC_HEAL, 0, 1, 1 },
    { SPELL_EFFECT_DUMMY, 0, 0, 7, 7 },
};

struct Case {
    const char* description;
    const char* kinds;
    int32_t stacks = 1;
    int32_t powerType = POWER_TYPE_MANA;
};

static const std::vector<Case> CASES = {
    { "$s1, $m1, $M1, $s3, $m3", "dddd--" },
    { "$s1, $o2", "ddh", 3 },
    // With a decimal, and two that have one made whole by the client.
    { "$/4;S1, $/4;m1, $/4;M1, $/3;S2, $/4;s1", "ddddhdd" },
    { "$133s1, $133d", "dd-" },
    // Percentages.
    { "$s2%, $s2 %, $s2\xC2\xA0%, ${$m2}%, ${$m2}.1 %, $s2.", "-----h" },
    // Expressions: of one kind, of two, with an effect of no kind, and that read no effect.
    { "${$m1}, ${$m1*2.5}.2, ${0-$m1}, ${$m1+$133m1}, ${$m1+0.3*$AP}", "ddddd" },
    { "${$m1+$m2}, ${$m1+$m3}, ${$m3*2}, ${3*7}, ${$AP*0.3+100}, ${$d*1}", "------" },
    // Costs.
    { "$c, $p, ${$c*2}, ${$p*2}, ${$c+$m1}", "mmmm-" },
    { "$c, $p, ${$c*2}, ${$p*2}, ${$c+$m1}", "-----", 1, POWER_TYPE_ENERGY },
    { "$c, $p, ${$c*2}", "---", 1, POWER_TYPE_HEALTH },
    // The other numbers of a spell.
    { "$d, $t2, $h, $r, $a1, $n, $x1, $q1, $b1, $e1, $f1", "-----------" },
};

struct KindCase {
    Effect effect;
    char kind;
};

static std::vector<KindCase> KindCases() {
    std::vector<KindCase> cases;
    const auto Add = [&](char kind, int32_t misc, const std::vector<int32_t>& effects, const std::vector<int32_t>& auras) {
        for (const int32_t effect : effects) {
            cases.push_back({ { effect, 0, misc, 10, 10 }, kind });
        }

        for (const int32_t aura : auras) {
            cases.push_back({ { SPELL_EFFECT_APPLY_AURA, aura, misc, 10, 10 }, kind });
        }
    };

    // Numbers and not names: a name that moves in the lists of the client is seen here.
    Add('d', 0, { 2, 9, 17, 58, 121 }, { 3, 15, 43, 53 });
    Add('h', 0, { 10, 75 }, { 8 });
    Add('a', 0, {}, { 69, 97, 301 });
    Add('H', 0, {}, { 34, 161, 230 });
    Add('p', 0, {}, { 99, 124 });
    Add('s', 126, {}, { 13, 135 });
    Add('r', 32, {}, { 189 });
    Add('m', 0, { 8, 30, 62 }, { 24, 35, 85 });
    Add('-', 3, { 8, 30, 62 }, { 24, 35, 85 });
    Add('t', -1, {}, { 29 });
    Add('t', 4, {}, { 29 });
    Add('-', 5, {}, { 29 });
    Add('-', -2, {}, { 29 });
    Add('A', 1, {}, { 22, 83, 123, 143 });
    Add('R', 126, {}, { 22, 83, 123, 143 });
    Add('R', 64, {}, { 22 });
    Add('-', 127, {}, { 22, 83, 123, 143 });
    Add('-', 0, { 3, 24, 31, 136, 137 }, { 4, 22, 31, 79, 101, 137, 226 });

    for (const int32_t effect : { 6, 27, 35, 65, 119, 128, 129, 143 }) {
        cases.push_back({ { effect, SPELL_AURA_PERIODIC_DAMAGE, 0, 10, 10 }, 'd' });
    }

    // An aura counts only for an effect that puts one.
    cases.push_back({ { SPELL_EFFECT_DUMMY, SPELL_AURA_PERIODIC_DAMAGE, 0, 10, 10 }, '-' });
    return cases;
}

// ---- What is seen

struct Seen {
    std::vector<std::string> all; // the text of one spell of the data in seven, and of its aura
    std::vector<std::string> made;
    std::vector<std::string> costs;

    bool operator==(const Seen&) const = default;
};

static Seen s_real;
// A spell with a cost in mana, one in energy, and one in mana that goes on by the second.
static std::array<int32_t, 3> s_costs;

static std::vector<std::string> AllTexts() {
    std::vector<std::string> texts;

    for (int32_t i = 0; i < g_spellDB.GetNumRecords(); i += 7) {
        SpellRec spell;
        std::array<char, 2048> text;

        if (g_spellDB.GetRecordByIndex(i, &spell)) {
            SpellParserParseText(&spell, text.data(), text.size(), 0, 0, 0, 0, 1, 0);
            texts.emplace_back(text.data());
            SpellParserParseText(&spell, text.data(), text.size(), 0, 0, 0, 1, 2, 1);
            texts.emplace_back(text.data());
        }
    }

    return texts;
}

static std::vector<std::string> MadeTexts() {
    std::vector<std::string> texts;

    for (const Case& one : CASES) {
        SpellRec spell = MakeSpell(EFFECTS);
        spell.m_powerType = one.powerType;
        texts.push_back(TextOf(spell, one.description, one.stacks));
    }

    return texts;
}

/** The line of the cost, the second of the tooltip. */
static std::string CostLine(int32_t spell) {
    RunLua(("GameTooltip:SetOwner(UIParent, 'ANCHOR_NONE') GameTooltip:SetHyperlink('spell:" + std::to_string(spell) + "') SA_COST = GameTooltipTextLeft2:GetText() or '' GameTooltip:Hide()").c_str());
    std::string line;
    return LuaGlobal("SA_COST", line) ? line : "(nil)";
}

static Seen See() {
    return { AllTexts(), MadeTexts(), { CostLine(s_costs[0]), CostLine(s_costs[1]), CostLine(s_costs[2]) } };
}

static int32_t FindCost(int32_t powerType, bool eachSecond) {
    for (int32_t i = 0; i < g_spellDB.GetNumRecords(); i++) {
        SpellRec spell;

        if (g_spellDB.GetRecordByIndex(i, &spell) && spell.m_powerType == powerType && (spell.m_manaPerSecond > 0) == eachSecond && spell.m_manaCost > 0 && !spell.m_powerDisplayID && !(spell.m_attributes & SPELL_ATTR0::SPELL_ATTR0_IS_TRADESKILL)) {
            return spell.m_ID;
        }
    }

    return 0;
}

static std::string WithoutNumbers(const std::string& text) {
    std::string rest;

    for (const char letter : text) {
        if (!strchr("0123456789.", letter)) {
            rest += letter;
        }
    }

    return rest;
}

// ---- The rounds

static void Same(const std::string& what, const std::string& seen, const std::string& expected) {
    Check(seen == expected, "%s: \"%s\" (%s)", what.c_str(), seen.c_str(), expected.c_str());
}

static void CheckKinds() {
    Give(PRIMES);

    for (const KindCase& one : KindCases()) {
        const std::string name = "effect " + std::to_string(one.effect.effect) + ", aura " + std::to_string(one.effect.aura) + " of " + std::to_string(one.effect.misc);
        Same(name, TextOf(MakeSpell({ one.effect }), "$s1 ${$m1}"), Multiplied("10 10", std::string(2, one.kind)));
    }
}

static void CheckTexts() {
    // Through a variable of the data: inside an expression, then by itself.
    Check(ExtensionTables::g_amounts.set_factors(nullptr) == 1, "the real numbers are back");
    const std::string blizzard = TextOf(SPELL_BLIZZARD);
    const std::string renew = TextOf(SPELL_RENEW);
    Give(PRIMES);
    Same("a variable in an expression", TextOf(SPELL_BLIZZARD), Multiplied(blizzard, "d-"));
    Same("a variable", TextOf(SPELL_RENEW), Multiplied(renew, "h-"));

    const Seen seen = See();

    for (size_t i = 0; i < CASES.size(); i++) {
        Same(CASES[i].description, seen.made[i], Multiplied(s_real.made[i], CASES[i].kinds));
    }

    Same("a cost in mana", seen.costs[0], Multiplied(s_real.costs[0], "m"));
    Same("a cost in energy", seen.costs[1], Multiplied(s_real.costs[1], "-"));
    Same("a cost by the second", seen.costs[2], Multiplied(s_real.costs[2], "mm"));

    size_t changed = 0, damaged = 0;

    for (size_t i = 0; i < seen.all.size(); i++) {
        changed += seen.all[i] != s_real.all[i];
        damaged += WithoutNumbers(seen.all[i]) != WithoutNumbers(s_real.all[i]);
    }

    Check(changed > 1000 && !damaged, "%zu texts of the data have other numbers, and %zu another word", changed, damaged);
}

static void CheckShared() {
    Factors factors = AllOf(1.0);
    factors[EXT_AMOUNT_DAMAGE] = factors[EXT_AMOUNT_HEALING] = factors[EXT_AMOUNT_ARMOR] = factors[EXT_AMOUNT_RESISTANCE] = 4;
    Give(factors);
    Same("armor and magic of the same factor", TextOf(MakeSpell({ { SPELL_EFFECT_APPLY_AURA, SPELL_AURA_MOD_RESISTANCE, 127, 10, 10 } }), "$s1 ${$m1}"), "40 40");
    // The last two read an effect of no kind, then the cost, whose factor is 1.
    Same("damage and healing of the same factor", TextOf(MakeSpell(EFFECTS), "${$m1+$m2} ${$m1+$m3} ${$m1+$c}"), "44 17 40");
}

static void CheckWriting() {
    Factors factors = AllOf(1.5);
    factors[EXT_AMOUNT_DAMAGE] = 5e7;
    Give(factors, EXT_AMOUNTS_GROUPED, " ", ",");
    const SpellRec spell = MakeSpell(EFFECTS);
    Same("past 32 bits", TextOf(spell, "$m1, $M1, $/4;m1, $/4;M1, ${$m1*20}, ${0-$m1}"), "500 000 000, 1 100 000 000, 125 000 000, 275 000 000, 10 000 000 000, -500 000 000");
    // Half goes away from zero, and a decimal that is 0 is not written.
    Same("decimals", TextOf(spell, "$s2, ${$m2*1500}, ${$m2*2.5}.1, ${$m2*2}.1, ${$m2*1001}.1"), "2, 2 250, 3,8, 3, 1 501,5");
    Same("the plural is the one of the real number", TextOf(spell, "$s2 $lone:many; ${$m2*2} $lone:many;"), "2 one 3 many");

    factors[EXT_AMOUNT_DAMAGE] = 1e9;
    Give(factors, EXT_AMOUNTS_GROUPED, "<=====>");
    const std::string longest = TextOf(MakeSpell({ { SPELL_EFFECT_SCHOOL_DAMAGE, 0, 0, 2000000000, 2100000000 } }), "$s1.");
    std::string zeros;

    for (int i = 0; i < 5; i++) {
        zeros += "<=====>000";
    }

    Check(longest.starts_with("2<=====>000" + zeros) && longest.ends_with("2<=====>100" + zeros + "."), "two numbers of the longest are whole: \"%s\"", longest.c_str());
}

static void SceneAmountsSpells(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    StepsEnterWorld(script);
    script.After(2000, "the real texts", [] {
        s_costs = { FindCost(POWER_TYPE_MANA, false), FindCost(POWER_TYPE_ENERGY, false), FindCost(POWER_TYPE_MANA, true) };
        s_real = See();
        Check(s_real.all.size() > 1000 && s_costs[0] && s_costs[1] && s_costs[2], "%zu texts are kept, and three costs: \"%s\", \"%s\", \"%s\"", s_real.all.size(), s_real.costs[0].c_str(), s_real.costs[1].c_str(), s_real.costs[2].c_str());
    });
    script.After(100, "factors of 1", [] {
        Give(AllOf(1.0), EXT_AMOUNTS_SHORT | EXT_AMOUNTS_GROUPED, " ", ",");
        Check(See() == s_real, "each text is the same");
    });
    script.After(100, "the kind of each effect", CheckKinds);
    script.After(100, "a factor for each kind", CheckTexts);
    script.After(100, "kinds of the same factor", CheckShared);
    script.After(100, "how they are written", CheckWriting);
    script.After(100, "the extension goes", [] {
        ExtensionTables::AmountsForget();
        Check(See() == s_real, "each text is the same again");
    });
    StepsLogout(script);
    StepsQuit(script);
}

static SceneEntry s_amountsSpells("amounts-spells", "the numbers of the texts of the spells and of their cost, with the factors of an extension", SceneAmountsSpells);
