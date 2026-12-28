#include "game/data/dbc/StringLookups.h"
#include "game/data/Tables.h"
#include "game/data/records/StringLookupsRec.h"

const char* StringLookup(STRINGLOOKUP lookup) {
    const StringLookupsRec* rec = g_table<StringLookupsRec>.Find(lookup);
    return rec ? rec->m_String : nullptr;
}
