#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <windows.h>
#include "engine/core/debug/Debug.h"
#include "engine/core/files/File.h"
#include "engine/core/threads/Lock.h"
#include "engine/core/system/Process.h"
#include "engine/core/text/Path.h"
#include "engine/core/text/String.h"
#include "engine/core/system/Time.h"

static bool s_continueAfterAssert;

static Toundra::Lock::Mutex s_dbgHelpLock;

static HMODULE s_dbgHelp;

static bool s_dbgHelpInitialized;

// A fault is only caught in a function called from the __try block, not in the block itself.
static __declspec(noinline) void RaiseBreakpoint() {
    __debugbreak();
}

void Toundra::Debug::Breakpoint() {
    __try {
        RaiseBreakpoint();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void Toundra::Debug::DefaultCallback(const char* expression, const char* message, const char* fileName, uint32_t lineNumber) {
    char text[2048];
    char path[512];
    char canonical[256];
    char directory[512];
    Toundra::Time::TimeRec rec;

    Toundra::Time::BreakTime(Toundra::Time::GetTimestamp(), rec);
    Toundra::String::Format(text, sizeof(text), "%04d/%02d/%02d %02d:%02d:%02d  %s(%d) : Assertion failed: %s  \"%s\"\n", rec.year, rec.month, rec.day, rec.hour, rec.minute, rec.second, CanonicalStr(fileName, canonical, sizeof(canonical)), lineNumber, expression, message);
    fprintf(stderr, "%s", text);

    Toundra::Process::GetProcessDirectory(directory, sizeof(directory));
    Toundra::String::Append(directory, "Errors", sizeof(directory));
    Toundra::File::CreateDirectory(directory, true);
    Toundra::String::Append(directory, "/Assert.log", sizeof(directory));
    Toundra::String::MakeBackslashPath(directory, path, sizeof(path));

    FILE* stream = nullptr;
    fopen_s(&stream, path, "a");

    if (stream) {
        fprintf(stream, "%s", text);
        fclose(stream);
    }

    Breakpoint();

    if (!s_continueAfterAssert) {
        abort();
    }
}

void System_Debug::ShutdownProc() {
    if (s_dbgHelpInitialized && s_dbgHelp) {
        Toundra::Lock::MutexEnter(s_dbgHelpLock);

        if (s_dbgHelp) {
            FreeLibrary(s_dbgHelp);
            s_dbgHelp = nullptr;
        }

        Toundra::Lock::MutexLeave(s_dbgHelpLock);
        Toundra::Lock::MutexDestroy(s_dbgHelpLock);
    }
}
