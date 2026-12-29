#include "game/data/Tables.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include "engine/base/Processor.h"
#include "engine/core/files/SFile2-Core.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/IConsole.h"
#include "engine/storm/storm.h"
#include "game/app/Client.h"
#include "game/data/TableReading.h"
#include "game/data/TableRows.h"
#include "game/data/db2/AnimationReplacements.h"
#include "game/data/db2/Animations.h"
#include "game/data/db2/CreatureLooks.h"
#include "game/data/dbc/DamageClass.h"
#include "game/data/dbc/ItemSubClasses.h"
#include "game/data/dbc/StockTables.h"
#include "game/data/dbc/tables.h"
#include "game/world/lighting/LightFromData.h"

using TableReaders::Reader;
using TableReaders::TableReading;

namespace {

/// What StockTables::Held gives, and whether it does.
std::vector<StockTable> s_stockTables;
std::atomic<bool> s_areStockTablesHeld;

bool s_hasBegun;
/// The newer files that are not read, by their name as the row types have it. Only read once Load has begun.
std::unordered_set<std::string_view> s_unusedNewer;

constexpr const char* NEWER_FOLDERS[] = { "DB2FilesClient\\", "DBFilesClient\\" };

/// The newer files of a name the archives hold, in the order they are read: that of the language of the client, then the one
/// without a language, each from the first of the two folders that has it.
std::vector<std::string> FindNewerFiles(const char* name) {
    std::vector<std::string> found;

    if (s_unusedNewer.contains(name)) {
        return found;
    }

    const std::string language = Tables::Language();
    const auto find = [&](const std::string& file) {
        const auto folder = std::ranges::find_if(NEWER_FOLDERS, [&](const char* one) { return SFile::FileExists((one + file).c_str()) != 0; });

        if (folder != std::end(NEWER_FOLDERS)) {
            found.push_back(*folder + file);
        }
    };

    if (!language.empty()) {
        find(language + "\\" + name + ".db2");
    }

    find(std::string(name) + ".db2");
    return found;
}

/// The readers of all the tables, in the order of HeldRows.
template <class... Rows>
std::array<Reader, sizeof...(Rows)> AllReaders(Formats::RowTypes<Rows...>) {
    std::array<Reader, sizeof...(Rows)> all{};
    [&]<size_t... PARTS>(std::index_sequence<PARTS...>) { (TableReaders::Give<PARTS>(all), ...); }(std::make_index_sequence<TableReaders::PARTS>());
    return all;
}

/// The readers to call. One whose rows are of no use without a file the archives do not hold has none: its own files are not
/// looked for, which is what costs time on the data of the 3.3.5 client.
template <class... Rows>
std::vector<Reader> ReadersOf(Formats::RowTypes<Rows...> rows) {
    const std::array<Reader, sizeof...(Rows)> all = AllReaders(rows);
    size_t place = 0;
    std::vector<Reader> readers;
    std::unordered_map<std::string_view, bool> leads;
    const auto add = [&]<class Row>(Reader reader) {
        if constexpr (Row::FILES.with != nullptr) {
            static_assert(!Formats::StockRow<Row>, "the 3.3.5 file of a table is read whatever its newer file needs");
            const auto [lead, isNew] = leads.try_emplace(Row::FILES.with, false);

            if (isNew) {
                lead->second = !FindNewerFiles(Row::FILES.with).empty();
            }

            if (!lead->second) {
                return;
            }
        }

        readers.push_back(reader);
    };
    (add.template operator()<Rows>(all[place++]), ...);
    return readers;
}

template <class... Rows>
consteval bool HaveNewer(std::string_view name, Formats::RowTypes<Rows...>) {
    return ((Rows::FILES.newer != nullptr && Rows::FILES.newer == name) || ...);
}

template <class... Rows>
consteval bool NameTheirLeads(Formats::RowTypes<Rows...> all) {
    return ((Rows::FILES.with == nullptr || HaveNewer(Rows::FILES.with, all)) && ...);
}

static_assert(NameTheirLeads(HeldRows()), "TableFiles::with is the name of the newer file of another table of the list");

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

/// The name of a newer file as the row types have it; null when none has it.
template <class... Rows>
const char* NewerNameOf(std::string_view name, Formats::RowTypes<Rows...>) {
    const char* found = nullptr;
    ((IsNamed(Rows::FILES.newer, name) && (found = Rows::FILES.newer)) || ...);
    return found;
}

/// Whether a table has rows of a newer file of this name, "ChrRaces", in any case.
bool TookNewer(std::string_view name) {
    return TookOneOf(name, HeldRows());
}

/// Lets the newer rows go when the file they need gave none. Says whether there were some.
template <class Row>
bool DropsWithoutLead() {
    if constexpr (Row::FILES.with != nullptr) {
        if (!g_table<Row>.NewerRows().empty() && !TookNewer(Row::FILES.with)) {
            g_table<Row>.TakeNewer({});
            return true;
        }
    }

    return false;
}

template <class... Rows>
void DropAllWithoutLead(Formats::RowTypes<Rows...>) {
    // One that goes may be what another needs.
    while ((size_t{ DropsWithoutLead<Rows>() } + ... + 0)) {
    }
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

/// Says in the console what came of the newer files of a table.
void TellNewer(const TableReading& reading) {
    if (reading.with && !TookNewer(reading.with)) {
        return;
    }

    for (const Formats::ReadReport& report : reading.refused) {
        ConsoleWriteA("Table refused: %s", ERROR_COLOR, report.Text().c_str());
    }

    for (const std::string& file : reading.readInPart) {
        ConsoleWriteA("Table read in part: %s", WARNING_COLOR, file.c_str());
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
    const std::vector<Reader> readers = ReadersOf(HeldRows());
    std::vector<TableReading> readings(readers.size());
    std::atomic<size_t> next = 0;
    // Each table has files of its own and touches no other: every processor takes the next one until none is left.
    const auto read = [&] {
        for (size_t table = next++; table < readers.size(); table = next++) {
            readers[table](readings[table]);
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

    for (std::thread& helper : helpers) {
        helper.join();
    }

    DropAllWithoutLead(HeldRows());
    KeepNamedCurves();
    KeepDelayedSounds();
    std::vector<StockTable> tables;

    for (TableReading& reading : readings) {
        TellNewer(reading);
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

bool Tables::UseNewer(std::string_view name, bool isUsed) {
    const char* const file = s_hasBegun ? nullptr : NewerNameOf(name, HeldRows());

    if (!file) {
        return false;
    }

    if (isUsed) {
        s_unusedNewer.erase(file);
    } else {
        s_unusedNewer.insert(file);
    }

    return true;
}

void Tables::UseEveryNewer() {
    if (!s_hasBegun) {
        s_unusedNewer.clear();
    }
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

std::string Tables::Language() {
    const CVar* locale = CVar::Lookup("locale");
    const char* name = locale ? locale->m_stringValue.m_str : nullptr;
    return name && strlen(name) == 4 && strcmp(name, "****") ? name : "";
}

std::vector<Tables::NewerFile> Tables::ReadNewerFiles(const char* name) {
    std::vector<NewerFile> files;

    for (std::string& file : FindNewerFiles(name)) {
        NewerFile read = { std::move(file), {} };
        Formats::ReadReport absent;

        if (ReadFile(read.name.c_str(), read.bytes, absent)) {
            files.push_back(std::move(read));
        }
    }

    return files;
}
