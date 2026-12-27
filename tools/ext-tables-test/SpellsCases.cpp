// The table "spells" without a world: what it refuses, the list of the held tools and the attack policy it keeps. What the
// five readers of the tools answer, and the texts of the spells of the game, belong to the scene "spells-table" of
// tools/scripted-world, a fight to the scene "auto-attack".
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <thread>
#include <vector>
#include "engine/formats/tables/StockTable.h"
#include "engine/formats/tables/Table.h"
// The test fills a table by hand, which only its own code does otherwise.
#define private public
#include "game/data/dbc/RecordTable.h"
#undef private
#include "game/data/dbc/DBClient.h"
#include "game/data/records/SpellRec.h"
#include "game/data/records/TotemCategoryRec.h"
#include "game/extensions/Common.h"
#include "game/extensions/SpellReplacements.h"
#include "game/extensions/Tables.h"
#include "tools/ext-tables-test/Checks.h"

static const ext_spells_api& s_api = ExtensionTables::g_spells;

/// As many categories as a list takes, the first of them 100.
static void FillCategories() {
    std::vector<TotemCategoryRec> rows;
    std::vector<uint32_t> ids;

    for (uint32_t i = 0; i < EXT_HELD_TOOLS_MOST; i++) {
        ids.push_back(100 + i);
        rows.push_back({ static_cast<int32_t>(100 + i), "", 1, 1 << i });
    }

    g_totemCategoryDB.m_read.rows = std::move(rows);
    g_totemCategoryDB.m_index.Build(ids);
}

static int Hold(const std::vector<uint32_t>& categories) {
    return s_api.set_held_tools(categories.data(), static_cast<uint32_t>(categories.size()));
}

// ---- The spells that replace others

using ExtensionTables::SpellReplacement;

enum : int32_t { REPLACE = ExtensionTables::AURA_REPLACE_ACTION_SPELLS, REPLACE_INSTANT = ExtensionTables::AURA_REPLACE_ACTION_SPELLS_INSTANT };

static SpellRec Spell(int32_t id, int32_t family = 0, int32_t classMask = 0, bool isPassive = false) {
    SpellRec spell = {};
    spell.m_ID = id;
    spell.m_spellClassSet = family;
    spell.m_spellClassMask[1] = classMask;
    spell.m_attributes = isPassive ? SPELL_ATTR0::SPELL_ATTR0_PASSIVE : static_cast<SPELL_ATTR0>(0);
    return spell;
}

/// The spell of an aura that says it in its second effect.
static SpellRec Aura(int32_t kind, int32_t newSpell, int32_t replaced, int32_t family = 0, int32_t mask = 0) {
    SpellRec spell = Spell(9000, family);
    spell.m_effectAura[1] = kind;
    spell.m_effectBasePoints[1] = newSpell - 1;
    spell.m_effectDieSides[1] = 1;
    spell.m_effectMiscValue[1] = replaced;
    spell.m_effectSpellClassMaskB[1] = mask;
    return spell;
}

static void FillSpells(std::vector<SpellRec> rows) {
    std::vector<uint32_t> ids;

    for (const SpellRec& row : rows) {
        ids.push_back(static_cast<uint32_t>(row.m_ID));
    }

    g_spellDB.m_read.rows = std::move(rows);
    g_spellDB.m_index.Build(ids);
}

/// The auras as the client reads them: all of the first kind, then all of the second.
static std::vector<SpellReplacement> Read(const std::vector<SpellRec>& auras) {
    std::vector<SpellReplacement> found;

    for (const int32_t kind : { REPLACE, REPLACE_INSTANT }) {
        for (const SpellRec& aura : auras) {
            const auto replacement = ExtensionTables::ReplacementOf(aura, 1);

            if (aura.m_effectAura[1] == kind && replacement) {
                found.push_back(*replacement);
            }
        }
    }

    return found;
}

/// The server's rule, written as the server has it: whether it lets a player who knows `known` cast `spell`.
static bool ServerAllows(int32_t spell, int32_t known, const std::vector<SpellRec>& auras) {
    struct Override {
        const SpellRec* newSpell;
        uint32_t replaced;
        const SpellRec* aura;
    };

    std::vector<Override> overrides;

    for (const SpellRec& aura : auras) {
        const int32_t points = aura.m_effectBasePoints[1], sides = aura.m_effectDieSides[1];

        if (points < 0 || sides < 0 || sides > 1) {
            continue;
        }

        if (const SpellRec* newSpell = g_spellDB.GetRecord(points + sides)) {
            overrides.push_back({ newSpell, static_cast<uint32_t>(aura.m_effectMiscValue[1]), &aura });
        }
    }

    const auto passive = [](const SpellRec* rec) { return (rec->m_attributes & SPELL_ATTR0::SPELL_ATTR0_PASSIVE) != 0; };
    std::vector<const SpellRec*> castable = { g_spellDB.GetRecord(known) };
    std::vector<bool> followed(overrides.size());

    if (passive(castable[0])) {
        return false;
    }

    for (bool progress = true; progress;) {
        progress = false;

        for (size_t i = 0; i < overrides.size(); i++) {
            const Override& one = overrides[i];
            const bool replaces = std::ranges::any_of(castable, [&](const SpellRec* rec) {
                if (one.replaced) {
                    return static_cast<uint32_t>(rec->m_ID) == one.replaced;
                }

                return one.aura->m_spellClassSet && rec->m_spellClassSet == one.aura->m_spellClassSet && (rec->m_spellClassMask[1] & one.aura->m_effectSpellClassMaskB[1]) != 0;
            });

            if (followed[i] || passive(one.newSpell) || !replaces) {
                continue;
            }

            if (one.newSpell->m_ID == spell) {
                return true;
            }

            followed[i] = true;
            castable.push_back(one.newSpell);
            progress = true;
        }
    }

    return false;
}

static void ReplacementCases() {
    // 1 to 8 of the family 3, each with a bit of the class mask; 9 and 10 passive; 11 to 14 of the family 4; 15 of none.
    std::vector<SpellRec> spells;

    for (int32_t id = 1; id <= 15; id++) {
        spells.push_back(Spell(id, id <= 10 ? 3 : id <= 14 ? 4 : 0, 1 << ((id - 1) % 8), id == 9 || id == 10));
    }

    FillSpells(spells);
    const auto follow = [](const std::vector<SpellRec>& auras, int32_t spell) { return ExtensionTables::FollowReplacements(Read(auras), spell); };

    Case("spells: what an aura puts in the place of a spell");
    CHECK(follow({}, 1) == 1 && follow({ Aura(REPLACE, 2, 1) }, 1) == 2 && follow({ Aura(REPLACE, 2, 1) }, 2) == 2 && follow({ Aura(REPLACE, 2, 1) }, 3) == 3);
    CHECK(follow({ Aura(REPLACE, 12, 0, 3, 5) }, 1) == 12 && follow({ Aura(REPLACE, 12, 0, 3, 5) }, 3) == 12 && follow({ Aura(REPLACE, 12, 0, 3, 5) }, 2) == 2 && follow({ Aura(REPLACE, 12, 0, 3, 5) }, 11) == 11);
    // No family and an empty mask name nothing, where a modifier would name all.
    CHECK(follow({ Aura(REPLACE, 2, 0, 0, -1) }, 15) == 15 && follow({ Aura(REPLACE, 2, 0, 3, 0) }, 1) == 1);
    CHECK(follow({ Aura(REPLACE, 3, 2), Aura(REPLACE, 2, 1) }, 1) == 3 && follow({ Aura(REPLACE_INSTANT, 3, 2), Aura(REPLACE, 2, 1) }, 1) == 3);
    CHECK(follow({ Aura(REPLACE_INSTANT, 3, 1), Aura(REPLACE, 2, 1) }, 1) == 2 && follow({ Aura(REPLACE, 3, 1), Aura(REPLACE, 2, 1) }, 1) == 3);

    Case("spells: a loop ends, and two auras swap two spells");
    CHECK(follow({ Aura(REPLACE, 2, 1), Aura(REPLACE, 1, 2) }, 1) == 2 && follow({ Aura(REPLACE, 2, 1), Aura(REPLACE, 1, 2) }, 2) == 1);
    CHECK(follow({ Aura(REPLACE, 1, 1) }, 1) == 1 && follow({ Aura(REPLACE, 2, 0, 3, -1) }, 2) == 2 && follow({ Aura(REPLACE, 2, 1), Aura(REPLACE, 3, 2), Aura(REPLACE, 1, 3) }, 1) == 3);

    Case("spells: an aura that names no spell to put there");
    {
        SpellRec dice = Aura(REPLACE, 2, 1), low = dice, none = Aura(REPLACE, 2, 1);
        dice.m_effectDieSides[1] = 2;
        low.m_effectBasePoints[1] = -1;
        none.m_effectBasePoints[1] = 2;
        none.m_effectDieSides[1] = 0;
        CHECK(Read({ dice, low, Aura(REPLACE, 0x7FFFFFFF, 1), Aura(REPLACE, 777, 1), Aura(REPLACE, 9, 1), Aura(331, 2, 1) }).empty());
        CHECK(follow({ none }, 1) == 2 && follow({ Aura(REPLACE, 2, 9) }, 9) == 9 && follow({ Aura(REPLACE, 2, 777) }, 777) == 777);
    }

    Case("spells: the server lets the player cast what the client casts");
    {
        std::mt19937 random(7);
        const auto any = [&](int32_t from, int32_t to) { return from + static_cast<int32_t>(random() % static_cast<uint32_t>(to - from + 1)); };
        uint32_t refused = 0, missed = 0, replaced = 0;

        for (uint32_t turn = 0; turn < 20000; turn++) {
            std::vector<SpellRec> auras;

            for (int32_t i = any(1, 5); i; i--) {
                auras.push_back(Aura(any(REPLACE, REPLACE_INSTANT), any(1, 16), any(0, 2) ? any(1, 15) : 0, any(0, 4), any(0, 255)));
            }

            const int32_t known = any(1, 15);
            const int32_t cast = follow(auras, known);
            bool other = false;

            for (int32_t spell = 1; spell <= 15; spell++) {
                other = other || (spell != known && ServerAllows(spell, known, auras));
            }

            replaced += cast != known;
            refused += cast != known && !ServerAllows(cast, known, auras);
            missed += cast == known && other;
        }

        printf("  %u replaced of 20000\n", replaced);
        CHECK(replaced > 2000);
        CHECK(!refused && !missed);
    }

    Case("spells: the switch, with nobody in the world");
    {
        const auto told = [] { CHECK(!"told of nothing"); };
        CHECK(!ExtensionTables::g_readReplacements && s_api.replacement(1) == 1 && s_api.replacement(0) == 0 && s_api.replacement(0xFFFFFFFF) == 0xFFFFFFFF);
        CHECK(s_api.set_replacements_changed(told) == 1 && s_api.set_replacements(1) == 1 && s_api.set_replacements(7) == 1 && ExtensionTables::g_readReplacements);
        CHECK(!ExtensionTables::g_replacements && s_api.replacement(1) == 1);
        std::thread([&]() { CHECK(!s_api.set_replacements(0) && !s_api.replacement(1) && !s_api.set_replacements_changed(nullptr)); }).join();
        ExtensionTables::ReplacementsRead();
        CHECK(ExtensionTables::g_readReplacements && s_api.set_replacements(0) == 1 && !ExtensionTables::g_readReplacements && s_api.set_replacements_changed(nullptr) == 1);
    }

    FillSpells({});
}

static void AttackPolicyCases() {
    Case("spells: the attack policy, with nobody in the world");
    const auto policy = [] { return ExtensionTables::g_attackPolicy; };
    CHECK(!policy() && s_api.set_attack_policy(0) == 1 && !policy());
    CHECK(s_api.set_attack_policy(EXT_ATTACK_KEEP_ASKED) == 1 && policy() == 1 && s_api.set_attack_policy(EXT_ATTACK_SHOOT_MOVING) == 1 && policy() == 2);
    // An unknown flag, or another thread: refused, with the policy as it was.
    CHECK(!s_api.set_attack_policy(4) && !s_api.set_attack_policy(EXT_ATTACK_KEEP_ASKED | 0x80000000u) && policy() == 2);
    std::thread([&]() { CHECK(!s_api.set_attack_policy(0) && !s_api.set_attack_policy(3)); }).join();
    CHECK(policy() == 2 && s_api.set_attack_policy(EXT_ATTACK_KEEP_ASKED | EXT_ATTACK_SHOOT_MOVING) == 1 && policy() == 3 && s_api.set_attack_policy(0) == 1 && !policy());
}

void SpellsCases() {
    Case("spells: size, version and places");
    CHECK(s_api.struct_size == 56 && s_api.version == 1);

    Case("spells: no description without a player in the world");
    {
        std::array<char, 8> out;
        out.fill('x');
        CHECK(!s_api.description(133, out.data(), out.size()) && !s_api.description(0, out.data(), out.size()) && !s_api.description(0xFFFFFFFF, out.data(), out.size()));
        CHECK(!s_api.description(133, nullptr, 8) && !s_api.description(133, out.data(), 0));
        CHECK(std::ranges::all_of(out, [](char letter) { return letter == 'x'; }));
    }

    Case("spells: the list of the held tools");
    {
        // The client has read no table yet: no number is a category, and an empty list is one all the same.
        CHECK(Hold({ 100 }) == 0 && s_api.set_held_tools(nullptr, 0) == 1 && ExtensionTables::g_heldTools == 0);
        FillCategories();
        CHECK(Hold({ 100, 101 }) == 1 && ExtensionTables::g_heldTools == 2);
        CHECK(Hold({ 100, 101 }) == 1 && ExtensionTables::g_heldTools == 2);

        // Refused, with the list as it was.
        std::vector<uint32_t> all;

        for (uint32_t i = 0; i < EXT_HELD_TOOLS_MOST; i++) {
            all.push_back(100 + i);
        }

        std::vector<uint32_t> more = all;
        more.push_back(100);
        CHECK(Hold(more) == 0 && s_api.set_held_tools(nullptr, 1) == 0 && s_api.set_held_tools(all.data(), 0xFFFFFFFF) == 0);
        CHECK(Hold({ 100, 99 }) == 0 && Hold({ 0 }) == 0 && Hold({ 0xFFFFFFFF }) == 0 && Hold({ 102, 103, 104, 116 }) == 0);
        CHECK(ExtensionTables::g_heldTools == 2);
        std::thread([&]() { CHECK(Hold(all) == 0 && s_api.set_held_tools(nullptr, 0) == 0); }).join();
        CHECK(ExtensionTables::g_heldTools == 2);

        CHECK(Hold(all) == 1 && ExtensionTables::g_heldTools == EXT_HELD_TOOLS_MOST);
        // Without a player there is no bag of their own.
        int32_t mask = 1;
        CHECK(!ExtensionTables::HoldsTool(nullptr, *g_totemCategoryDB.GetRecord(100), mask) && mask == 1);
        CHECK(s_api.set_held_tools(nullptr, 0) == 1 && ExtensionTables::g_heldTools == 0);
    }

    ReplacementCases();
    AttackPolicyCases();
}
