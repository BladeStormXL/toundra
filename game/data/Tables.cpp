#include "game/data/Tables.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <system_error>
#include <thread>
#include <unordered_set>
#include <utility>
#include "engine/base/Processor.h"
#include "engine/core/files/SFile2-Core.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/IConsole.h"
#include "engine/storm/storm.h"
#include "game/app/Client.h"
#include "game/data/NewerTables.h"
#include "game/data/TableReading.h"
#include "game/data/TableRows.h"
#include "game/data/db2/AnimationReplacements.h"
#include "game/data/db2/Animations.h"
#include "game/data/db2/CreatureLooks.h"
#include "game/data/dbc/DamageClass.h"
#include "game/data/dbc/ItemSubClasses.h"
#include "game/data/dbc/StockTables.h"
#include "game/data/dbc/tables.h"
#include "game/ecs/Ecs.h"
#include "game/ecs/ext_api.h"
#include "game/world/lighting/LightFromData.h"

using TableReaders::Reader;
using TableReaders::TableReading;

namespace {

/// What StockTables::Held gives, and whether it does.
std::vector<StockTable> s_stockTables;
std::atomic<bool> s_areStockTablesHeld;

bool s_hasBegun;

/// The readers of all the tables, in the order of HeldRows.
template <class... Rows>
std::array<Reader, sizeof...(Rows)> AllReaders(Formats::RowTypes<Rows...>) {
    std::array<Reader, sizeof...(Rows)> all{};
    [&]<size_t... PARTS>(std::index_sequence<PARTS...>) { (TableReaders::Give<PARTS>(all), ...); }(std::make_index_sequence<TableReaders::PARTS>());
    return all;
}

/// A table that is not in the list, or needs none.
constexpr size_t NO_TABLE = std::numeric_limits<size_t>::max();

/// The place of the newer table of a name in the list.
template <class... Rows>
consteval size_t PlaceOfNewer(const char* name, Formats::RowTypes<Rows...>) {
    size_t place = 0;
    size_t found = NO_TABLE;
    const auto look = [&](const char* newer) {
        if (name && newer && std::string_view(newer) == name) {
            found = place;
        }

        place++;
    };
    (look(Rows::FILES.newer), ...);
    return found;
}

/// Where each table of the list has the one its newer rows need (TableFiles::with).
template <class... Rows>
consteval std::array<size_t, sizeof...(Rows)> LeadsOf(Formats::RowTypes<Rows...> all) {
    return { PlaceOfNewer(Rows::FILES.with, all)... };
}

constexpr auto LEADS = LeadsOf(HeldRows());

/// How many tables come one after the other before this one can be asked for. Does not compile when some need each other in a circle.
consteval size_t DepthOf(size_t table) {
    size_t depth = 0;

    for (size_t lead = LEADS[table]; lead != NO_TABLE; lead = LEADS[lead]) {
        depth++;

        if (depth > LEADS.size()) {
            throw "tables need each other in a circle";
        }
    }

    return depth;
}

/// The tables in the order they are read: one that needs another comes after it.
constexpr auto ORDER = [] {
    std::array<std::pair<size_t, size_t>, LEADS.size()> byDepth;

    [&]<size_t... TABLES>(std::index_sequence<TABLES...>) { ((byDepth[TABLES] = { DepthOf(TABLES), TABLES }), ...); }(std::make_index_sequence<LEADS.size()>());
    std::ranges::sort(byDepth);
    std::array<size_t, LEADS.size()> order;
    std::ranges::transform(byDepth, order.begin(), &std::pair<size_t, size_t>::second);
    return order;
}();

template <class... Rows>
consteval bool NameOthers(Formats::RowTypes<Rows...> all) {
    return ((Rows::FILES.with == nullptr || PlaceOfNewer(Rows::FILES.with, all) != NO_TABLE) && ...) && ((Rows::FILES.neededBy == nullptr || PlaceOfNewer(Rows::FILES.neededBy, all) != NO_TABLE) && ...);
}

static_assert(NameOthers(HeldRows()), "TableFiles::with and neededBy are names of the newer tables of the list");

template <class... Rows>
consteval size_t CountStock(Formats::RowTypes<Rows...>) {
    return (size_t{ Rows::FILES.stock != nullptr && !Rows::FILES.isWithheld } + ... + 0);
}

static_assert(CountStock(HeldRows()) <= StockTables::MOST, "the extensions have no mark for some of the tables");

/// Whether a newer file has this name, in any case.
bool IsNamed(const char* newer, std::string_view name) {
    return newer && strlen(newer) == name.size() && !SStrCmpI(newer, name.data(), name.size());
}

template <class... Rows>
bool TookOneOf(std::string_view name, Formats::RowTypes<Rows...>) {
    return ((IsNamed(Rows::FILES.newer, name) && !g_table<Rows>.NewerRows().empty()) || ...);
}

/// Whether a table has rows of a newer file of this name, "ChrRaces", in any case.
bool TookNewer(std::string_view name) {
    return TookOneOf(name, HeldRows());
}

/// Of the many curves of the newer files, keeps those another row names.
void KeepNamedCurves() {
    std::unordered_set<uint32_t> named;
    const auto name = [&](const auto& rows, auto curve) {
        for (const auto& row : rows) {
            if (row.*curve) {
                named.insert(row.*curve);
            }
        }
    };

    name(g_table<CameraEffectEntryRow>.Rows(), &CameraEffectEntryRow::amplitudeCurveId);
    name(g_table<EdgeGlowEffectRow>.NewerRows(), &EdgeGlowEffectRow::curveId);
    name(g_table<ShadowyEffectRow>.NewerRows(), &ShadowyEffectRow::curveId);
    name(g_table<DissolveEffectRow>.NewerRows(), &DissolveEffectRow::curveId);
    name(g_table<SpellChainRow>.NewerRows(), &SpellChainRow::widthCurveId);

    g_table<CurveRow>.KeepNewer([&](const CurveRow& row) { return named.contains(row.id); });
    g_table<CurvePointRow>.KeepNewer([&](const CurvePointRow& row) { return named.contains(row.curveId); });
}

/// Of the additions to the newer sounds, keeps those with a delay, the one thing read of them: one in many has it.
void KeepDelayedSounds() {
    g_table<SoundKitAdvancedRow>.KeepNewer([](const SoundKitAdvancedRow& row) { return row.delayMin || row.delayMax; });
}

/// Says in the console and in the log of the extensions what came of a newer table.
void TellNewer(const char* name, const NewerTables::Asked& asked) {
    if (asked.note.empty() && asked.answer != NewerTables::Giver::Answer::Refused) {
        return;
    }

    const bool isRefused = asked.answer == NewerTables::Giver::Answer::Refused;
    const std::string text = std::string(name) + (isRefused ? " is refused: " + (asked.note.empty() ? "no reason is given" : asked.note) : ": " + asked.note);
    ConsoleWriteA("Newer table %s", isRefused ? ERROR_COLOR : WARNING_COLOR, text.c_str());
    Ecs::ExtensionHostLog(isRefused ? EXT_LOG_ERROR : EXT_LOG_WARNING, ("tables: " + text).c_str());
}

/// Says in both places too that the client has no newer row at all.
void TellNone(const char* why) {
    const std::string text = std::string(why) + ": creatures, characters, items, lights and spells look as in the 3.3.5 game";
    ConsoleWriteA("%s", WARNING_COLOR, text.c_str());
    Ecs::ExtensionHostLog(EXT_LOG_WARNING, ("tables: " + text).c_str());
}

/// Says what came of all the newer tables, and lets those go that are of no use without one that is not there.
template <class... Rows>
void SettleNewer(std::span<const TableReading> readings, Formats::RowTypes<Rows...>) {
    if (!NewerTables::HasGiver()) {
        TellNone("No extension gives the newer tables (.db2)");
        return;
    }

    std::vector<bool> isGiven;
    size_t place = 0;
    const auto look = [&](const char* newer) {
        const NewerTables::Asked& asked = readings[place++].newer;

        if (newer) {
            isGiven.push_back(asked.answer == NewerTables::Giver::Answer::Given);
            TellNewer(newer, asked);
        }
    };
    (look(Rows::FILES.newer), ...);

    if (std::ranges::none_of(isGiven, std::identity())) {
        TellNone("The extension of the newer tables (.db2) has none to give");
        return;
    }

    if (const std::string text = NewerTables::Settle(std::move(isGiven)); !text.empty()) {
        ConsoleWriteA("%s", ERROR_COLOR, text.c_str());
        Ecs::ExtensionHostLog(EXT_LOG_ERROR, ("tables: " + text).c_str());
    }
}

/// Says in the console what came of the 3.3.5 file of a table. Ends the client when it needs the file and has not read it.
void TellStock(const TableReading& reading) {
    if (reading.fault.Refused()) {
        if (reading.isRequired) {
            SErrDisplayAppFatalCustom(0x85100079, "%s", reading.fault.reason.c_str());
        }

        ConsoleWriteA("%s is not read: %s", WARNING_COLOR, reading.file.c_str(), reading.fault.reason.c_str());
    } else if (reading.strayTexts) {
        ConsoleWriteA("%s names %u texts it does not have: they are empty", WARNING_COLOR, reading.file.c_str(), reading.strayTexts);
    }
}

/// Reads every table. Gives those of the 3.3.5 files, for who does not know the types of their rows.
std::vector<StockTable> ReadAll() {
    const auto readers = AllReaders(HeldRows());
    std::vector<TableReading> readings(readers.size());
    std::atomic<size_t> next = 0;

    for (size_t table = 0; table < readings.size(); table++) {
        readings[table].lead = LEADS[table] != NO_TABLE ? &readings[LEADS[table]] : nullptr;
    }

    // Each table touches no other but the one it needs, which another thread, or this one, has taken before it: every processor takes
    // the next one until none is left.
    const auto read = [&] {
        for (size_t turn = next++; turn < ORDER.size(); turn = next++) {
            TableReading& reading = readings[ORDER[turn]];
            readers[ORDER[turn]](reading);
            reading.isRead.store(true, std::memory_order_release);
            reading.isRead.notify_all();
        }
    };
    // More of them gain next to nothing: the archives are read one at a time.
    static constexpr uint32_t MOST_HELPERS = 8;
    std::vector<std::thread> helpers;

    for (uint32_t i = 0; i < std::min(Processor::GetWorkerCount(), MOST_HELPERS); i++) {
        try {
            helpers.emplace_back(read);
        } catch (const std::system_error&) {
            // The system has no more threads: those that started do the work with this one.
            break;
        }
    }

    read();

    // Promised to who gives the newer tables: no thread is in its functions any more when this one goes on.
    for (std::thread& helper : helpers) {
        helper.join();
    }

    SettleNewer(readings, HeldRows());
    KeepNamedCurves();
    KeepDelayedSounds();
    std::vector<StockTable> tables;

    for (TableReading& reading : readings) {
        TellStock(reading);

        if (reading.table) {
            tables.push_back(std::move(*reading.table));
        }
    }

    return tables;
}

} // namespace

void Tables::Load() {
    s_hasBegun = true;
    s_areStockTablesHeld.store(false, std::memory_order_release);
    s_stockTables = ReadAll();
    CreatureLooks::Load();
    Animations::Load();
    AnimationReplacements::Load();
    GameTablesInitialize();
    InitResistances();
    ItemSubClasses::Load();
    DayNight::InitLights(true);

    for (StockTable& table : s_stockTables) {
        table.newer = TookNewer(table.name);
    }

    s_areStockTablesHeld.store(true, std::memory_order_release);
}

void Tables::Close() {
    s_areStockTablesHeld.store(false);
}

bool Tables::HasBegun() {
    return s_hasBegun;
}

std::span<const StockTable> StockTables::Held() {
    return s_areStockTablesHeld.load(std::memory_order_acquire) ? std::span<const StockTable>(s_stockTables) : std::span<const StockTable>();
}

template <class Row>
void Tables::ReadEarly() {
    TableReading reading;
    TableReaders::ReadStock<Row>(reading);
    TableReaders::s_untoldStrayTexts<Row> = std::exchange(reading.strayTexts, 0);
    reading.isRequired = true;
    TellStock(reading);
}

template void Tables::ReadEarly<Startup_StringsRec>();
template void Tables::ReadEarly<VideoHardwareRec>();

bool Tables::ReadFile(const char* name, std::vector<std::byte>& bytes, Formats::ReadReport& fault) {
    SFileImpl* file = nullptr;

    if (!SFile::OpenEx(nullptr, name, 0, &file)) {
        return fault.Refuse(std::string("Unable to open ") + name);
    }

    bytes.resize(SFileGetFileSize(file, nullptr));
    uint32_t read = 0;

    // A file that could not be read whole is judged by the part that came: the reader refuses it as cut short.
    if (!bytes.empty() && !SFileReadFile(file, bytes.data(), static_cast<uint32_t>(bytes.size()), &read, nullptr, 0)) {
        bytes.resize(std::min<size_t>(read, bytes.size()));
    }

    SFileCloseFile(file);
    return true;
}

uint32_t Tables::StockLanguage() {
    return static_cast<uint32_t>(s_locale);
}
