// The rows that are used one after another from the first: the keys of a lift, the points of a flight, and the areas of a
// building, which are searched by halves. What the client finds must be what a look at every row finds, in the order of the
// file: a row too many, one too few or two that changed places each fail here.
#include <algorithm>
#include <cstdint>
#include <map>
#include <span>
#include <tuple>
#include <utility>
#include <vector>
#include "game/data/RowRuns.h"
#include "game/data/Tables.h"
#include "game/data/records/TaxiPathNodeRec.h"
#include "game/data/records/TransportAnimationRec.h"
#include "game/data/records/TransportRotationRec.h"
#include "game/data/records/WMOAreaTableRec.h"
#include "game/ui/map/TaxiMapFrame.h"
#include "game/world/map/CMap.h"
#include "tools/ext-tables-test/Checks.h"

/// Whether a run is the rows of an owner, all of them and no other, in the order of the table.
template <class Row>
static bool IsRunOf(std::span<const Row> run, std::span<const Row> rows, int32_t Row::*owner, int32_t id) {
    size_t found = 0;

    for (const Row& row : rows) {
        if (row.*owner == id && (found >= run.size() || &run[found++] != &row)) {
            return false;
        }
    }

    return found == run.size();
}

/// A table of keys of lifts, by the lift of each row.
static std::vector<TransportAnimationRec> KeysOf(const std::vector<int32_t>& lifts) {
    std::vector<TransportAnimationRec> keys;

    for (const int32_t lift : lifts) {
        TransportAnimationRec key = {};
        key.m_ID = static_cast<int32_t>(keys.size());
        key.m_TransportID = lift;
        keys.push_back(key);
    }

    return keys;
}

void RunsCases() {
    Case("runs: the rows of an owner, from a table made here");
    const auto owner = &TransportAnimationRec::m_TransportID;

    for (const std::vector<int32_t>& lifts : std::vector<std::vector<int32_t>>{ {}, { 4 }, { 4, 4 }, { 2, 4, 4, 4, 5 }, { 2, 2, 5, 5, 7, 7, 7 }, { -3, -3, 0, 6, 6 } }) {
        const std::vector<TransportAnimationRec> keys = KeysOf(lifts);
        const std::span<const TransportAnimationRec> rows(keys);

        for (int32_t lift = -4; lift < 9; lift++) {
            CHECK(IsRunOf(FindRun(rows, owner, lift), rows, owner, lift));
        }

        for (size_t first = 0; first < rows.size();) {
            const std::span<const TransportAnimationRec> run = FirstRun(rows.subspan(first), owner);
            CHECK(!run.empty() && run.data() == &rows[first] && IsRunOf(run, rows, owner, rows[first].m_TransportID));
            first += std::max<size_t>(run.size(), 1);
        }

        CHECK(FirstRun(rows.last(0), owner).empty());
    }

    // The check itself: a row too many, one too few, and two owners that are not each in one piece.
    const std::vector<TransportAnimationRec> keys = KeysOf({ 2, 4, 4, 5 });
    const std::span<const TransportAnimationRec> rows(keys);
    CHECK(IsRunOf(rows.subspan(1, 2), rows, owner, 4) && !IsRunOf(rows.subspan(1, 3), rows, owner, 4) && !IsRunOf(rows.subspan(1, 1), rows, owner, 4));
    const std::vector<TransportAnimationRec> mixed = KeysOf({ 2, 4, 2, 4 });
    CHECK(!IsRunOf(FindRun(std::span(std::as_const(mixed)), owner, 4), std::span(std::as_const(mixed)), owner, 4));

    // Owners that are not in order: a run may miss rows, it never has one of another owner.
    const std::vector<TransportAnimationRec> stray = KeysOf({ 1, 2, 3, 3, 5, 9, 2, 2 });

    for (int32_t lift = 0; lift < 11; lift++) {
        CHECK(std::ranges::all_of(FindRun(std::span(std::as_const(stray)), owner, lift), [lift](int32_t id) { return id == lift; }, owner));
    }

    const std::span<const TransportAnimationRec> five = FindRun(std::span(std::as_const(stray)), owner, 5);
    CHECK(five.size() == 1 && five.data() == &stray[4]);
}

/// The runs of a table of the game, each found by `find` from its owner; their rows go on by `step`, their times or their places.
template <class Row, class Find>
static void CheckRuns(const char* name, int32_t Row::*owner, int32_t Row::*step, Find find) {
    const std::span<const Row> rows = g_table<Row>.StockRows();
    std::map<int32_t, std::vector<const Row*>> byOwner;

    for (const Row& row : rows) {
        byOwner[row.*owner].push_back(&row);
    }

    uint32_t wrong = 0;
    uint32_t unordered = 0;

    for (const auto& [id, all] : byOwner) {
        const std::span<const Row> run = find(id);
        const bool isRun = run.size() == all.size() && std::ranges::equal(run, all, {}, [](const Row& row) { return &row; });
        wrong += !isRun;
        unordered += isRun && !std::ranges::is_sorted(run, {}, step);
        // An owner beside it that has no row.
        wrong += !byOwner.contains(id + 1) && !find(id + 1).empty();
    }

    printf("    %s: %zu rows of %zu owners, %u wrong, %u out of order\n", name, rows.size(), byOwner.size(), wrong, unordered);
    CHECK(!byOwner.empty() && !wrong && !unordered);
}

void RunsOfData() {
    Case("runs: the keys of the lifts and the points of the flights of the game");
    CheckRuns("TransportAnimation", &TransportAnimationRec::m_TransportID, &TransportAnimationRec::m_TimeIndex, [](int32_t id) { return FindRun(g_table<TransportAnimationRec>.StockRows(), &TransportAnimationRec::m_TransportID, id); });
    CheckRuns("TransportRotation", &TransportRotationRec::m_gameObjectsID, &TransportRotationRec::m_TimeIndex, [](int32_t id) { return FindRun(g_table<TransportRotationRec>.StockRows(), &TransportRotationRec::m_gameObjectsID, id); });
    CGTaxiMap::InitializeGame();
    CheckRuns("TaxiPathNode", &TaxiPathNodeRec::m_PathID, &TaxiPathNodeRec::m_NodeIndex, &CGTaxiMap::PathNodes);
    CGTaxiMap::ShutdownGame();

    Case("runs: the areas of the buildings of the game");
    const std::span<const WMOAreaTableRec> areas = g_table<WMOAreaTableRec>.StockRows();
    const auto keyOf = [](const WMOAreaTableRec& area) { return std::tuple(area.m_WMOID, area.m_NameSetID, area.m_WMOGroupID); };
    uint32_t wrong = 0;

    for (const WMOAreaTableRec& area : areas) {
        const WMOAreaTableRec* const found = GetWMOAreaRec(area.m_WMOID, area.m_NameSetID, area.m_WMOGroupID);
        wrong += !found || keyOf(*found) != keyOf(area);
    }

    printf("    %zu areas, %u not found\n", areas.size(), wrong);
    CHECK(!areas.empty() && !wrong);
    CHECK(!GetWMOAreaRec(INT32_MAX, 0, 0) && !GetWMOAreaRec(INT32_MIN / 2, 0, 0));
}
