/*
 * An extension host that reads the 3.3.5 tables of the client: at the first frame, the numbers of a row and its texts,
 * by the number of a column in the file. It sees the public headers alone. ExtHostTest gives it a table "rows" of its
 * own, ExtTablesTest the one of the client.
 */
#include "ext_host_api.h"
#include "ext_tables.h"
#include <stdio.h>

/* Columns of ChrRaces.dbc: the model of the men, the short name of the race, and its name in the language of the client. */
enum { COLUMN_MODEL = 4, COLUMN_PREFIX = 6, COLUMN_NAME = 14, RACE = 2 };

static const ext_host_api* s_api;
static const ext_api* s_table;
static const ext_rows_api* s_rows;
static int s_done;

static void OnFrame(void) {
    ext_rows_table races = { sizeof(ext_rows_table), 0, 0, 0, 0, 0 };
    const void* table;
    const char* prefix;
    const char* name;
    uint32_t place, model;
    char text[160];

    if (s_done) {
        return;
    }

    s_done = 1;
    table = s_rows->find("ChrRaces", &races);
    place = s_rows->place(table, RACE);
    prefix = s_rows->text(table, place, COLUMN_PREFIX);
    name = s_rows->text(table, place, COLUMN_NAME);

    if (!table || !prefix || !name || !s_rows->number(table, place, COLUMN_MODEL, &model)) {
        s_table->log(s_table, EXT_LOG_ERROR, "no row");
        return;
    }

    snprintf(text, sizeof(text), "rows %u columns %u place %u model %u prefix %s name %s", (unsigned)races.rows, (unsigned)races.columns, (unsigned)place, (unsigned)model, prefix, name);
    s_table->log(s_table, EXT_LOG_INFO, text);
}

int32_t ext_host_start(const ext_host_api* api) {
    if (api->abi != EXT_HOST_ABI || api->struct_size < EXT_HOST_NEEDS(get)) {
        return 0;
    }

    s_rows = (const ext_rows_api*)api->get("rows", EXT_ROWS_VERSION);

    if (!s_rows || s_rows->struct_size < EXT_TABLE_NEEDS(ext_rows_api, text)) {
        return 0;
    }

    s_table = api->open("host-rows");

    if (!s_table) {
        return 0;
    }

    s_api = api;
    s_done = 0;
    api->set_frame(OnFrame);
    return 1;
}

void ext_host_stop(void) {
    s_api->close(s_table);
}
