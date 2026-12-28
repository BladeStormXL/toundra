#include "game/data/Tables.h"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include "engine/base/Processor.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/IConsole.h"
#include "engine/storm/storm.h"
#include "game/data/TableReading.h"
#include "game/data/TableRows.h"
#include "game/data/dbc/RecordTable.h"

namespace {

using Reader = void (*)(TableReading& reading);

template <class Row>
void ReadStock(TableReading& reading) {
    Formats::RowTable<Row>& table = g_table<Row>;
    reading.file = Formats::StockFileOf<Row>();
    reading.isRequired = !Row::FILES.isOptional;

    // Rows somebody may point to are not read again.
    if (table.StockRows().empty()) {
        std::vector<std::byte> bytes;
        Formats::StockRows<Row> read;

        if (!StockFiles::Read(reading.file.c_str(), bytes, reading.fault) || !Formats::ReadStockRows(bytes, StockFiles::Language(), read, reading.fault)) {
            return;
        }

        reading.strayTexts = read.strayTexts;
        table.TakeStock(std::move(read));
    }

    if (!Row::FILES.isWithheld) {
        reading.table = DescribeStock(table.StockRows(), table.StockIndex());
    }
}

template <class Row>
void ReadNewer(TableReading& reading) {
    Formats::RowTable<Row>& table = g_table<Row>;
    reading.with = Row::FILES.with;

    if (!table.NewerRows().empty()) {
        return;
    }

    Formats::NewerRows<Row> rows;

    for (Tables::NewerFile& file : Tables::ReadNewerFiles(Row::FILES.newer)) {
        uint32_t keptBack = 0;
        Formats::ReadReport fault;
        fault.file = file.name;

        if (!Formats::AddNewerRows(std::move(file.bytes), rows, keptBack, fault)) {
            reading.refused.push_back(std::move(fault));
        } else if (keptBack) {
            reading.readInPart.push_back(file.name + ": " + std::to_string(keptBack) + " rows are in parts of the file the client has no key for");
        }
    }

    table.TakeNewer(std::move(rows));
}

template <class Row>
void Read(TableReading& reading) {
    if constexpr (Formats::StockRow<Row>) {
        ReadStock<Row>(reading);
    }

    if constexpr (Formats::NewerRow<Row>) {
        ReadNewer<Row>(reading);
    }
}

constexpr const char* NEWER_FOLDERS[] = { "DB2FilesClient\\", "DBFilesClient\\" };

/// The newer files of a name the archives hold, in the order they are read: that of the language of the client, then the one
/// without a language, each from the first of the two folders that has it.
std::vector<std::string> FindNewerFiles(const char* name) {
    std::vector<std::string> found;
    const std::string language = Tables::Language();
    const auto find = [&](const std::string& file) {
        const auto folder = std::ranges::find_if(NEWER_FOLDERS, [&](const char* one) { return StockFiles::Has((one + file).c_str()); });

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

/// The readers of the tables. One whose rows are of no use without a file the archives do not hold has none: its own files are not
/// looked for, which is what costs time on the data of the 3.3.5 client.
template <class... Rows>
std::vector<Reader> ReadersOf(Formats::RowTypes<Rows...>) {
    std::vector<Reader> readers;
    std::unordered_map<std::string_view, bool> leads;
    const auto add = [&]<class Row>() {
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

        readers.push_back(&Read<Row>);
    };
    (add.template operator()<Rows>(), ...);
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
bool TookOneOf(std::string_view name, Formats::RowTypes<Rows...>) {
    const auto isNamed = [name](const char* newer) { return newer && strlen(newer) == name.size() && !SStrCmpI(newer, name.data(), name.size()); };
    return ((isNamed(Rows::FILES.newer) && !g_table<Rows>.NewerRows().empty()) || ...);
}

/// Lets the newer rows go when the file they need gave none. Says whether there were some.
template <class Row>
bool DropsWithoutLead() {
    if constexpr (Row::FILES.with != nullptr) {
        if (!g_table<Row>.NewerRows().empty() && !Tables::TookNewer(Row::FILES.with)) {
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

/// Of the many curves of the newer files, keeps those the effects of the camera follow.
void KeepFollowedCurves() {
    std::unordered_set<uint32_t> followed;

    for (const CameraEffectEntryRow& entry : g_table<CameraEffectEntryRow>.Rows()) {
        if (entry.amplitudeCurveId) {
            followed.insert(entry.amplitudeCurveId);
        }
    }

    g_table<CurveRow>.KeepNewer([&](const CurveRow& row) { return followed.contains(row.id); });
    g_table<CurvePointRow>.KeepNewer([&](const CurvePointRow& row) { return followed.contains(row.curveId); });
}

/// Says in the console what came of the newer files of a table.
void TellNewer(const TableReading& reading) {
    if (reading.with && !Tables::TookNewer(reading.with)) {
        return;
    }

    for (const Formats::ReadReport& report : reading.refused) {
        ConsoleWriteA("Table refused: %s", ERROR_COLOR, report.Text().c_str());
    }

    for (const std::string& file : reading.readInPart) {
        ConsoleWriteA("Table read in part: %s", WARNING_COLOR, file.c_str());
    }
}

} // namespace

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

        if (StockFiles::Read(read.name.c_str(), read.bytes, absent)) {
            files.push_back(std::move(read));
        }
    }

    return files;
}

bool Tables::TookNewer(std::string_view name) {
    return TookOneOf(name, HeldRows());
}

std::vector<StockTable> Tables::ReadAll(std::span<const Reader> others) {
    std::vector<Reader> readers = ReadersOf(HeldRows());
    readers.insert(readers.end(), others.begin(), others.end());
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
    KeepFollowedCurves();
    std::vector<StockTable> tables;

    for (TableReading& reading : readings) {
        TellNewer(reading);

        if (reading.fault.Refused()) {
            if (reading.isRequired) {
                StockFiles::Refuse(reading.fault);
            }

            ConsoleWriteA("%s is not read: %s", WARNING_COLOR, reading.file.c_str(), reading.fault.reason.c_str());
            continue;
        }

        if (reading.table) {
            tables.push_back(std::move(*reading.table));
        }

        if (reading.strayTexts) {
            ConsoleWriteA("%s names %u texts it does not have: they are empty", WARNING_COLOR, reading.file.c_str(), reading.strayTexts);
        }
    }

    return tables;
}
