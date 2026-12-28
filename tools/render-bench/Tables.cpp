#include "tools/render-bench/Tables.h"
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>
#include "game/data/Tables.h"
#include "game/data/db2/GroundEffectRows.h"
#include "game/data/db2/LightRows.h"
#include "game/data/db2/LiquidRows.h"
#include "game/data/dbc/RecordTable.h"
#include "tools/format-check/TableReport.h"

// See Tables.h.

namespace {

/** Writes the files of a table under the folder, as the archives give them. */
bool Write(const std::vector<TableReport::File>& files, const char* folder) {
    bool written = true;

    for (const TableReport::File& source : files) {
        const std::filesystem::path path = std::filesystem::path(folder) / source.name;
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

/** A table keeps nothing of its files: they are read once more, apart, to say what each gave. */
template <class Row>
bool Report(const char* folder, TableReport::Totals& totals) {
    const std::vector<TableReport::File> files = ReadFilesOf(Row::FILES);
    std::vector<Formats::ReadReport> refused;
    Formats::RowTable<Row> again;
    const std::vector<TableReport::FileCount> counts = TableReport::Fill(again, files, refused);
    TableReport::Print(g_table<Row>, counts, refused, totals);
    return !folder[0] || Write(files, folder);
}

} // namespace

std::vector<TableReport::File> ReadFilesOf(const Formats::TableFiles& names) {
    std::vector<TableReport::File> files;
    Formats::ReadReport absent;

    if (names.stock) {
        TableReport::File stock = { std::string("DBFilesClient\\") + names.stock + ".dbc", {} };

        if (StockFiles::Read(stock.name.c_str(), stock.bytes, absent)) {
            files.push_back(std::move(stock));
        }
    }

    for (Tables::NewerFile& newer : Tables::ReadNewerFiles(names.newer)) {
        files.push_back({ std::move(newer.name), std::move(newer.bytes) });
    }

    return files;
}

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
    written = Report<LiquidTypeRow>(folder, totals) && written;
    written = Report<LiquidObjectRow>(folder, totals) && written;
    written = Report<LiquidMaterialRow>(folder, totals) && written;
    written = Report<GroundEffectTextureRow>(folder, totals) && written;
    written = Report<GroundEffectDoodadRow>(folder, totals) && written;
    TableReport::PrintTotals(totals);
    return written && totals.refused == 0 && totals.badTexts == 0 && totals.wrongRows == 0;
}
