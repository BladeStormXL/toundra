#include "tools/scripted-world/AmountTexts.h"
#include "tools/scripted-world/ScriptedWorld.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <iterator>
#include <string>
#include <tuple>
#include <vector>
#include "engine/ui/frames/CScriptObject.h"
#include "game/data/Tables.h"
#include "game/data/cache/DBCacheInstances.h"
#include "game/data/cache/ItemStats.h"
#include "game/data/Types.h"
#include "game/data/records/GemPropertiesRec.h"
#include "game/data/records/ItemRandomSuffixRec.h"
#include "game/data/records/ItemRec.h"
#include "game/data/records/ScalingStatDistributionRec.h"
#include "game/data/records/SpellItemEnchantmentRec.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/players/Player.h"
#include "game/entities/units/Unit.h"
#include "game/extensions/Common.h"
#include "game/ui/tooltips/Tooltip.h"
#include "tools/scripted-world/Fields.h"

// Scene "amounts-items": the numbers in the tooltips of the items, in the difference with what is worn and in what is told
// of a beast, with the factors of an extension; then the names of the enchantments it writes. One item, whose record is
// changed before each look. The letters of the kinds are those of AmountTexts.h.

static const float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };
static constexpr uint32_t ENTRY_BOAR = 900041;

enum : uint16_t {
    F_UNIT_MINDAMAGE = +F_UNIT + CGUnitData::UNIT_FIELD_MINDAMAGE,
    F_UNIT_MAXDAMAGE = +F_UNIT + CGUnitData::UNIT_FIELD_MAXDAMAGE,
    F_UNIT_RESISTANCES = +F_UNIT + CGUnitData::UNIT_FIELD_RESISTANCES,
};

static uint32_t s_entry;
static WOWGUID s_beast;

static ItemStats_C& Record() {
    return *g_itemDBCache.GetRecord(static_cast<int32_t>(s_entry), WOWGUID(), nullptr, nullptr, false);
}

static CGUnitData& Me() {
    return ClntObjMgrGetActivePlayerObj().Fields();
}

static void Empty() {
    ItemStats_C& item = Record();
    std::ranges::fill(item.m_statType, 0);
    std::ranges::fill(item.m_statValue, 0);
    std::ranges::fill(item.m_damageMin, 0.0f);
    std::ranges::fill(item.m_damageMax, 0.0f);
    std::ranges::fill(item.m_damageType, 0);
    std::ranges::fill(item.m_resistances, 0);
    item.m_class = ITEM_CLASS::ITEM_CLASS_ARMOR;
    item.m_subClass = 1;
    item.m_inventoryType = INVTYPE_CHEST;
    item.m_requiredLevel = item.m_maxDurability = item.m_block = item.m_socketBonus = item.m_gemProperties = 0;
    item.m_scalingStatDistribution = item.m_scalingStatValue = 0;
    item.m_statsCount = 0;
    item.m_delay = 2600;
}

static void Stats(const std::vector<std::pair<uint32_t, int32_t>>& stats) {
    ItemStats_C& item = Record();
    item.m_statsCount = static_cast<int32_t>(stats.size());

    for (size_t i = 0; i < stats.size(); i++) {
        item.m_statType[i] = stats[i].first;
        item.m_statValue[i] = static_cast<uint32_t>(stats[i].second);
    }
}

static void Damage(uint32_t itemClass, float low, float high, uint32_t school = 0) {
    ItemStats_C& item = Record();
    item.m_class = itemClass;
    item.m_subClass = itemClass == ITEM_CLASS::ITEM_CLASS_WEAPON ? 10 : 2;
    item.m_inventoryType = itemClass == ITEM_CLASS::ITEM_CLASS_WEAPON ? INVTYPE_2HWEAPON : INVTYPE_AMMO;
    item.m_damageMin[0] = low;
    item.m_damageMax[0] = high;
    item.m_damageType[0] = school;
}

/** The lines of the tooltip after the first, without their colours. */
static std::string Lines() {
    RunLua("SA_LINES = '' for i = 2, GameTooltip:NumLines() do local l, r = _G['GameTooltipTextLeft' .. i], _G['GameTooltipTextRight' .. i] "
           "SA_LINES = SA_LINES .. '|' .. (l:GetText() or '') .. (r:IsShown() and r:GetText() and '>' .. r:GetText() or '') end "
           "SA_LINES = SA_LINES:gsub('|c%x%x%x%x%x%x%x%x', ''):gsub('|r', '') GameTooltip:Hide()");
    std::string lines;
    return LuaGlobal("SA_LINES", lines) ? lines : "(nil)";
}

static CGTooltip* OpenTooltip() {
    RunLua("GameTooltip:SetOwner(UIParent, 'ANCHOR_NONE')");
    return static_cast<CGTooltip*>(CScriptObject::GetScriptObjectByName("GameTooltip", CGTooltip::GetObjectType()));
}

static std::string ItemLines(const std::string& link = "") {
    OpenTooltip();
    RunLua(("GameTooltip:SetHyperlink('item:" + std::to_string(s_entry) + link + "')").c_str());
    return Lines();
}

/** As a merchant shows it: a record, and nobody's item. */
static std::string RecordLines() {
    const WOWGUID nobody = WOWGUID();
    OpenTooltip()->SetItem(static_cast<int32_t>(s_entry), &nobody, &nobody, 0, 0, 0, 0, nobody, 0, nullptr, 0, nullptr, 0, 0, 0);
    return Lines();
}

static std::string DifferenceLines() {
    CGItemStatsSummary summary;
    summary.Create();

    for (int32_t i = 0; i < STAT_SUMMARY_EMPTY_SOCKET_BLUE; i++) {
        summary.m_stats[i] = i % 2 ? 100 + i : -100 - i;
    }

    summary.m_serverFeralAttackPower = summary.m_stats[STAT_SUMMARY_FERAL_ATTACK_POWER];
    summary.m_dps = -12.5f;
    OpenTooltip()->SetItemDelta(&summary, 0);
    return Lines();
}

static std::string BeastLines() {
    OpenTooltip();
    RunLua("TargetUnit('Patient Boar') GameTooltip:SetUnit('target')");
    return Lines();
}

struct ItemAmountCase {
    const char* name;
    std::function<void()> make;
    const char* kinds;
    std::function<std::string()> look = [] { return ItemLines(); };
};

static const std::vector<ItemAmountCase> CASES = {
    { "armor and block", [] { Record().m_resistances[0] = 640; Record().m_block = 35; }, "Ab" },
    { "every school the same", [] { std::ranges::fill(Record().m_resistances, 12); }, "AR" },
    { "two schools", [] { Record().m_resistances[2] = 7; Record().m_resistances[4] = static_cast<uint32_t>(-9); }, "RR" },
    // In the order the client shows them.
    { "the first stats", [] { Stats({ { 4, 11 }, { 3, -12 }, { 7, 13 }, { 5, 14 }, { 6, 15 }, { 1, 16 }, { 0, 17 }, { 44, 18 }, { 13, 19 } }); }, "tttttHmrr" },
    { "the stats of effects", [] { Stats({ { 12, 11 }, { 35, 12 }, { 37, 13 }, { 38, 14 }, { 39, 15 }, { 45, 16 }, { 47, 17 }, { 48, 18 } }); }, "rrrppsRb" },
    { "the other stats of effects", [] { Stats({ { 41, 11 }, { 42, 12 }, { 43, 13 }, { 46, 14 } }); }, "ssm-H-" },
    { "a set of the level", [] {
         ItemStats_C& item = Record();
         item.m_scalingStatValue = ItemStats::BUDGET_PRIMARY | ItemStats::ARMOR_PLATE_CHEST | ItemStats::SPELL_POWER;

         for (int32_t i = 0; i < g_table<ScalingStatDistributionRec>.Size() && !item.m_scalingStatDistribution; i++) {
             const ScalingStatDistributionRec* row = g_table<ScalingStatDistributionRec>.At(i);
             std::vector<int32_t> stats;
             std::ranges::copy_if(row->m_statID, std::back_inserter(stats), [](int32_t stat) { return stat > 0; });
             std::ranges::sort(stats);
             item.m_scalingStatDistribution = stats == std::vector<int32_t>{ ITEM_MOD_STRENGTH, ITEM_MOD_STAMINA, ITEM_MOD_CRIT_RATING } ? row->m_id : 0;
         }
     }, "Att---rs" },
    { "the difference with what is worn", [] {}, "wARRRRRRpppp" "mH-ttttt----" "rrrrrrrrrrrrrrrrrrrrrrrrrr" "pssmrsH-Rb" "bm-------------H-" "------", DifferenceLines },
    { "a beast", [] {}, "-wwAHRRRRRR", BeastLines },
};

static std::vector<std::string> s_real;

static void MakeFeral() {
    Empty();
    Damage(ITEM_CLASS::ITEM_CLASS_WEAPON, 200.0f, 301.0f);
}

/** The tooltip of the weapon, then its difference with bare hands. */
static std::string FeralLines() {
    const auto was = Me().classId;
    Me().classId = CLASS_DRUID;
    MakeFeral();
    std::string lines = ItemLines();
    CGItemStatsSummary weapon, nothing;
    weapon.Create(&Record(), nullptr, 0);
    const CGItemStatsSummary difference = weapon - nothing;
    OpenTooltip()->SetItemDelta(&difference, 0);
    lines += " / " + Lines();
    RunLua(("SA_FERAL = tostring(GetItemStats('item:" + std::to_string(s_entry) + "').ITEM_MOD_FERAL_ATTACK_POWER_SHORT)").c_str());
    std::string script;
    LuaGlobal("SA_FERAL", script);
    Same("the attack power a script reads", script, "582");
    Me().classId = was;
    return lines;
}

static bool Holds(const std::string& lines, const std::string& part) {
    return lines.find(part) != std::string::npos;
}

/** Whether both the tooltip of the weapon and the difference hold this attack power. */
static bool HoldsFeral(const std::string& lines, int32_t attackPower) {
    const size_t both = lines.find(" / ");
    const std::string text = std::to_string(attackPower);
    return Holds(lines.substr(0, both), text) && Holds(lines.substr(both), "+" + text + " ");
}

static std::vector<std::string> See() {
    std::vector<std::string> seen;

    for (const ItemAmountCase& one : CASES) {
        Empty();
        one.make();
        seen.push_back(one.look());
    }

    seen.push_back(FeralLines());
    return seen;
}

static void CheckKinds() {
    Give(PRIMES);
    const std::vector<std::string> seen = See();

    for (size_t i = 0; i < CASES.size(); i++) {
        Same(CASES[i].name, seen[i], Multiplied(s_real[i], CASES[i].kinds));
    }

    // 250.5 in 2.6 seconds, 96.35 a second: 582 by points of the client, 1348 - 767 of a server.
    Check(HoldsFeral(s_real.back(), 582), "the attack power of the forms: \"%s\"", s_real.back().c_str());
    Check(HoldsFeral(seen.back(), 581 * 23), "the attack power of the forms, multiplied: \"%s\"", seen.back().c_str());
}

static void CheckDamage() {
    struct Weapon {
        uint32_t itemClass;
        float low, high;
        uint32_t school;
        const char* first;
        const char* last;
    };

    Factors factors = AllOf(1.0);
    factors[EXT_AMOUNT_WEAPON_DAMAGE] = 137;
    Give(factors, EXT_AMOUNTS_GROUPED, " ", ",");

    // 100 to 151 without a factor.
    for (const Weapon& one : { Weapon{ 2, 100.4f, 150.6f, 0, "13 754 - 20 633", "6 612,9" }, Weapon{ 2, 100.4f, 150.6f, 2, "13 754 - 20 633", "6 612,9" }, Weapon{ 2, 100.0f, 100.0f, 0, "13 700", "5 269,2" }, Weapon{ 6, 10.0f, 11.0f, 0, "1 438,5", "1 438,5" }, Weapon{ 6, 10.0f, 10.0f, 2, "1 370", "1 370" } }) {
        Empty();
        Damage(one.itemClass, one.low, one.high, one.school);
        const std::string lines = ItemLines();
        Check(Holds(lines, one.first) && Holds(lines, one.last), "a weapon: \"%s\" (%s, %s)", lines.c_str(), one.first, one.last);
    }

    Empty();
    Damage(ITEM_CLASS::ITEM_CLASS_WEAPON, 0.0f, 0.0f);
    Record().m_scalingStatValue = ItemStats::DAMAGE_TWO_HAND;
    const std::string scaled = ItemLines();
    ExtensionTables::g_amounts.set_factors(nullptr);
    const std::string real = ItemLines();
    Check(Holds(real, " - ") && Holds(scaled, " - ") && real != scaled, "a weapon of the level: \"%s\", \"%s\"", scaled.c_str(), real.c_str());
}

/** Products that a float leaves a hair off a whole number. */
static void CheckHairs() {
    struct Weapon {
        double factor;
        float low, high;
        const char* text;
    };

    for (const Weapon& one : { Weapon{ 1.4, 45.0f, 55.0f, "63 - 77" }, Weapon{ 1000, 1.3f, 2.4f, "1300 - 2400" }, Weapon{ 1000, 1.3004f, 2.4006f, "1300 - 2401" }, Weapon{ 1.1, 110.0f, 110.0f, "121" } }) {
        Give(AllOf(one.factor));
        Empty();
        Damage(ITEM_CLASS::ITEM_CLASS_WEAPON, one.low, one.high);
        const std::string lines = ItemLines();
        Check(Holds(lines, one.text), "a weapon by %g: \"%s\" (%s)", one.factor, lines.c_str(), one.text);
    }

    // The beast of 100 to 151, for a moment 45 to 110.
    CGUnitData& beast = Unit::Find(s_beast).Fields();
    beast.unitFieldMindamage = 45.0f;
    beast.unitFieldMaxdamage = 110.0f;

    for (const auto& [factor, least, most] : { std::tuple(1.4, "63", "154"), std::tuple(1.1, "49", "121") }) {
        Give(AllOf(factor));
        const std::string lines = BeastLines();
        Check(Holds(lines, std::string(least) + " - " + most), "a beast by %g: \"%s\"", factor, lines.c_str());
    }

    beast.unitFieldMindamage = 100.0f;
    beast.unitFieldMaxdamage = 151.0f;
    ExtensionTables::g_amounts.set_factors(nullptr);
}

static void CheckLarge() {
    Factors factors = AllOf(1.0);
    factors[EXT_AMOUNT_ARMOR] = factors[EXT_AMOUNT_WEAPON_DAMAGE] = factors[EXT_AMOUNT_STAT] = 1e9;
    Give(factors, EXT_AMOUNTS_GROUPED, " ");
    Empty();
    Damage(ITEM_CLASS::ITEM_CLASS_WEAPON, 100.0f, 200.0f);
    Record().m_resistances[0] = 640;
    Stats({ { 4, -55 } });
    const std::string lines = ItemLines();
    Check(Holds(lines, "100 000 000 000 - 200 000 000 000") && Holds(lines, "640 000 000 000") && Holds(lines, "-55 000 000 000"), "past 32 bits: \"%s\"", lines.c_str());
    ExtensionTables::g_amounts.set_factors(nullptr);
}

// ---- The enchantments

static uint32_t s_wrong;

static int WriteName(uint32_t enchantment, const char* name, int32_t value, char* out, uint32_t size) {
    s_wrong += !RefusesInside();

    if (value == 7777) {
        return 0;
    }

    snprintf(out, size, "<%u, %s, %d>", enchantment, name, value);
    return 1;
}

static int WriteTooMuch(uint32_t, const char*, int32_t, char* out, uint32_t size) {
    std::fill_n(out, size, 'x');
    return 1;
}

static int WriteNothing(uint32_t, const char*, int32_t, char*, uint32_t) {
    return 1;
}

static void CheckNames() {
    const SpellItemEnchantmentRec* bonus = nullptr;
    const GemPropertiesRec* gem = nullptr;
    const ItemRandomSuffixRec* suffix = nullptr;

    for (int32_t i = 0; i < g_table<GemPropertiesRec>.Size() && !bonus; i++) {
        gem = g_table<GemPropertiesRec>.At(i);
        bonus = g_table<SpellItemEnchantmentRec>.Find(gem->m_enchantID);
    }

    for (int32_t i = 0; i < g_table<ItemRandomSuffixRec>.Size() && !suffix; i++) {
        const ItemRandomSuffixRec* row = g_table<ItemRandomSuffixRec>.At(i);
        const SpellItemEnchantmentRec* first = g_table<SpellItemEnchantmentRec>.Find(row->m_enchantment[0]);
        suffix = first && Holds(first->m_name_lang, "$i") ? row : nullptr;
    }

    if (!bonus || !suffix) {
        Check(false, "the data has a gem and a suffix");
        return;
    }

    const auto look = [&] {
        Empty();
        Record().m_socketBonus = static_cast<uint32_t>(bonus->m_ID);
        const std::string worn = ItemLines(":0:0:0:0:0:-" + std::to_string(suffix->m_id) + ":1234");
        const std::string sold = RecordLines();
        Empty();
        Record().m_gemProperties = static_cast<uint32_t>(gem->m_id);
        return std::array{ worn, sold, ItemLines() };
    };

    const auto real = look();
    const std::string alone = "<" + std::to_string(bonus->m_ID) + ", " + bonus->m_name_lang + ", 0>";
    const std::string raw = g_table<SpellItemEnchantmentRec>.Find(suffix->m_enchantment[0])->m_name_lang;
    const std::string start = "<" + std::to_string(suffix->m_enchantment[0]) + ", " + raw + ", ";
    const ext_amounts_api& api = ExtensionTables::g_amounts;

    Check(api.set_enchantment_text(WriteName) == 1, "the function is taken");
    const auto named = look();
    Check(Holds(named[0], start) && Holds(named[0], alone) && !Holds(named[0], start + "0>"), "a suffix and a bonus: \"%s\"", named[0].c_str());
    Check(Holds(named[1], alone) && !Holds(named[1], start), "the bonus of a record: \"%s\"", named[1].c_str());
    Check(Holds(named[2], "|" + alone), "a gem: \"%s\"", named[2].c_str());

    // The factors leave the names alone.
    Give(PRIMES);
    Check(look() == named, "the same names with factors");
    api.set_factors(nullptr);

    api.set_enchantment_text(WriteTooMuch);
    const auto cut = look();
    Check(Holds(cut[1], std::string(1000, 'x')), "a name without an end is ended: %zu bytes", cut[1].size());
    api.set_enchantment_text(WriteNothing);
    Check(look() == real, "an empty name is the one of the client");
    api.set_enchantment_text(nullptr);
    Check(look() == real, "the names of the client are back");
    Check(!s_wrong && ExtensionTables::g_lua.state(), "the tables refuse inside the function only");
    api.set_enchantment_text(WriteName);
}

static void CheckBounds() {
    CGItemStatsSummary summary;
    summary.Create();

    for (const int32_t type : { -1, 7, 1000000 }) {
        summary.AddEnchantEffect(ITEM_ENCHANTMENT_EFFECT::ENCHANTMENT_EFFECT_RESISTANCE, type, 5);
    }

    for (const int32_t type : { -1, 49, 1000000 }) {
        summary.AddEnchantEffect(ITEM_ENCHANTMENT_EFFECT::ENCHANTMENT_EFFECT_STAT, type, 5);
    }

    Check(std::ranges::all_of(summary.m_stats, [](int32_t stat) { return !stat; }), "an enchantment of an unknown type adds nothing");
    summary.AddEnchantEffect(ITEM_ENCHANTMENT_EFFECT::ENCHANTMENT_EFFECT_RESISTANCE, 6, 5);
    summary.AddEnchantEffect(ITEM_ENCHANTMENT_EFFECT::ENCHANTMENT_EFFECT_STAT, 48, 5);
    Check(summary.m_stats[6] == 5 && summary.m_stats[STAT_SUMMARY_ITEM_MOD + 48] == 5, "the last known ones do");
}

static void MakeBeast() {
    Thing beast = MakeUnit(ENTRY_BOAR, 6100, "Patient Boar", PLACE[0] + 3.0f, PLACE[1] + 2.0f, PLACE[2], 0.0f);
    beast.Set(F_UNIT_DYNAMIC_FLAGS, UNIT_DYNAMIC_FLAGS::UNIT_DYNFLAG_EMPATHY_INFO).Set(F_UNIT_HEALTH, 12345).Set(F_UNIT_MAXHEALTH, 20000);
    beast.SetFloat(F_UNIT_MINDAMAGE, 100.0f).SetFloat(F_UNIT_MAXDAMAGE, 151.0f);

    for (uint16_t i = 0; i < SPELL_SCHOOL::NUM_SPELL_SCHOOLS; i++) {
        beast.Set(F_UNIT_RESISTANCES + i, 40 + i);
    }

    s_beast = WOWGUID{ beast.guid };
    Update().Create(beast).Send();
}

static void SceneAmountsItems(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    s_entry = ItemEntryFor(17, 60, "Scripted Thing");
    StepsEnterWorld(script);
    script.After(500, "an item and a beast", [] {
        ServerTellItem(s_entry);
        MakeBeast();
    });
    script.After(1500, "the real numbers", [] { s_real = See(); });
    script.After(100, "factors of 1", [] {
        Give(AllOf(1.0), EXT_AMOUNTS_SHORT | EXT_AMOUNTS_GROUPED, " ", ",");
        Check(See() == s_real, "each tooltip is the same");
    });
    script.After(100, "a factor for each kind", CheckKinds);
    script.After(100, "the damage of a weapon", CheckDamage);
    script.After(100, "products next to a whole number", CheckHairs);
    script.After(100, "past 32 bits", CheckLarge);
    script.After(100, "the names of the enchantments", CheckNames);
    script.After(100, "enchantments of no known type", CheckBounds);
    script.After(100, "the extension goes", [] {
        Give(PRIMES);
        ExtensionTables::AmountsForget();
        Check(See() == s_real && !ExtensionTables::g_amounts.set_enchantment_text(WriteName), "each tooltip is the same again, and nothing is served");
    });
    StepsLogout(script);
    StepsQuit(script);
}

static SceneEntry s_amountsItems("amounts-items", "the numbers in the tooltips of the items and of a beast, and the names of the enchantments, with an extension", SceneAmountsItems);
