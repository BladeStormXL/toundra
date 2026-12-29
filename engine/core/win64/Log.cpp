#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <windows.h>
#include "engine/core/files/File.h"
#include "engine/core/threads/Lock.h"
#include "engine/core/debug/Log.h"
#include "engine/core/system/Process.h"
#include "engine/core/text/Path.h"
#include "engine/core/text/String.h"
#include "engine/core/threads/Thread.h"
#include "engine/core/system/Time.h"

char* System_Log::DefaultPreamble() {
    Toundra::Time::TimeRec rec;
    Toundra::Time::BreakTime(s_startTime, rec);

    char nativeName[1024];
    char computerName[256];
    DWORD size = sizeof(nativeName);

    if (GetComputerNameA(nativeName, &size)) {
        System_File::FromNativeName(computerName, sizeof(computerName), nativeName);
    } else {
        Toundra::String::Copy(computerName, "<unknown>", sizeof(computerName));
    }

    char* preamble = static_cast<char*>(malloc(4096));
    Toundra::String::Format(preamble, 4096, "\n#-----------------------------------------------------------\n# System started at %04d-%02d-%02d %02d:%02d:%02d.%04d\n# system: %s\n#-----------------------------------------------------------\n", rec.year, rec.month, rec.day, rec.hour, rec.minute, rec.second, rec.nanosecond / 100000, computerName);

    return preamble;
}

char* System_Log::DefaultDayHeader() {
    Toundra::Time::TimeRec rec;
    Toundra::Time::BreakTime(Toundra::Time::GetTimestamp(), rec);

    char nativeName[1024];
    char computerName[256];
    DWORD size = sizeof(nativeName);

    if (GetComputerNameA(nativeName, &size)) {
        System_File::FromNativeName(computerName, sizeof(computerName), nativeName);
    } else {
        Toundra::String::Copy(computerName, "<unknown>", sizeof(computerName));
    }

    char* header = static_cast<char*>(malloc(4096));
    Toundra::String::Format(header, 4096, "\n#-----------------------------------------------------------\n# %04d-%02d-%02d\n# system: %s\n#-----------------------------------------------------------\n", rec.year, rec.month, rec.day, computerName);

    return header;
}

uint32_t System_Log::LogThread(void* param) {
    uint32_t lastFlush = static_cast<uint32_t>(Toundra::Time::Milliseconds());

    while (s_state > 0) {
        Sleep(100);
        uint32_t now = static_cast<uint32_t>(Toundra::Time::Milliseconds());

        if (now - lastFlush > 5000) {
            lastFlush = now;

            if (Acquire(0)) {
                FlushLogs(false);
                Toundra::Lock::MutexLeave(s_mutex);
            }
        }
    }

    s_threadDone = true;

    return 0;
}
