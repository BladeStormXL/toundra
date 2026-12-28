#pragma once

#include <span>
#include <vector>
#include "engine/formats/tables/RowTable.h"

/**
 * The tables of the client, each named by the type of its rows:
 *
 *     const GameTablesRec* row = g_table<GameTablesRec>.Find(id);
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
 * Reads the 3.3.5 files of HeldRows from the open archives, and with them the tables `others` read, on several threads. A
 * table the client needs and that cannot be read ends it; one it can do without gets a line in the console. Returns the
 * tables that were read, for who does not know the types of their rows.
 */
std::vector<StockTable> ReadAll(std::span<void (*const)(TableReading& reading)> others);

} // namespace Tables
