#include "game/data/dbc/tables.h"
#include "engine/storm/storm.h"
#include "game/data/Tables.h"
#include "game/data/dbc/DBClient.h"
#include "game/data/records/GameTablesRec.h"
#include "game/data/records/gtBarberShopCostBaseRec.h"
#include "game/data/records/gtChanceToMeleeCritBaseRec.h"
#include "game/data/records/gtChanceToMeleeCritRec.h"
#include "game/data/records/gtChanceToSpellCritBaseRec.h"
#include "game/data/records/gtChanceToSpellCritRec.h"
#include "game/data/records/gtCombatRatingsRec.h"
#include "game/data/records/gtNPCManaCostScalerRec.h"
#include "game/data/records/gtOCTClassCombatRatingScalarRec.h"
#include "game/data/records/gtOCTRegenHPRec.h"
#include "game/data/records/gtOCTRegenMPRec.h"
#include "game/data/records/gtRegenHPPerSptRec.h"
#include "game/data/records/gtRegenMPPerSptRec.h"

/** One of the tables: the name GameTables.dbc knows its size by, and its values, a column of rows after another. */
struct GameTable {
    const char* name;
    float (*value)(int32_t number);
    const GameTablesRec* size = nullptr;
};

template <class Row>
static float ValueOf(int32_t number) {
    const Row* rec = g_table<Row>.Find(number);
    STORM_ASSERT(rec);
    return rec->m_data;
}

// In the order of GAME_TABLE.
static GameTable s_gameTables[NUM_GAMETABLES] = {
    { "BarberShopCostBase", &ValueOf<gtBarberShopCostBaseRec> },
    { "CombatRatings", &ValueOf<gtCombatRatingsRec> },
    { "ChanceToMeleeCrit", &ValueOf<gtChanceToMeleeCritRec> },
    { "ChanceToMeleeCritBase", &ValueOf<gtChanceToMeleeCritBaseRec> },
    { "ChanceToSpellCrit", &ValueOf<gtChanceToSpellCritRec> },
    { "ChanceToSpellCritBase", &ValueOf<gtChanceToSpellCritBaseRec> },
    { "NPCManaCostScaler", &ValueOf<gtNPCManaCostScalerRec> },
    { "OCTRegenHP", &ValueOf<gtOCTRegenHPRec> },
    { "OCTRegenMP", &ValueOf<gtOCTRegenMPRec> },
    { "RegenHPPerSpt", &ValueOf<gtRegenHPPerSptRec> },
    { "RegenMPPerSpt", &ValueOf<gtRegenMPPerSptRec> },
    { "OCTClassCombatRatingScalar", &ValueOf<gtOCTClassCombatRatingScalarRec> },
};

void GameTablesInitialize() {
    for (GameTable& table : s_gameTables) {
        table.size = nullptr;

        for (const GameTablesRec& rec : g_table<GameTablesRec>.Rows()) {
            if (!SStrCmpI(table.name, rec.m_name, STORM_MAX_STR)) {
                table.size = &rec;
                break;
            }
        }

        STORM_ASSERT(table.size);
    }
}

float GetGameTableValue(GAME_TABLE tableEnum, int32_t rowIndex, int32_t columnIndex) {
    STORM_ASSERT(tableEnum < NUM_GAMETABLES);
    const GameTable& table = s_gameTables[tableEnum];
    STORM_ASSERT(static_cast<uint32_t>(rowIndex) < static_cast<uint32_t>(table.size->m_numRows));
    STORM_ASSERT(static_cast<uint32_t>(columnIndex) < static_cast<uint32_t>(table.size->m_numColumns));
    return table.value(rowIndex + columnIndex * table.size->m_numRows);
}
