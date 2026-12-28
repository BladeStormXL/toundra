#include "tools/render-bench/Tables.h"
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>
#include "game/data/Tables.h"
#include "game/data/db2/ClientTables.h"
#include "game/data/db2/LightRows.h"
#include "tools/format-check/TableReport.h"

// See Tables.h.

namespace {

/** Writes the files of a table under the folder, as the archives give them. */
bool Write(const std::vector<Formats::TableSource>& files, const char* folder) {
    bool written = true;

    for (const Formats::TableSource& source : files) {
        const std::filesystem::path path = std::filesystem::path(folder) / source.file;
        std::error_code error;
        std::filesystem::create_directories(path.parent_path(), error);
        FILE* file = fopen(path.string().c_str(), "wb");

        if (!file) {
            written = false;
            continue;
        }

        written = fwrite(source.bytes.data(), 1, source.bytes.size(), file) == source.bytes.size() && written;
        fclose(file);
    }

    return written;
}

/** The refused files are in the console of the client; here a file that was not read counts as one. */
template <class Row>
bool Report(const Formats::Table<Row>& table, const char* folder, TableReport::Totals& totals) {
    TableReport::Print(table, {}, totals);

    for (const Formats::SourceCount& source : table.Sources()) {
        totals.refused += source.read ? 0 : 1;
    }

    return !folder[0] || Write(ClientTables::ReadSources(Row::LAYOUT.name), folder);
}

/** A table keeps nothing of its files: they are read once more, apart, to say what each gave. */
template <class Row>
bool Report(const char* folder, TableReport::Totals& totals) {
    const std::vector<Formats::TableSource> files = ClientTables::ReadSources(Row::FILES.newer);
    std::vector<Formats::ReadReport> refused;
    Formats::RowTable<Row> again;
    const std::vector<TableReport::FileCount> counts = TableReport::Fill(again, files, refused);
    TableReport::Print(g_table<Row>, counts, refused, totals);
    return !folder[0] || Write(files, folder);
}

} // namespace

bool TablesReport(const char* folder) {
    const std::string language = Tables::Language();
    TableReport::Totals totals;
    bool written = true;
    printf("tables of the client, language %s\n", language.empty() ? "none" : language.c_str());
    written = Report<LightRow>(folder, totals) && written;
    written = Report<LightParamsRow>(folder, totals) && written;
    written = Report<LightDataRow>(folder, totals) && written;
    written = Report<LightSkyboxRow>(folder, totals) && written;
    written = Report<LightShaftRow>(folder, totals) && written;
    written = Report<LightParamsLightShaftRow>(folder, totals) && written;
    written = Report(g_liquidTypeTable, folder, totals) && written;
    written = Report<LiquidObjectRow>(folder, totals) && written;
    written = Report(g_liquidMaterialTable, folder, totals) && written;
    written = Report(g_groundEffectTextureTable, folder, totals) && written;
    written = Report(g_groundEffectDoodadTable, folder, totals) && written;
    TableReport::PrintTotals(totals);
    return written && totals.refused == 0 && totals.badTexts == 0 && totals.wrongRows == 0;
}
