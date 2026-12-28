#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstring>
#include <windows.h>
#include "engine/storm/SLog.h"
#include "engine/storm/SOption.h"
#include "engine/storm/storm.h"

static int32_t s_logsysteminit;

static uintptr_t s_sequence;

static char s_defaultdir[MAX_PATH];

static CRITICAL_SECTION s_defaultdir_critsect;

static _LOG* s_loghead[4];

static CRITICAL_SECTION s_critsect[4];

static bool s_diagnosticsInMemory;

static void (*s_listener)(const char* filename, const char* line);

/// What a log in memory keeps of its start, what it holds at most, and what stays of its end once it is full.
static constexpr uint32_t MEMORY_FIRST = 0x2000;
static constexpr uint32_t MEMORY_FULL = 0xC000;
static constexpr uint32_t MEMORY_LAST = 0x6000;
/// A longer one is cut when it is the last of the first lines.
static constexpr uint32_t MEMORY_LONGEST_LINE = 0x1000;

static uint32_t PathGetRootChars(const char* path) {
    if (*path == '/') {
        return 1;
    }

    uint32_t length = SStrLen(path);

    if (length < 2) {
        return 0;
    }

    if (path[1] == ':') {
        return (path[2] == '\\') + 2;
    }

    if (path[0] != '\\' || path[1] != '\\') {
        return 0;
    }

    const char* curr = path + 2;

    for (int32_t i = 0; i < 2; i++) {
        if (curr) {
            curr = SStrChr(curr, '\\') + 1;
        }
    }

    return curr ? static_cast<uint32_t>(curr - path) : length;
}

static void FlushLog(_LOG* logptr) {
    if (logptr->bufferused) {
        DWORD byteswritten;
        WriteFile(logptr->file, logptr->buffer, logptr->bufferused, &byteswritten, nullptr);
        FlushFileBuffers(logptr->file);
        logptr->bufferused = 0;
        logptr->pendpoint = 0;
    }
}

static bool IsInMemory(const _LOG* logptr) {
    return s_diagnosticsInMemory && (logptr->flags & SLOG_FLAG_DIAGNOSTIC);
}

/// Where the line that holds a position ends.
static uint32_t EndOfLine(const _LOG* logptr, uint32_t position) {
    const void* end = memchr(&logptr->buffer[position], '\n', logptr->bufferused - position);
    return end ? static_cast<uint32_t>(static_cast<const char*>(end) - logptr->buffer) + 1 : logptr->bufferused;
}

/// Makes room in a log kept in memory: the lines between its first ones and its last ones go.
static void ForgetMiddle(_LOG* logptr) {
    if (logptr->bufferused < MEMORY_FULL) {
        return;
    }

    if (!logptr->first) {
        logptr->first = std::min(EndOfLine(logptr, MEMORY_FIRST), MEMORY_FIRST + MEMORY_LONGEST_LINE);
    }

    const uint32_t last = EndOfLine(logptr, logptr->bufferused - MEMORY_LAST);

    if (last > logptr->first) {
        memmove(&logptr->buffer[logptr->first], &logptr->buffer[last], logptr->bufferused - last);
        logptr->bufferused -= last - logptr->first;
    }
}

static _LOG* LockLog(HSLOG log, HLOCKEDLOG* lockedhandle, int32_t createifnecessary) {
    if (!log) {
        *lockedhandle = reinterpret_cast<HLOCKEDLOG>(-1);
        return nullptr;
    }

    uintptr_t index = reinterpret_cast<uintptr_t>(log) & 3;
    EnterCriticalSection(&s_critsect[index]);
    *lockedhandle = reinterpret_cast<HLOCKEDLOG>(index);

    _LOG** prevptr = &s_loghead[index];

    for (_LOG* logptr = s_loghead[index]; logptr; logptr = logptr->next) {
        if (logptr->log == log) {
            return logptr;
        }

        prevptr = &logptr->next;
    }

    if (!createifnecessary) {
        LeaveCriticalSection(&s_critsect[index]);
        *lockedhandle = reinterpret_cast<HLOCKEDLOG>(-1);
        return nullptr;
    }

    _LOG* logptr = static_cast<_LOG*>(VirtualAlloc(nullptr, sizeof(_LOG), MEM_COMMIT, PAGE_READWRITE));
    *prevptr = logptr;

    if (!logptr) {
        LeaveCriticalSection(&s_critsect[index]);
        *lockedhandle = reinterpret_cast<HLOCKEDLOG>(-1);
        return nullptr;
    }

    logptr->log = log;
    logptr->next = nullptr;
    logptr->filename[0] = 0;
    logptr->file = INVALID_HANDLE_VALUE;
    logptr->bufferused = 0;
    logptr->pendpoint = 0;
    logptr->first = 0;

    return logptr;
}

static void OutputIndent(_LOG* logptr) {
    int32_t indent = logptr->indent;

    if (indent > 0) {
        if (indent >= 128) {
            indent = 128;
        }

        memset(&logptr->buffer[logptr->bufferused], ' ', indent);
        logptr->buffer[logptr->bufferused + indent] = 0;
        logptr->bufferused += indent;
    }
}

static void OutputReturn(_LOG* logptr) {
    strcpy(&logptr->buffer[logptr->bufferused], "\r\n");
    logptr->bufferused += 2;
}

static void OutputTime(_LOG* logptr, int32_t show) {
    // The lock is that of one log: another thread may be here with another one.
    static thread_local uint32_t lasttime;
    static thread_local char timestr[64];
    static thread_local uint32_t timestrlen;

    if (!logptr->timeStamp) {
        return;
    }

    DWORD time = GetTickCount();

    if (time != lasttime) {
        lasttime = time;

        SYSTEMTIME systime;
        GetLocalTime(&systime);
        wsprintfA(timestr, "%u/%u %02u:%02u:%02u.%03u  ", systime.wMonth, systime.wDay, systime.wHour, systime.wMinute, systime.wSecond, systime.wMilliseconds);
        timestrlen = SStrLen(timestr);
    }

    if (show) {
        memcpy(&logptr->buffer[logptr->bufferused], timestr, timestrlen + 1);
    } else {
        memset(&logptr->buffer[logptr->bufferused], ' ', timestrlen);
        logptr->buffer[logptr->bufferused + timestrlen] = 0;
    }

    logptr->bufferused += timestrlen;
}

static void UnlockDeleteLog(_LOG* logptr, HLOCKEDLOG lockedhandle) {
    uintptr_t index = reinterpret_cast<uintptr_t>(lockedhandle);
    _LOG** prevptr = &s_loghead[index];

    for (_LOG* curr = s_loghead[index]; curr; curr = curr->next) {
        if (curr == logptr) {
            *prevptr = curr->next;
            VirtualFree(curr, 0, MEM_RELEASE);
            break;
        }

        prevptr = &curr->next;
    }

    LeaveCriticalSection(&s_critsect[index]);
}

static void UnlockLog(HLOCKEDLOG lockedhandle) {
    LeaveCriticalSection(&s_critsect[reinterpret_cast<uintptr_t>(lockedhandle)]);
}

static const char* PrependDefaultDir(char* newfilename, uint32_t newfilenamesize, const char* filename) {
    if (!filename || !*filename || filename[1] == ':' || SStrChr(filename, '\\')) {
        return filename;
    }

    EnterCriticalSection(&s_defaultdir_critsect);

    if (s_defaultdir[0]) {
        size_t chars = SStrCopy(newfilename, s_defaultdir, newfilenamesize);
        SStrCopy(&newfilename[chars], filename, newfilenamesize - chars);
    } else {
        GetModuleFileNameA(GetModuleHandleA(nullptr), newfilename, newfilenamesize);

        char* slash = SStrChrR(newfilename, '\\');

        if (slash) {
            *slash = 0;
        }

        SStrPack(newfilename, "\\", newfilenamesize);
        SStrPack(newfilename, filename, newfilenamesize);
    }

    LeaveCriticalSection(&s_defaultdir_critsect);

    return newfilename;
}

void STORMAPI SLogClose(HSLOG log) {
    if (!s_logsysteminit) {
        return;
    }

    HLOCKEDLOG lockedhandle;
    _LOG* logptr = LockLog(log, &lockedhandle, 0);

    if (!logptr) {
        return;
    }

    if (logptr->file != INVALID_HANDLE_VALUE) {
        FlushLog(logptr);
        CloseHandle(logptr->file);
    } else if (IsInMemory(logptr) && logptr->bufferused) {
        // The report of a crash may still tell what it holds. No handle names it any more.
        logptr->log = nullptr;
        UnlockLog(lockedhandle);
        return;
    }

    UnlockDeleteLog(logptr, lockedhandle);
}

void STORMAPI SLogFlush(HSLOG log) {
    HLOCKEDLOG lockedhandle;
    _LOG* logptr = LockLog(log, &lockedhandle, 0);

    if (logptr) {
        if (logptr->file != INVALID_HANDLE_VALUE) {
            FlushLog(logptr);
        }

        UnlockLog(lockedhandle);
    }
}

void STORMAPI SLogFlushAll() {
    for (int32_t i = 0; i < 4; i++) {
        EnterCriticalSection(&s_critsect[i]);

        for (_LOG* logptr = s_loghead[i]; logptr; logptr = logptr->next) {
            if (logptr->file != INVALID_HANDLE_VALUE) {
                FlushLog(logptr);
            }
        }

        LeaveCriticalSection(&s_critsect[i]);
    }
}

void STORMAPI SLogInitialize() {
    if (s_logsysteminit) {
        return;
    }

    for (int32_t i = 0; i < 4; i++) {
        InitializeCriticalSection(&s_critsect[i]);
    }

    InitializeCriticalSection(&s_defaultdir_critsect);
    s_logsysteminit = 1;
}

static void PathStripFilename(char* path) {
    char* backslash = SStrChrR(path, '\\');
    char* slash = SStrChrR(path, '/');
    char* last = backslash > slash ? backslash : slash;

    if (last) {
        char* root = &path[PathGetRootChars(path)];

        if (last >= root) {
            last[1] = 0;
        } else {
            *root = 0;
        }
    }
}

static void PathConvertSlashes(char* path) {
    for (char* curr = SStrChr(path, '/'); curr; curr = SStrChr(curr + 1, '/')) {
        *curr = '\\';
    }
}

static int32_t CreateFileDirectory(const char* path) {
    if (!path) {
        SErrSetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }

    char buffer[MAX_PATH];
    SStrCopy(buffer, path, sizeof(buffer));
    PathStripFilename(buffer);

    char* dirs = &buffer[PathGetRootChars(buffer)];
    PathConvertSlashes(dirs);

    for (char* curr = SStrChr(dirs, '\\'); curr; curr = SStrChr(curr + 1, '\\')) {
        *curr = 0;
        CreateDirectoryA(buffer, nullptr);
        *curr = '\\';
    }

    return CreateDirectoryA(buffer, nullptr);
}

static int32_t OpenLogFile(const char* filename, void** file, uint32_t flags) {
    if (!filename || !*filename) {
        *file = INVALID_HANDLE_VALUE;
        return 0;
    }

    char newfilename[MAX_PATH];
    const char* path = PrependDefaultDir(newfilename, sizeof(newfilename), filename);
    int32_t append = (flags & SLOG_FLAG_APPEND) != 0;
    CreateFileDirectory(path);

    *file = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, append ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    int32_t result = *file != INVALID_HANDLE_VALUE;

    if (result && append) {
        SetFilePointer(*file, 0, nullptr, FILE_END);
    }

    return result;
}

/// Drops what a closed log of that name still holds in memory: only the last one is kept.
static void ForgetClosed(const char* filename) {
    for (uintptr_t index = 0; index < 4; index++) {
        EnterCriticalSection(&s_critsect[index]);
        _LOG* logptr = s_loghead[index];

        while (logptr && (logptr->log || SStrCmpI(logptr->filename, filename, STORM_MAX_STR))) {
            logptr = logptr->next;
        }

        if (logptr) {
            UnlockDeleteLog(logptr, reinterpret_cast<HLOCKEDLOG>(index));
        } else {
            LeaveCriticalSection(&s_critsect[index]);
        }
    }
}

int32_t STORMAPI SLogCreate(const char* filename, uint32_t flags, HSLOG* log) {
    if (!filename || !*filename || !log) {
        SErrSetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }

    *log = nullptr;

    if (flags & SLOG_FLAG_NOFILE) {
        filename = "";
        flags &= ~SLOG_FLAG_OPENFILE;
    }

    if (s_diagnosticsInMemory && (flags & SLOG_FLAG_DIAGNOSTIC)) {
        flags &= ~SLOG_FLAG_OPENFILE;
        ForgetClosed(filename);
    }

    void* file = INVALID_HANDLE_VALUE;

    if ((flags & SLOG_FLAG_OPENFILE) && !OpenLogFile(filename, &file, flags)) {
        return 0;
    }

    *log = reinterpret_cast<HSLOG>(++s_sequence);

    HLOCKEDLOG lockedhandle;
    _LOG* logptr = LockLog(*log, &lockedhandle, 1);

    if (!logptr) {
        *log = nullptr;
        return 0;
    }

    logptr->file = file;
    SStrCopy(logptr->filename, filename, sizeof(logptr->filename));
    logptr->flags = flags;
    logptr->timeStamp = 1;
    logptr->indent = 0;
    UnlockLog(lockedhandle);

    return 1;
}

void STORMAPI SLogDestroy() {
    SLogFlushAll();

    for (int32_t i = 0; i < 4; i++) {
        EnterCriticalSection(&s_critsect[i]);

        while (s_loghead[i]) {
            if (!s_loghead[i]->log) {
                EnterCriticalSection(&s_critsect[i]);
                UnlockDeleteLog(s_loghead[i], reinterpret_cast<HLOCKEDLOG>(static_cast<uintptr_t>(i)));
                continue;
            }

            char filename[MAX_PATH];
            SStrCopy(filename, s_loghead[i]->filename, STORM_MAX_STR);
            SLogClose(s_loghead[i]->log);
            SErrReportNamedResourceLeak("HSLOG", filename);
        }

        LeaveCriticalSection(&s_critsect[i]);
    }

    s_logsysteminit = 0;

    for (int32_t i = 0; i < 4; i++) {
        DeleteCriticalSection(&s_critsect[i]);
    }

    DeleteCriticalSection(&s_defaultdir_critsect);
}

static int32_t PrepareLog(_LOG* logptr) {
    if (logptr->file != INVALID_HANDLE_VALUE) {
        return 1;
    }

    if (OpenLogFile(logptr->filename, &logptr->file, logptr->flags)) {
        return 1;
    }

    logptr->filename[0] = 0;
    return 0;
}

void SLogKeepDiagnosticsInMemory() {
    s_diagnosticsInMemory = true;
}

void SLogSetListener(void (*listener)(const char* filename, const char* line)) {
    s_listener = listener;
}

void SLogSave(HSLOG log) {
    HLOCKEDLOG lockedhandle;
    _LOG* logptr = LockLog(log, &lockedhandle, 0);

    if (!logptr) {
        return;
    }

    if (IsInMemory(logptr)) {
        logptr->flags &= ~SLOG_FLAG_DIAGNOSTIC;

        if (PrepareLog(logptr)) {
            FlushLog(logptr);
        }
    }

    UnlockLog(lockedhandle);
}

void SLogReadMemory(void (*read)(void* param, const char* filename, const char* text, uint32_t length), void* param) {
    for (int32_t i = 0; i < 4 && s_logsysteminit; i++) {
        // The thread that failed may have stopped another one inside a log: nothing waits here.
        if (!TryEnterCriticalSection(&s_critsect[i])) {
            continue;
        }

        for (const _LOG* logptr = s_loghead[i]; logptr; logptr = logptr->next) {
            if (IsInMemory(logptr) && logptr->bufferused) {
                read(param, logptr->filename, logptr->buffer, logptr->bufferused);
            }
        }

        LeaveCriticalSection(&s_critsect[i]);
    }
}

void STORMAPI SLogVWrite(HSLOG log, const char* format, va_list arglist) {
    HLOCKEDLOG lockedhandle;
    _LOG* logptr = LockLog(log, &lockedhandle, 0);

    if (!logptr) {
        return;
    }

    const bool inMemory = IsInMemory(logptr);

    if (inMemory || PrepareLog(logptr)) {
        const uint32_t start = logptr->bufferused;
        OutputTime(logptr, 1);
        OutputIndent(logptr);
        // With room for the end of the line.
        SStrVPrintf(&logptr->buffer[logptr->bufferused], sizeof(logptr->buffer) - 2 - logptr->bufferused, format, arglist);
        logptr->bufferused += SStrLen(&logptr->buffer[logptr->bufferused]);
        OutputReturn(logptr);

        if (g_opt.echotooutputdebugstring) {
            OutputDebugStringA(&logptr->buffer[logptr->pendpoint]);
        }

        if (s_listener && (logptr->flags & SLOG_FLAG_DIAGNOSTIC)) {
            s_listener(logptr->filename, &logptr->buffer[start]);
        }

        logptr->pendpoint = logptr->bufferused;

        if (inMemory) {
            ForgetMiddle(logptr);
        } else if (logptr->flags & SLOG_FLAG_DIAGNOSTIC) {
            // The last lines before a crash are the ones looked for. The system has them, the disk may wait.
            DWORD written;
            WriteFile(logptr->file, logptr->buffer, logptr->bufferused, &written, nullptr);
            logptr->bufferused = 0;
            logptr->pendpoint = 0;
        } else if (logptr->bufferused >= 0xC000) {
            FlushLog(logptr);
        }
    }

    UnlockLog(lockedhandle);
}

void SLogWrite(HSLOG log, const char* format, ...) {
    va_list arglist;
    va_start(arglist, format);
    SLogVWrite(log, format, arglist);
    va_end(arglist);
}
