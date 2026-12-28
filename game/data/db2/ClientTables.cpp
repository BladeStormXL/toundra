#include "game/data/db2/ClientTables.h"
#include <algorithm>
#include "engine/console/IConsole.h"
#include "engine/storm/storm.h"
#include "game/data/Tables.h"
#include "game/data/db2/TableRules.h"
#include "game/data/dbc/RecordTable.h"

// See ClientTables.h.

Formats::Table<LiquidTypeRow> g_liquidTypeTable;
Formats::Table<LiquidMaterialRow> g_liquidMaterialTable;
Formats::Table<GroundEffectTextureRow> g_groundEffectTextureTable;
Formats::Table<GroundEffectDoodadRow> g_groundEffectDoodadTable;
Formats::Table<CreatureModelRow> g_creatureModelTable;
Formats::Table<CreatureDisplayRow> g_creatureDisplayTable;
Formats::Table<CreatureExtraRow> g_creatureExtraTable;

namespace {

/** The tables Load took a newer file for. */
std::vector<std::string_view> s_newer;

/**
 * @param needsStock    the client stops when the 3.3.5 file of the table gave no row, as it did when it could not read it
 */
template <class Row>
void LoadTable(Formats::Table<Row>& table, bool needsStock = false) {
    std::vector<Formats::TableSource> sources = ClientTables::ReadSources(Row::LAYOUT.name);
    std::vector<Formats::ReadReport> refused;
    table = Formats::Table<Row>();

    if (!sources.empty()) {
        table.Load(std::move(sources), TableRules::NewerWins<Row>(), refused);
    }

    for (const Formats::ReadReport& report : refused) {
        ConsoleWriteA("Table refused: %s", ERROR_COLOR, report.Text().c_str());
    }

    for (const Formats::SourceCount& source : table.Sources()) {
        if (source.keptBack) {
            ConsoleWriteA("Table read in part: %s: %u rows are in parts of the file the client has no key for", WARNING_COLOR, source.file.c_str(), source.keptBack);
        }
    }

    if (std::ranges::any_of(table.Sources(), [](const Formats::SourceCount& source) { return source.kind == Formats::SourceKind::Modern && source.read; })) {
        s_newer.push_back(Row::LAYOUT.name);
    }

    if (needsStock) {
        const std::span<const Formats::SourceCount> counts = table.Sources();
        const bool read = std::any_of(counts.begin(), counts.end(), [](const Formats::SourceCount& count) { return count.kind == Formats::SourceKind::Stock && count.read; });

        if (!read) {
            SErrDisplayAppFatalCustom(0x85100079, "Unable to open DBFilesClient\\%s.dbc%s%s", Row::LAYOUT.name, refused.empty() ? "" : ": ", refused.empty() ? "" : refused[0].reason.c_str());
        }
    }
}

} // namespace

std::vector<Formats::TableSource> ClientTables::ReadSources(const char* table) {
    std::vector<Formats::TableSource> sources;
    Formats::TableSource stock;
    Formats::ReadReport absent;
    stock.file = std::string("DBFilesClient\\") + table + ".dbc";

    if (StockFiles::Read(stock.file.c_str(), stock.bytes, absent)) {
        sources.push_back(std::move(stock));
    }

    for (Tables::NewerFile& file : Tables::ReadNewerFiles(table)) {
        sources.push_back({ std::move(file.name), std::move(file.bytes) });
    }

    return sources;
}

bool ClientTables::TookNewer(std::string_view table) {
    return std::ranges::any_of(s_newer, [&](std::string_view name) { return name.size() == table.size() && !SStrCmpI(name.data(), table.data(), table.size()); });
}

void ClientTables::Load() {
    s_newer.clear();
    LoadTable(g_liquidTypeTable);
    LoadTable(g_liquidMaterialTable);
    LoadTable(g_groundEffectTextureTable);
    LoadTable(g_groundEffectDoodadTable);
    LoadTable(g_creatureModelTable, true);
    LoadTable(g_creatureDisplayTable, true);
    LoadTable(g_creatureExtraTable);
}
