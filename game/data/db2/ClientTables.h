#pragma once

#include <string>
#include <string_view>
#include <vector>
#include "engine/formats/tables/Table.h"
#include "game/data/db2/CharacterRows.h"
#include "game/data/db2/CreatureRows.h"
#include "game/data/db2/GroundEffectRows.h"
#include "game/data/db2/LiquidRows.h"

/**
 * The tables whose 3.3.5 file (.dbc) the client also reads into a record of its own (DBClient.h). The others that have a
 * newer file (.db2) are in Tables.h.
 *
 * When a newer file is present its data are used (TableRules.h): for an id both files have the row of the newer file
 * wins, as its file has it, and the row of the 3.3.5 file is kept apart, whole. Neither is filled from the other. A row
 * only one file has is the row of that file. The rows of the newer files come first, then those the 3.3.5 file alone
 * has. A newer file whose layout is not the one its row type was written for is left out, with one line in the console
 * that names the table and both layout numbers; so is a damaged one. Without any newer file a table holds the rows of
 * the 3.3.5 file, in its order.
 *
 * The rows are read when the client starts and stay where they are until it ends: a row pointer holds for the
 * session. The rows of liquids and of ground effects are loaded and joined, but nothing draws from them yet: the client
 * still reads its 3.3.5 tables for both.
 *
 * A newer file may hold parts the client has no key for. Their rows are not in the table; the console says how many
 * a file kept back, and Sources() counts them.
 */
extern Formats::Table<LiquidTypeRow> g_liquidTypeTable;
extern Formats::Table<LiquidMaterialRow> g_liquidMaterialTable;
extern Formats::Table<GroundEffectTextureRow> g_groundEffectTextureTable;
extern Formats::Table<GroundEffectDoodadRow> g_groundEffectDoodadTable;
/// The creatures: the models and the looks of the 3.3.5 files, and those of the newer files where the data has them,
/// each row as its file has it. CreatureLooks.h says which row an id means.
extern Formats::Table<CreatureModelRow> g_creatureModelTable;
extern Formats::Table<CreatureDisplayRow> g_creatureDisplayTable;
/// The creatures made like the character of a player, of both kinds of file.
extern Formats::Table<CreatureExtraRow> g_creatureExtraTable;

namespace ClientTables {

/** Reads the tables from the open archives. Without the 3.3.5 files of the models and the looks of creatures the client ends. */
void Load();

/**
 * The files of a table as Load reads them, in its order: the 3.3.5 file, then the newer ones (Tables::ReadNewerFiles). A
 * file the archives do not hold is not in the list.
 *
 * @param table     the name of the table, as its files have it
 */
std::vector<Formats::TableSource> ReadSources(const char* table);

/** Whether Load took a newer file of this name, in any case; one that was refused is not taken. */
bool TookNewer(std::string_view table);

} // namespace ClientTables
