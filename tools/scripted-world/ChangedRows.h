#pragma once

#include <cstdint>
#include "game/data/Tables.h"
#include "tools/scripted-world/ScriptedWorld.h"

/// The 3.3.5 row of a number, for a scene that makes it say something else; the client only reads it.
template <class Row>
Row& RowToChange(int32_t id) {
    const uint32_t place = g_table<Row>.StockIndex().Find(static_cast<uint32_t>(id));
    Check(place < g_table<Row>.StockRows().size(), "the files of the game have the row %d", id);
    return g_table<Row>.FinishStock()[place];
}
