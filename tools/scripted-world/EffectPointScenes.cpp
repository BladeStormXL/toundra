#include "tools/scripted-world/AmountTexts.h"
#include "tools/scripted-world/ScriptedWorld.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <regex>
#include <string>
#include <tuple>
#include <vector>
#include "game/data/dbc/DBClient.h"
#include "game/data/records/SpellRec.h"
#include "game/entities/objects/Types.h"
#include "game/entities/units/AuraData.h"
#include "game/extensions/Common.h"
#include "game/extensions/Tables.h"
#include "game/spells/SpellEnums.h"
#include "game/ui/description-text/QuestTextParser.h"

// Scene "amounts-points": the points of the effects that an extension changes in the texts of the spells, as they are read
// and once a number is finished, then in the tooltip of an aura, which says whose it is.

static const float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };

enum : int32_t { SPELL_FIREBALL = 133, SPELL_RENEW = 139 };

static const ext_amounts_api& s_api = ExtensionTables::g_amounts;

// What the function was asked since the last text, and what it does.
static std::vector<ext_effect_points> s_asked;
static std::function<int(ext_effect_points&)> s_does;
static uint32_t s_wrong;

static int Points(ext_effect_points* points) {
    s_asked.push_back(*points);
    s_wrong += !RefusesInside();
    return s_does(*points);
}

static int Set(ext_effect_points& points, float lowest, float highest, int answer) {
    points.lowest = lowest;
    points.highest = highest;
    return answer;
}

/** 10 to 22 of damage, 100 each 2 seconds for 10 seconds, and 7 of no kind. */
static SpellRec MakeSpell() {
    constexpr std::array<int32_t, 3> LOW = { 10, 100, 7 }, HIGH = { 22, 100, 7 };
    constexpr std::array<int32_t, 3> EFFECT = { SPELL_EFFECT_SCHOOL_DAMAGE, SPELL_EFFECT_APPLY_AURA, SPELL_EFFECT_DUMMY };
    SpellRec spell;
    g_spellDB.GetRecord(SPELL_FIREBALL, &spell);
    spell.m_spellClassSet = 0;
    spell.m_descriptionVariablesID = 0;

    for (size_t i = 0; i < NUM_SPELL_EFFECTS; i++) {
        spell.m_effect[i] = EFFECT[i];
        spell.m_effectAura[i] = i == 1 ? SPELL_AURA_PERIODIC_HEAL : 0;
        spell.m_effectBasePoints[i] = LOW[i] - 1;
        spell.m_effectDieSides[i] = HIGH[i] - LOW[i] + 1;
        spell.m_effectRealPointsPerLevel[i] = 0.0f;
        spell.m_effectAuraPeriod[i] = i == 1 ? 2000 : 0;
    }

    return spell;
}

static std::string TextOf(const char* description, int32_t stacks = 1, int32_t pet = 0) {
    std::array<char, 1024> text;
    SpellRec spell = MakeSpell();
    spell.m_description_lang = description;
    s_asked.clear();
    SpellParserParseText(&spell, text.data(), text.size(), pet, 0, 0, 0, stacks, 0);
    return text.data();
}

/** The numbers of a text, whatever its language. */
static std::string NumbersOf(const std::string& text) {
    static const std::regex NUMBER("[0-9]+(\\.[0-9]+)?");
    std::string all;

    for (std::sregex_iterator number(text.begin(), text.end(), NUMBER); number != std::sregex_iterator(); ++number) {
        all += (all.empty() ? "" : " ") + number->str();
    }

    return all;
}

/** What was asked, "0:1" for the points of the second effect, "1:6" for a number that reads the last two. */
static std::string Asked() {
    std::string all;

    for (const ext_effect_points& points : s_asked) {
        all += (all.empty() ? "" : " ") + std::to_string(points.stage) + ":" + std::to_string(points.stage == EXT_POINTS_READ ? points.effect : points.effects);
    }

    return all;
}

static void Expect(const char* description, const char* text, const char* asked, int32_t stacks = 1) {
    Same(description, NumbersOf(TextOf(description, stacks)), text);
    Same("asked", Asked(), asked);
}

static void CheckAsked() {
    s_does = [](ext_effect_points&) { return 0; };
    Check(s_api.set_effect_points(Points) == 1, "the function is taken");
    Expect("$s1, $m1, $M1", "10 22 10 22", "0:0 1:1 0:0 1:1 0:0 1:1");
    Expect("$s2 $s3 $o2", "100 7 200", "0:1 1:2 0:2 1:4 0:1 1:2");
    Expect("${$m2+$m3} ${$m1*2} ${3*7} ${$d*1} $d", "107 20 21 4 4", "0:1 0:2 1:6 0:0 1:1");
    const ext_effect_points& last = s_asked.back();
    Check(last.struct_size == sizeof(ext_effect_points) && last.spell == SPELL_FIREBALL && last.stacks == 1 && !last.pet && !last.unit && last.slot == EXT_NO_SLOT, "a text that is no aura has no unit");
    Same("a spell of the pet", TextOf("$m1 ${$m2}", 1, 1), "10 100");
    Check(s_asked.size() == 4 && std::ranges::all_of(s_asked, [](const ext_effect_points& points) { return points.pet == 1; }), "each of its %zu questions says so", s_asked.size());
}

static void CheckRead() {
    // The stacks multiply a changed number, or not.
    s_does = [](ext_effect_points& points) { return points.stage == EXT_POINTS_READ ? Set(points, 5, 5, 1) : 0; };
    Same("the stacks multiply it", TextOf("$s1 $m1 $s2 ${$m1+$m2}", 3), "15 15 15 30");
    Check(s_asked.front().stacks == 3 && s_asked.front().highest == 22, "what the function is given: %u stacks, up to %g", s_asked.front().stacks, s_asked.front().highest);
    s_does = [](ext_effect_points& points) { return points.stage == EXT_POINTS_READ ? Set(points, 5, 5, 2) : 0; };
    Same("the stacks are in it", TextOf("$s1 $m1 $s2 ${$m1+$m2} $o2", 3), "5 5 5 10 10");
}

static void CheckFinished() {
    s_does = [](ext_effect_points& points) { return points.stage == EXT_POINTS_FINISHED ? Set(points, points.lowest / 2, points.highest / 2, 1) : 0; };
    Same("by half", TextOf("$m1, $M1, $s2, $o2, $s3, $m3, ${$m2}, ${$m3*1.5}.2, ${$m1}.1, $s3%, ${3*7}", 2), "10, 22, 100, 200, 7, 7, 100, 10.5, 10, 7%, 21");
    Same("by half, not whole", TextOf("$s3, $m3, $M3, $S3, $s3%, ${$m3}, ${$m3*1.5}.2, ${0-$m3}"), "3.5, 3.5, 3.5, 3.5, 3.5%, 3.5, 5.3, -3.5");
    // Whole numbers that have no tenths in a float.
    s_does = [](ext_effect_points& points) { return points.stage == EXT_POINTS_FINISHED ? Set(points, 3355445, 16777215, 1) : 0; };
    Same("large numbers", TextOf("$m3 $M3 ${$m3}"), "3355445 16777215 3355445");
    s_does = [](ext_effect_points& points) { return points.stage == EXT_POINTS_FINISHED ? Set(points, 5.5f, 11, 2) : 0; };
    Same("the two ends", NumbersOf(TextOf("$s1")), "5.5 11.0");
    s_does = [](ext_effect_points& points) { return points.stage == EXT_POINTS_FINISHED ? Set(points, 1, 1, 1) : 0; };
    Same("the plural is its own", TextOf("$s1 $lone:many; ${$m2} $lone:many;"), "1 one 1 one");
}

static void CheckFactors() {
    s_does = [](ext_effect_points& points) { return points.stage == EXT_POINTS_FINISHED ? Set(points, points.lowest / 4, points.highest / 4, 1) : 0; };
    Factors factors = AllOf(1.0);
    factors[EXT_AMOUNT_DAMAGE] = 1000;
    factors[EXT_AMOUNT_HEALING] = 3;
    Give(factors, EXT_AMOUNTS_GROUPED, " ", ",");
    Same("the factors come after", TextOf("$m1 $M1 $s2 ${$m1*2} ${$m2+1} $s3"), "2 500 5 500 75 5 000 75,9 1.8");
    s_api.set_factors(nullptr);
}

static void CheckOtherSpells() {
    s_does = [](ext_effect_points& points) { return points.spell == SPELL_RENEW ? Set(points, 40, 40, 1) : 0; };
    Same("another spell by its name", TextOf("$139m1 $m1 ${$139m1+$m1}", 2), "40 20 40");
    Check(s_asked[0].spell == SPELL_RENEW && s_asked[2].spell == SPELL_FIREBALL && s_asked.back().spell == SPELL_RENEW && s_asked.back().effects == 1, "each is asked with its spell");
    // Written through a variable of its text.
    s_does = [](ext_effect_points& points) { return points.stage == EXT_POINTS_FINISHED ? Set(points, 4321, 4321, 1) : 0; };
    SpellRec renew;
    std::array<char, 1024> text = {};
    g_spellDB.GetRecord(SPELL_RENEW, &renew);
    SpellParserParseText(&renew, text.data(), text.size(), 0, 0, 0, 0, 1, 0);
    Check(std::string(text.data()).find("4321") != std::string::npos, "a variable: \"%s\"", text.data());
}

static void CheckRefused() {
    const std::string text = "$s1 $s2 $o2 ${$m1*2}";
    s_api.set_effect_points(nullptr);
    const std::string real = TextOf(text.c_str());
    Check(s_asked.empty(), "nothing is asked without a function");
    s_api.set_effect_points(Points);
    constexpr float NOTHING = std::numeric_limits<float>::quiet_NaN();

    for (const auto& [lowest, highest, answer] : { std::tuple(NOTHING, 5.0f, 1), std::tuple(5.0f, NOTHING, 2), std::tuple(2e9f, 5.0f, 1), std::tuple(5.0f, -INFINITY, 1), std::tuple(5.0f, 5.0f, 3), std::tuple(5.0f, 5.0f, 0) }) {
        s_does = [=](ext_effect_points& points) { return Set(points, lowest, highest, answer); };
        Same("an answer of no use", TextOf(text.c_str()), real);
    }
}

// ---- The tooltip of an aura

static int32_t s_aura;
constexpr uint8_t AURA_SLOT = 5;

/** An aura with stacks whose text holds the points of its first effect and no other number. */
static int32_t FindAura() {
    constexpr uint32_t HIDDEN = SPELL_ATTR0::SPELL_ATTR0_PASSIVE | SPELL_ATTR0::SPELL_ATTR0_DO_NOT_DISPLAY_SPELLBOOK_AURA_ICON_COMBAT_LOG;

    for (int32_t i = 0; i < g_spellDB.GetNumRecords(); i++) {
        SpellRec spell;

        if (!g_spellDB.GetRecordByIndex(i, &spell) || spell.m_cumulativeAura < 3 || !spell.m_auraDescription || (spell.m_attributes & HIDDEN) || (spell.m_attributesEx & SPELL_ATTR1::SPELL_ATTR1_NO_AURA_ICON) || spell.m_attributesExE || spell.m_attributesExF || spell.m_requiredAuraVision) {
            continue;
        }

        const std::string text = spell.m_auraDescription;

        if (std::ranges::count(text, '$') == 1 && text.find("$s1") != std::string::npos && std::ranges::none_of(text, [](char letter) { return letter == '0' || (letter >= '2' && letter <= '9'); })) {
            return spell.m_ID;
        }
    }

    return 0;
}

static std::string AuraLine() {
    s_asked.clear();
    RunLua("GameTooltip:SetOwner(UIParent, 'ANCHOR_NONE') GameTooltip:SetUnitAura('player', 1, 'HELPFUL') SA_AURA = GameTooltipTextLeft2:GetText() or '' GameTooltip:Hide()");
    std::string line;
    return LuaGlobal("SA_AURA", line) ? line : "(nil)";
}

static bool OfTheAura(const ext_effect_points& points) {
    return points.unit == g_server.player.guid && points.slot == AURA_SLOT && points.stacks == 3 && points.spell == static_cast<uint32_t>(s_aura);
}

static void CheckAura() {
    s_does = [](ext_effect_points& points) { return points.stage == EXT_POINTS_READ && points.unit ? Set(points, 123.5f, 123.5f, 2) : 0; };
    const std::string line = AuraLine();
    Check(!s_asked.empty() && std::ranges::all_of(s_asked, OfTheAura), "the text of aura %d is asked %zu times with its unit, its slot and its stacks", s_aura, s_asked.size());
    Same("the amount of the aura", NumbersOf(line), "123.5");
    s_does = [](ext_effect_points& points) { return Set(points, 123.5f, 123.5f, points.unit ? 1 : 0); };
    Same("the finished one", NumbersOf(AuraLine()), "123.5");
    Same("nothing is left of it for a spell", TextOf("$m1"), "10");
    Check(!s_asked.empty() && std::ranges::none_of(s_asked, OfTheAura) && s_asked.front().slot == EXT_NO_SLOT, "a spell shown after it has no unit");
}

static void SceneAmountsPoints(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    StepsEnterWorld(script);
    script.After(500, "an aura with three stacks", [] {
        s_aura = FindAura();
        Check(s_aura != 0, "the data has such an aura");
        SendAuras(g_server.player.guid, { { AURA_SLOT, static_cast<uint32_t>(s_aura), static_cast<uint8_t>(AURA_FLAG_EFFECT_0 | AURA_FLAG_CANCELABLE | AURA_FLAG_SELF_CAST), 80, 3, 0, 0 } }, true);
    });
    script.After(1000, "what is asked", CheckAsked);
    script.After(100, "the points as they are read", CheckRead);
    script.After(100, "the finished numbers", CheckFinished);
    script.After(100, "with factors", CheckFactors);
    script.After(100, "other spells", CheckOtherSpells);
    script.After(100, "answers of no use", CheckRefused);
    script.After(100, "the tooltip of an aura", CheckAura);
    script.After(100, "the extension goes", [] {
        Check(!s_wrong && ExtensionTables::g_lua.state(), "the tables refuse inside the function only");
        ExtensionTables::AmountsForget();
        s_does = [](ext_effect_points& points) { return Set(points, 5, 5, 2); };
        Same("the real number", TextOf("$m1"), "10");
        Check(s_asked.empty() && !s_api.set_effect_points(Points) && !ExtensionTables::g_effectPoints, "nothing is asked, and nothing is served");
    });
    StepsLogout(script);
    StepsQuit(script);
}

static SceneEntry s_amountsPoints("amounts-points", "the points of the effects an extension changes in the texts of the spells and of an aura", SceneAmountsPoints);
