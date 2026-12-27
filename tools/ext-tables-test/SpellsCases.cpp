// The table "spells" without a world: what it refuses, and the list of the held tools it keeps. What the five readers of
// the tools answer, and the texts of the spells of the game, belong to the scene "spells-table" of tools/scripted-world.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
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
#include "game/data/records/TotemCategoryRec.h"
#include "game/extensions/Common.h"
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

void SpellsCases() {
    Case("spells: size, version and places");
    CHECK(s_api.struct_size == 24 && s_api.version == 1);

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
}
