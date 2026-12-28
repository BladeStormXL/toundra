#include "engine/storm/storm.h"

// Linked into the client made for players only: its logs stay in memory, for the report of a crash.
static struct QuietLogs {
    QuietLogs() {
        SLogKeepDiagnosticsInMemory();
    }
} s_quietLogs;
