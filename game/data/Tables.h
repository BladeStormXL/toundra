#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "engine/formats/tables/RowTable.h"

/**
 * The tables of the client, each named by the type of its rows:
 *
 *     const GameTablesRec* row = g_table<GameTablesRec>.Find(id);
 *
 * Find answers with the row of the newer file (.db2) when there is one, else with that of the 3.3.5 file (.dbc). Each is as its
 * file has it: FindStock and FindNewer ask one file.
 *
 * Who asks includes this file and the one of the row type. A new table is its row type, its name in HeldRows and its file in
 * TableRows.h. The rows are read when the client starts and stay where they are until it ends: a row pointer holds for the
 * session, on any thread.
 */
using HeldRows = Formats::RowTypes<
    class GameTablesRec,
    class gtBarberShopCostBaseRec,
    class gtChanceToMeleeCritBaseRec,
    class gtChanceToMeleeCritRec,
    class gtChanceToSpellCritBaseRec,
    class gtChanceToSpellCritRec,
    class gtCombatRatingsRec,
    class gtNPCManaCostScalerRec,
    class gtOCTClassCombatRatingScalarRec,
    class gtOCTRegenHPRec,
    class gtOCTRegenMPRec,
    class gtRegenHPPerSptRec,
    class gtRegenMPPerSptRec>;

/// A row type that is not in HeldRows has no table: this does not compile for it.
template <class Row>
    requires HeldRows::HAS<Row>
inline Formats::RowTable<Row> g_table;

struct StockTable;
struct TableReading;

namespace Tables {

/**
 * Reads the files of HeldRows from the open archives, and with them the tables `others` read, on several threads. Once: the
 * rows somebody holds are not read again.
 *
 * A 3.3.5 file the client needs and that cannot be read ends it; one it can do without gets a line in the console, and so does
 * a newer file that is damaged, has another layout than its row type, or holds rows the client has no key for. Returns the
 * 3.3.5 tables that were read, for who does not know the types of their rows.
 */
std::vector<StockTable> ReadAll(std::span<void (*const)(TableReading& reading)> others);

/// Whether a table of HeldRows has rows of a newer file of this name, "ChrRaces", in any case.
bool TookNewer(std::string_view name);

/// A file of the archives, whole.
struct NewerFile {
    std::string name;
    std::vector<std::byte> bytes;
};

/**
 * The newer files of a name the open archives hold, in the order they are read: that of the language of the client, then the
 * one without a language. Each is looked for in DB2FilesClient, then in DBFilesClient.
 */
std::vector<NewerFile> ReadNewerFiles(const char* name);

/// The four letters of the language of the client, or an empty text when it has none yet.
std::string Language();

} // namespace Tables
