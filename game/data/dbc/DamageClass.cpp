#include "game/data/dbc/DamageClass.h"
#include <algorithm>
#include "engine/console/IConsole.h"
#include "engine/storm/storm.h"
#include "game/data/Tables.h"
#include "game/data/records/ResistancesRec.h"

static constexpr int32_t NUM_DAMAGE_CLASSES = 7;

static int32_t s_physicalDamageClassID = -1;

void InitResistances() {
    s_physicalDamageClassID = -1;

    if (g_table<ResistancesRec>.Size() != NUM_DAMAGE_CLASSES) {
        ConsolePrintf("Warning: The Resistances table has the wrong number of entries");
    }

    for (int32_t i = 0; i < std::min(g_table<ResistancesRec>.Size(), NUM_DAMAGE_CLASSES); i++) {
        if (g_table<ResistancesRec>.At(i)->m_flags & RESISTANCE_FLAG_PHYSICAL) {
            s_physicalDamageClassID = i;
        }
    }
}

int32_t GetPhysicalDamageClassID() {
    STORM_ASSERT(s_physicalDamageClassID != -1);

    return s_physicalDamageClassID;
}

uint32_t GetPhysicalDamageClassMask() {
    return 1 << s_physicalDamageClassID;
}
