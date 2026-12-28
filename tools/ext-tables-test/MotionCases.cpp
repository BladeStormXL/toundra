// The scripts that lead missiles (MissileMotions.h), without a missile: what scripts made for the test give, those that
// fail among them, and, over a folder of the game, every script of its two tables.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <utility>
#include <vector>
#include "engine/blizzard-core/files/SFile2-Core.h"
#include "engine/ui/script/FrameScript.h"
#include "game/data/Tables.h"
#include "game/data/db2/MissileRows.h"
#include "game/data/dbc/RecordTable.h"
#include "game/data/records/SpellMissileMotionRec.h"
#include "game/entities/effects/MissileMotions.h"
#include "game/entities/effects/SimpleScript.h"
#include "third-party/lua-5.1/src/lua.h"
#include "tools/ext-tables-test/Checks.h"
#include "tools/ext-tables-test/Scripts.h"
#include "tools/format-check/FillTable.h"
#include "tools/formats-test/Built.h"

namespace {

using Given = double[MissileMotions::NUM_ARGUMENTS];
using Results = double[MissileMotions::NUM_RESULTS];

/// A missile `progress` of its way on 30 yards, 1.5 seconds long.
void Fill(Given& given, double progress, int32_t index, int32_t count, double random) {
    const double values[] = { progress, progress * 1.5, static_cast<double>(index), static_cast<double>(count), progress * 30.0, (1.0 - progress) * 30.0, 30.0, 30.0, random, std::fmod(random * 7.0, 1.0), std::fmod(random * 3.0, 1.0), 100.0, 1.0, progress, 1.0 };
    static_assert(std::size(values) == MissileMotions::NUM_ARGUMENTS);
    std::copy(std::begin(values), std::end(values), given);
}

bool RunAt(uint32_t function, double progress, Results& results) {
    Given given;
    Fill(given, progress, 0, 1, 0.5);
    return MissileMotions::Run(function, given, results);
}

/// The table of the newer file with these scripts, numbered from 1.
void LoadScripts(const std::vector<std::string>& scripts, uint32_t missileCount) {
    Built::Table table;
    table.layoutHash = MissileMotionRow::FILES.layout;
    table.fields = { { Built::Store::Plain, 32, 1, true }, { Built::Store::Plain, 32, 1, true }, { Built::Store::Bits, 8 }, { Built::Store::Bits, 32 } };
    Built::Section section;

    for (const std::string& script : scripts) {
        section.rows.push_back({ static_cast<uint32_t>(section.rows.size() + 1), { {}, {}, { 0 }, { missileCount } }, { "Made", script, "", "" } });
    }

    table.sections = { section };
    std::vector<TableReport::File> sources;
    sources.push_back({ "made", Built::Make(table) });
    std::vector<Formats::ReadReport> refused;
    CHECK(TableReport::AnyRead(TableReport::Fill(g_table<MissileMotionRow>, std::move(sources), refused)) && refused.empty());
}

/**
 * How long a missile flies 30 yards, as one that the newer visuals lead does, in frames of 16 milliseconds.
 *
 * @param expected  how long it takes at its own speed, in milliseconds
 * @return          in milliseconds; 0 when its script stopped
 */
uint32_t FlightOf(uint32_t function, uint32_t expected, int32_t index, int32_t count, double random) {
    const float base = 30000.0f / static_cast<float>(expected);
    float ahead = 0.0f;

    for (uint32_t flown = 0;; flown += 16) {
        const float done = MissileMotions::DoneOf(flown, ahead, expected, true);

        if (done >= 1.0f) {
            return flown;
        }

        Given given;
        Results results;
        Fill(given, done, index, count, random);
        given[MissileMotions::TIME] = flown / 1000.0;

        if (!MissileMotions::Run(function, given, results)) {
            return 0;
        }

        float speed = base;
        MissileMotions::SpeedOf(results, base, &speed);
        ahead += 16.0f * (speed / base - 1.0f);
    }
}

/// The motions among these that LongestFlight stops, and how long the longest of the others takes.
std::vector<int32_t> StoppedOf(const std::vector<int32_t>& ids, uint32_t expected) {
    std::vector<int32_t> stopped;
    const float most = MissileMotions::LongestFlight(expected);
    uint32_t longest = 0;
    CSimpleScriptManager::Create();

    for (const int32_t id : ids) {
        const uint32_t function = MissileMotions::FunctionOf(id);
        const int32_t count = MissileMotions::CountOf(id);
        uint32_t flown = 0;

        for (const int32_t index : { 0, count - 1 }) {
            for (const double random : { 0.01, 0.5, 0.99 }) {
                flown = std::max(flown, function == MissileMotions::NO_FUNCTION ? 0 : FlightOf(function, expected, index, count, random));
            }
        }

        CHECK(static_cast<float>(flown) < most + 16.0f);

        if (static_cast<float>(flown) >= most) {
            stopped.push_back(id);
        } else {
            longest = std::max(longest, flown);
        }
    }

    CSimpleScriptManager::Destroy();
    printf("    expected %u ms: stopped after %.0f ms, the longest of the others takes %u ms\n", expected, most, longest);
    return stopped;
}

/// What the scripts of all the numbers did.
struct Ran {
    uint32_t scripts = 0;
    std::vector<int32_t> broken;
    std::vector<int32_t> notFinite;
    std::vector<std::pair<int32_t, std::vector<double>>> gave;
};

Ran RunAll(const std::vector<int32_t>& ids) {
    Ran ran;
    CSimpleScriptManager::Create();

    for (const int32_t id : ids) {
        MissileMotions::Motion motion;

        if (!MissileMotions::Find(id, &motion)) {
            CHECK(!"the row of a number of the table");
            continue;
        }

        const uint32_t function = MissileMotions::FunctionOf(id);
        std::vector<double> gave;
        ran.scripts++;

        for (int32_t index = 0; index < motion.missileCount && function != MissileMotions::NO_FUNCTION; index++) {
            for (int32_t step = 0; step <= 20; step++) {
                for (const double random : { 0.01, 0.5, 0.99 }) {
                    Given given;
                    Results results;
                    Fill(given, step / 20.0, index, motion.missileCount, random);

                    if (MissileMotions::Run(function, given, results)) {
                        CHECK(std::ranges::all_of(results, [](double value) { return std::isfinite(value); }));
                        results[MissileMotions::SCALE] = MissileMotions::SizeOf(results, motion.isNewer);
                        gave.insert(gave.end(), std::begin(results), std::end(results));
                    }
                }
            }
        }

        if (function == MissileMotions::NO_FUNCTION || CSimpleScriptManager::GetInstance()->IsBroken(function)) {
            ran.broken.push_back(id);
            CHECK(MissileMotions::FunctionOf(id) == MissileMotions::NO_FUNCTION);
        } else if (CSimpleScriptManager::GetInstance()->HasTold(function)) {
            ran.notFinite.push_back(id);
        }

        ran.gave.emplace_back(id, std::move(gave));
        CHECK(lua_gettop(FrameScript_GetContext()) == 0);
    }

    CSimpleScriptManager::Destroy();
    return ran;
}

void Print(const char* what, const std::vector<int32_t>& ids) {
    std::string line;

    for (const int32_t id : ids) {
        line += " " + std::to_string(id);
    }

    printf("    %s: %zu:%s\n", what, ids.size(), line.c_str());
}

} // namespace

void MotionCases() {
    Case("motions: what a script gives");
    CSimpleScriptManager::Create();
    LoadScripts({
        "local half = progress / 2\ntransUp = half * 8\nscale = 1 - half",
        "faceImpactPos = 1\nout_speedScale = 0.5\ncolorA = 1 - totalProgress\nif launchProgress < 1 or travelDirection < 0 then transUp = 9 end",
        "transUp = math.remap(progress, 0, 1, 10, 20)\ntransFront = math.remap(2, 0, 1, 10, 20, true)\ntransRight = math.clamp(5, 0, 3) + math.clamp(-5, 0, 3)\nprint(progress)",
        "transUp =",
        "transUp = missing + 1",
        "while true do end",
        "local function again(a) return again(a) end\ntransUp = again(1)",
        "transFront = 1 / progress\ntransUp = 3\ncolorA = 0 / 0",
        "shared = 7\ntransUp = shared",
        "transUp = shared",
        "math.sin = nil\nmath.floor = 5\nmath = nil",
        "transUp = math.sin(0) + math.floor(1.5)",
        "scale = scale + progress",
        "scale = 1 - progress * 2",
        "scale = -1",
        "scale = 0 / 0",
        "if time < 0.3 then speedScalar = 0.5 end",
        "speedScalar = 0.00001",
        "speedScalar = 0.1",
    }, 0);
    Results results;
    const uint32_t first = MissileMotions::FunctionOf(1);
    CHECK(RunAt(first, 0.5, results) && std::fabs(results[MissileMotions::TRANS_UP] - 2.0) < 1e-9 && results[MissileMotions::SCALE] == 0.75);
    CHECK(results[MissileMotions::COLOR_A] == 1.0 && results[MissileMotions::FACE_IMPACT_POS] == 0.0 && results[MissileMotions::OUT_SPEED_SCALE] == 0.0);
    CHECK(MissileMotions::FunctionOf(1) == first && MissileMotions::CountOf(1) == 1);
    CHECK(RunAt(MissileMotions::FunctionOf(2), 0.25, results) && results[MissileMotions::FACE_IMPACT_POS] == 1.0 && results[MissileMotions::OUT_SPEED_SCALE] == 0.5 && results[MissileMotions::COLOR_A] == 0.75 && results[MissileMotions::TRANS_UP] == 0.0);
    CHECK(RunAt(MissileMotions::FunctionOf(3), 0.5, results) && results[MissileMotions::TRANS_UP] == 15.0 && results[MissileMotions::TRANS_FRONT] == 20.0 && results[MissileMotions::TRANS_RIGHT] == 3.0);
    CHECK(lua_gettop(FrameScript_GetContext()) == 0);

    Case("motions: scripts that fail are not run again");
    CHECK(MissileMotions::FunctionOf(4) == MissileMotions::NO_FUNCTION && MissileMotions::FunctionOf(4) == MissileMotions::NO_FUNCTION);

    for (const int32_t failing : { 5, 6, 7 }) {
        const uint32_t function = MissileMotions::FunctionOf(failing);
        CHECK(function != MissileMotions::NO_FUNCTION && !RunAt(function, 0.5, results) && !RunAt(function, 0.5, results));
        CHECK(MissileMotions::FunctionOf(failing) == MissileMotions::NO_FUNCTION && lua_gettop(FrameScript_GetContext()) == 0);
    }

    CHECK(MissileMotions::FunctionOf(99) == MissileMotions::NO_FUNCTION && MissileMotions::CountOf(99) == 1 && MissileMotions::FunctionOf(-1) == MissileMotions::NO_FUNCTION);

    Case("motions: a number that is not finite counts for nothing at its frame");
    const uint32_t eighth = MissileMotions::FunctionOf(8);
    CHECK(RunAt(eighth, 0.0, results) && results[MissileMotions::TRANS_FRONT] == 0.0 && results[MissileMotions::TRANS_UP] == 3.0 && results[MissileMotions::COLOR_A] == 1.0);
    CHECK(RunAt(eighth, 0.5, results) && results[MissileMotions::TRANS_FRONT] == 2.0);

    Case("motions: what a script leaves is its own, and the interface keeps its functions");
    CHECK(RunAt(MissileMotions::FunctionOf(9), 0.5, results) && results[MissileMotions::TRANS_UP] == 7.0);
    CHECK(RunAt(MissileMotions::FunctionOf(10), 0.5, results) && results[MissileMotions::TRANS_UP] == 0.0);
    RunAt(MissileMotions::FunctionOf(11), 0.5, results);
    CHECK(RunAt(MissileMotions::FunctionOf(12), 0.5, results) && results[MissileMotions::TRANS_UP] == 1.0);
    Run("T_MATH = type(math.sin) .. type(math.remap) .. type(shared) .. type(clamp)");
    CHECK(String("T_MATH") == "functionnilnilnil");

    Case("motions: the size of a newer row starts at 1, and 0 is the smallest");
    CHECK(RunAt(MissileMotions::FunctionOf(12), 0.5, results) && MissileMotions::SizeOf(results, true) == 1.0f);
    CHECK(RunAt(MissileMotions::FunctionOf(13), 0.0, results) && MissileMotions::SizeOf(results, true) == 1.0f);
    CHECK(RunAt(MissileMotions::FunctionOf(13), 0.5, results) && MissileMotions::SizeOf(results, true) == 1.5f);
    CHECK(RunAt(MissileMotions::FunctionOf(14), 0.5, results) && MissileMotions::SizeOf(results, true) == 0.01f && MissileMotions::SizeOf(results, false) == 1.0f);
    CHECK(RunAt(MissileMotions::FunctionOf(15), 0.5, results) && MissileMotions::SizeOf(results, true) == 1.0f && MissileMotions::SizeOf(results, false) == 1.0f);
    CHECK(RunAt(MissileMotions::FunctionOf(16), 0.5, results) && results[MissileMotions::SCALE] == 1.0);

    Case("motions: a speed counts for its frame, and every missile arrives");
    CHECK(FlightOf(MissileMotions::FunctionOf(12), 1600, 0, 1, 0.5) == 1600);
    const uint32_t slowed = FlightOf(MissileMotions::FunctionOf(17), 1600, 0, 1, 0.5);
    CHECK(slowed >= 1744 && slowed <= 1776);
    CHECK(FlightOf(MissileMotions::FunctionOf(18), 1600, 0, 1, 0.5) == 19200 && FlightOf(MissileMotions::FunctionOf(18), 160, 0, 1, 0.5) == 10000);
    CHECK(FlightOf(MissileMotions::FunctionOf(19), 1600, 0, 1, 0.5) < 16100);
    CHECK(MissileMotions::DoneOf(100000, -99000.0f, 2000, false) == 0.5f && MissileMotions::DoneOf(100000, -99000.0f, 2000, true) == 1.0f);
    CSimpleScriptManager::Destroy();

    Case("motions: how many missiles a row asks for");
    LoadScripts({ "transUp = 1" }, 7);
    CHECK(MissileMotions::CountOf(1) == 7);
    LoadScripts({ "transUp = 1" }, 0xFFFFFFFF);
    CHECK(MissileMotions::CountOf(1) == 255);
    g_table<MissileMotionRow>.Clear();
}

void MotionsOfFolder(const std::string& folder) {
    FrameScript_Initialize(0);
    SFile::SetBasePath(folder.c_str());
    Formats::ReadReport fault;
    std::vector<Formats::ReadReport> refused;
    std::vector<std::byte> bytes;
    Formats::StockRows<SpellMissileMotionRec> read;
    CHECK(StockFiles::Read(Formats::StockFileOf<SpellMissileMotionRec>().c_str(), bytes, fault) && Formats::ReadStockRows(bytes, StockFiles::Language(), read, fault));
    g_table<SpellMissileMotionRec>.TakeStock(std::move(read));
    std::vector<int32_t> stockIds;
    std::vector<int32_t> newerIds;

    for (const SpellMissileMotionRec& row : g_table<SpellMissileMotionRec>.Rows()) {
        stockIds.push_back(row.m_id);
    }

    Case("motions: every script of the 3.3.5 file");
    const Ran stock = RunAll(stockIds);
    CHECK(stock.scripts && stock.broken.empty());
    Print("broken", stock.broken);
    Print("with a number that is not finite", stock.notFinite);

    Case("motions: every script of the newer file");
    std::vector<TableReport::File> sources;

    for (Tables::NewerFile& file : Tables::ReadNewerFiles(MissileMotionRow::FILES.newer)) {
        sources.push_back({ std::move(file.name), std::move(file.bytes) });
    }

    CHECK(TableReport::AnyRead(TableReport::Fill(g_table<MissileMotionRow>, std::move(sources), refused)) && refused.empty());

    for (const MissileMotionRow& row : g_table<MissileMotionRow>.Rows()) {
        newerIds.push_back(static_cast<int32_t>(row.id));
    }

    const Ran newer = RunAll(newerIds);
    printf("    %u scripts of the 3.3.5 file, %u of the newer one\n", stock.scripts, newer.scripts);
    CHECK(newer.scripts > stock.scripts);
    Print("broken", newer.broken);
    Print("with a number that is not finite", newer.notFinite);

    Case("motions: every missile of the newer file arrives");

    for (const uint32_t expected : { 500, 1500, 3000 }) {
        const std::vector<int32_t> stopped = StoppedOf(newerIds, expected);
        CHECK(stopped.size() < newerIds.size() / 100);
        Print("stopped", stopped);
    }

    Case("motions: the numbers of both files");
    std::vector<int32_t> others;

    for (const auto& [id, gave] : stock.gave) {
        const auto same = std::ranges::find(newer.gave, id, &std::pair<int32_t, std::vector<double>>::first);

        if (same != newer.gave.end() && same->second != gave) {
            others.push_back(id);
        }
    }

    Print("that do not fly the same way", others);
    g_table<MissileMotionRow>.Clear();
}
