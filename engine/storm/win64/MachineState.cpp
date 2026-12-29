#include <bit>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <windows.h>
#include <dbghelp.h>
#include <tlhelp32.h>
#include <winternl.h>
#include "engine/base/Processor.h"
#include "engine/storm/storm.h"
#include "engine/storm/MachineState.h"

#define CV_SIGNATURE_NB10 0x3031424E
#define CV_SIGNATURE_RSDS 0x53445352

#define LOG_PTR "%016llX"
#define LOG_PTR_EXTRA 8

/// The system's library that writes dumps, loaded when a report needs it.
class CDbgHelpDll {
    public:
    decltype(&::MiniDumpWriteDump) MiniDumpWriteDump;

    int32_t Load();
};

struct LOADEDMODULE {
    char name[256];
    void* base;
    uint32_t size;
};

struct MEMDUMP {
    void (*logLineProc)(void*, const char*, ...);
    void* logLineProcParam;
};

enum DUMP_THREAD : LONG {
    DUMP_THREAD_WAITED_FOR,
    DUMP_THREAD_STARTED,
    DUMP_THREAD_ABANDONED, // before it started: its file is closed by now
};

struct MiniDumpParam {
    void* logfile;
    EXCEPTION_POINTERS* exceptionPointers;
    uint32_t threadId;
    int32_t result;
    /// One of DUMP_THREAD.
    volatile LONG state;
    uint32_t userStringCount;
    const char** userStrings;
};

struct MODULEDEBUGINFO {
    char pdbName[64];
    GUID guid;
    uint32_t age;
    uint32_t signature;
    uint32_t checksum;
    uint32_t timeDateStamp;
};

static char s_monthNames[12][4] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };

int32_t g_memFullError;

static LONG sgRecursionLevel;

static CALL_NOTES s_callNotes;

static CDbgHelpDll sgDbgHelpDll;

int32_t CDbgHelpDll::Load() {
    if (!this->MiniDumpWriteDump) {
        // The system's own: the folder of a game often holds a very old one.
        if (HMODULE module = LoadLibraryExA("dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
            this->MiniDumpWriteDump = reinterpret_cast<decltype(this->MiniDumpWriteDump)>(GetProcAddress(module, "MiniDumpWriteDump"));
        }
    }

    return this->MiniDumpWriteDump != nullptr;
}

static void sLogSeparatorLine(void (*logLineProc)(void*, const char*, ...), void* logLineProcParam, char character, int32_t longLine) {
    char line[80];
    uint32_t length = longLine ? 78 : 40;
    memset(line, character, length);
    line[length] = 0;
    logLineProc(logLineProcParam, "%s", line);
}

static void sLogHeader(void (*logLineProc)(void*, const char*, ...), void* logLineProcParam, const char* headerString) {
    logLineProc(logLineProcParam, "");
    sLogSeparatorLine(logLineProc, logLineProcParam, '-', 0);
    logLineProc(logLineProcParam, "    %s", headerString);
    sLogSeparatorLine(logLineProc, logLineProcParam, '-', 0);
    logLineProc(logLineProcParam, "");
}

static void sLogMemoryHexDump(void (*logLineProc)(void*, const char*, ...), void* logLineProcParam, uint8_t* address, uint32_t numBytes, int32_t alignedLines) {
    char buffer[80 + LOG_PTR_EXTRA];
    uint32_t numLines = numBytes >> 4;
    uint32_t offset = reinterpret_cast<uintptr_t>(address) & 0xF;

    if (alignedLines) {
        memset(buffer, ' ', 78 + LOG_PTR_EXTRA);
        buffer[0] = '*';
        char* marker = &buffer[10 + LOG_PTR_EXTRA + 3 * offset + (offset >> 2)];
        buffer[78 + LOG_PTR_EXTRA] = 0;
        buffer[2] = '=';
        memcpy(&buffer[4], "addr", 4);
        marker[0] = '*';
        marker[1] = '*';
        buffer[62 + LOG_PTR_EXTRA + offset] = '*';
        logLineProc(logLineProcParam, "%s", buffer);

        if (offset) {
            address -= offset;
            ++numLines;
        }
    }

    for (; numLines; --numLines) {
        char* text = buffer + sprintf(buffer, LOG_PTR ": ", reinterpret_cast<uintptr_t>(address));

        if (IsBadReadPtr(address, 16)) {
            strcpy(text, "<can't read from this address>");
            logLineProc(logLineProcParam, "%s", buffer);
            return;
        }

        text += sprintf(text, "%02X %02X %02X %02X  ", address[0], address[1], address[2], address[3]);
        text += sprintf(text, "%02X %02X %02X %02X  ", address[4], address[5], address[6], address[7]);
        text += sprintf(text, "%02X %02X %02X %02X  ", address[8], address[9], address[10], address[11]);
        text += sprintf(text, "%02X %02X %02X %02X  ", address[12], address[13], address[14], address[15]);

        for (uint32_t i = 0; i < 16; ++i) {
            text[i] = isprint(address[i]) ? address[i] : '.';
        }

        text[16] = 0;
        logLineProc(logLineProcParam, "%s", buffer);
        address += 16;
    }
}

static const char* sGetPathLeaf(const char* path) {
    const char* leaf = nullptr;
    const char* slash = strrchr(path, '/');

    if (slash) {
        leaf = slash;
    }

    const char* backslash = strrchr(path, '\\');

    if (backslash && backslash > leaf) {
        leaf = backslash;
    }

    const char* colon = strrchr(path, ':');

    if (colon && colon > leaf) {
        leaf = colon;
    }

    return leaf ? leaf + 1 : path;
}

static void sLogExeFile(void (*logLineProc)(void*, const char*, ...), void* logLineProcParam) {
    char exeFullPath[MAX_PATH];
    GetModuleFileNameA(nullptr, exeFullPath, sizeof(exeFullPath));
    logLineProc(logLineProcParam, "%-10s%s", "Exe:", exeFullPath);
}

static void sLogDateTimeString(void (*logLineProc)(void*, const char*, ...), void* logLineProcParam, const SYSTEMTIME* time) {
    uint16_t hour = time->wHour;
    char ampm = hour < 12 ? 'A' : 'P';

    if (hour > 12) {
        hour -= 12;
    } else if (!hour) {
        hour = 12;
    }

    logLineProc(logLineProcParam, "%-10s%3s %2d, %4d %2d:%02d:%02d.%03d %cM", "Time:", s_monthNames[time->wMonth - 1], time->wDay, time->wYear, hour, time->wMinute, time->wSecond, time->wMilliseconds, ampm);
}

static void sLogUserName(void (*logLineProc)(void*, const char*, ...), void* logLineProcParam) {
    char userName[MAX_PATH];
    DWORD size = 257;

    if (!GetUserNameA(userName, &size)) {
        strcpy(userName, "<unknown>");
    }

    logLineProc(logLineProcParam, "%-10s%s", "User:", userName);
}

static void sLogComputerName(void (*logLineProc)(void*, const char*, ...), void* logLineProcParam) {
    char computerName[16];
    DWORD size = sizeof(computerName);

    if (!GetComputerNameA(computerName, &size)) {
        strcpy(computerName, "<unknown>");
    }

    logLineProc(logLineProcParam, "%-10s%s", "Computer:", computerName);
}

static void sLogMemory(uint32_t logOptions, void (*logLineProc)(void*, const char*, ...), void* logLineProcParam, uint8_t* instructionPointer, uint8_t* stackPointer) {
    sLogHeader(logLineProc, logLineProcParam, "Memory Dump");

    if (logOptions & LOG_OPTION_CODE) {
        logLineProc(logLineProcParam, "Code: %d bytes starting at (EIP = " LOG_PTR ")", 16, reinterpret_cast<uintptr_t>(instructionPointer));
        logLineProc(logLineProcParam, "");
        sLogMemoryHexDump(logLineProc, logLineProcParam, instructionPointer, 16, 0);
        logLineProc(logLineProcParam, "");
        logLineProc(logLineProcParam, "");
    }

    if (logOptions & LOG_OPTION_STACK) {
        logLineProc(logLineProcParam, "Stack: %d bytes starting at (ESP = " LOG_PTR ")", 1024, reinterpret_cast<uintptr_t>(stackPointer));
        logLineProc(logLineProcParam, "");
        sLogMemoryHexDump(logLineProc, logLineProcParam, stackPointer, 1024, 1);
        logLineProc(logLineProcParam, "");
        logLineProc(logLineProcParam, "");
    }
}

static int __cdecl sModuleCompareProc(const void* elem1, const void* elem2) {
    const LOADEDMODULE* module1 = static_cast<const LOADEDMODULE*>(elem1);
    const LOADEDMODULE* module2 = static_cast<const LOADEDMODULE*>(elem2);

    if (module1->base > module2->base) {
        return 1;
    }

    return module1->base < module2->base ? -1 : 0;
}

static const char* GetFileNameFromPath(const char* path, size_t maxchars) {
    if (!memchr(path, 0, maxchars)) {
        return "";
    }

    const char* leaf = SStrChrR(path, '/');
    const char* backslash = SStrChrR(path, '\\');

    if (!leaf || (backslash && leaf < backslash)) {
        leaf = backslash;
    }

    return leaf ? leaf + 1 : path;
}

static void sReadCodeViewInfo(MODULEDEBUGINFO* info, uint32_t size, uint32_t type, const uint8_t* data) {
    if (size < 4) {
        return;
    }

    const uint32_t* header = reinterpret_cast<const uint32_t*>(data);

    if (header[0] == CV_SIGNATURE_NB10) {
        if (size >= 0x14) {
            info->signature = header[2];
            SStrCopy(info->pdbName, GetFileNameFromPath(reinterpret_cast<const char*>(data + 0x10), 64), sizeof(info->pdbName));
            info->age = header[3];
            memset(&info->guid, 0, sizeof(info->guid));
        }
    } else if (header[0] == CV_SIGNATURE_RSDS && size >= 0x1C) {
        SStrCopy(info->pdbName, GetFileNameFromPath(reinterpret_cast<const char*>(data + 0x18), MAX_PATH), sizeof(info->pdbName));
        info->age = header[5];
        memcpy(&info->guid, data + 4, sizeof(info->guid));
    }
}

static void STORMAPI CmdMemOutput(void* hOutput, const MEMREPORTENTRY* entry) {
    MEMDUMP* dump = static_cast<MEMDUMP*>(hOutput);
    dump->logLineProc(dump->logLineProcParam, "%5d %5d %s(%d)", entry->unk_0010, entry->unk_0014, entry->unk_0024, entry->unk_0020 >> 1);
}

static void sShowOutOfMemory(void (*logLineProc)(void*, const char*, ...), void* logLineProcParam) {
    if (!g_memFullError) {
        return;
    }

    MEMDUMP dump;
    dump.logLineProc = logLineProc;
    dump.logLineProcParam = logLineProcParam;
    SMemGenerateReport(SMEM_REPORT_BY_CALLER, CmdMemOutput, &dump);
    sLogSeparatorLine(logLineProc, logLineProcParam, '-', 1);
}

void SMemGenerateReport(SMEMREPORTTYPE type, void (STORMAPI* callback)(void*, const MEMREPORTENTRY*), void* context) {
    StormCallService(STORM_SERVICE_GENERATEREPORT, type, callback, context);
}

/// What the compiler gives the functions that have something to do for a C++ exception. It takes no fault.
extern "C" EXCEPTION_ROUTINE __gxx_personality_seh0;

struct CALLS {
    DWORD64 addresses[64];
    uint32_t count;
    /// How many of them come before the first one with a handler that may take a fault, as that of a __try; all when none has one.
    uint32_t beforeHandler;
};

// Goes up the calls by the tables the compiler leaves for each function. In a function of its own: clang's __try only
// catches faults raised in calls, and a damaged stack faults here.
static __declspec(noinline) void sReadCalls(CONTEXT context, CALLS& calls) {
    // The first address is 0 after a call through a null pointer: who called is on the stack.
    while (calls.count < std::size(calls.addresses) && (context.Rip || !calls.count)) {
        calls.addresses[calls.count++] = context.Rip;
        PEXCEPTION_ROUTINE handler = nullptr;
        DWORD64 imageBase = 0;
        PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &imageBase, nullptr);

        if (function) {
            void* handlerData = nullptr;
            DWORD64 establisher = 0;
            handler = RtlVirtualUnwind(UNW_FLAG_EHANDLER, imageBase, context.Rip, function, &context, &handlerData, &establisher, nullptr);
        } else {
            memcpy(&context.Rip, reinterpret_cast<const void*>(context.Rsp), sizeof(context.Rip));
            context.Rsp += sizeof(context.Rip);
        }

        if (calls.beforeHandler + 1 == calls.count && (!handler || handler == __gxx_personality_seh0)) {
            calls.beforeHandler++;
        }
    }
}

bool AreCallsBroken(const CONTEXT& context) {
    CALLS calls = {};
    bool isRead = true;

    __try {
        sReadCalls(context, calls);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        isRead = false;
    }

    // The first address may be the fault itself, a call to a wrong place: its caller is still known. The system goes the same way:
    // a handler it comes to before the break takes the fault, or lets it go on.
    for (uint32_t i = 1; i < calls.count && i <= calls.beforeHandler; i++) {
        MEMORY_BASIC_INFORMATION memory;
        const DWORD code = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

        if (!VirtualQuery(reinterpret_cast<const void*>(calls.addresses[i]), &memory, sizeof(memory)) || memory.State != MEM_COMMIT || !(memory.Protect & code)) {
            return true;
        }
    }

    return !isRead && calls.beforeHandler + 1 >= calls.count;
}

void SetCallNotes(const CALL_NOTES& notes) {
    s_callNotes = notes;
}

static __declspec(noinline) void sLogNoteAt(void (*logLineProc)(void*, const char*, ...), void* logLineProcParam, const void* address) {
    char text[256];

    if (s_callNotes.at && s_callNotes.at(address, text, sizeof(text))) {
        logLineProc(logLineProcParam, "    %s", text);
    }
}

static __declspec(noinline) void sLogNotes(void (*logLineProc)(void*, const char*, ...), void* logLineProcParam) {
    char text[256];

    for (size_t i = 0; s_callNotes.line && s_callNotes.line(i, text, sizeof(text)); i++) {
        logLineProc(logLineProcParam, "%s", text);
    }
}

/// The calls that led here, the last one first, each with the module it is in: the program or an extension. The dump has the other threads.
static void sLogCalls(void (*logLineProc)(void*, const char*, ...), void* logLineProcParam, const CONTEXT& context, uint32_t callsToSkip) {
    sLogHeader(logLineProc, logLineProcParam, "Calls");

    CALLS calls = {};

    __try {
        sReadCalls(context, calls);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }

    for (uint32_t i = callsToSkip; i < calls.count; i++) {
        HMODULE module = nullptr;
        char path[MAX_PATH] = "";

        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(calls.addresses[i]), &module)) {
            GetModuleFileNameA(module, path, sizeof(path));
            logLineProc(logLineProcParam, "#%02u %s+0x%llX", i - callsToSkip, sGetPathLeaf(path), calls.addresses[i] - reinterpret_cast<DWORD64>(module));
        } else {
            logLineProc(logLineProcParam, "#%02u " LOG_PTR, i - callsToSkip, calls.addresses[i]);
        }

        __try {
            sLogNoteAt(logLineProc, logLineProcParam, std::bit_cast<const void*>(calls.addresses[i]));
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

    __try {
        sLogNotes(logLineProc, logLineProcParam);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }

    logLineProc(logLineProcParam, "");
}

static void sLogX86ContextRegisters(void (*logLineProc)(void*, const char*, ...), void* logLineProcParam, const CONTEXT* context) {
    sLogHeader(logLineProc, logLineProcParam, "x64 Registers");
    logLineProc(logLineProcParam, "RAX=%016llX  RBX=%016llX  RCX=%016llX  RDX=%016llX", context->Rax, context->Rbx, context->Rcx, context->Rdx);
    logLineProc(logLineProcParam, "RSI=%016llX  RDI=%016llX  RBP=%016llX  RSP=%016llX", context->Rsi, context->Rdi, context->Rbp, context->Rsp);
    logLineProc(logLineProcParam, "R8 =%016llX  R9 =%016llX  R10=%016llX  R11=%016llX", context->R8, context->R9, context->R10, context->R11);
    logLineProc(logLineProcParam, "R12=%016llX  R13=%016llX  R14=%016llX  R15=%016llX", context->R12, context->R13, context->R14, context->R15);
    logLineProc(logLineProcParam, "RIP=%016llX  FLG=%08X", context->Rip, context->EFlags);
    logLineProc(logLineProcParam, "CS =%04X      DS =%04X      ES =%04X      SS =%04X      FS =%04X      GS =%04X", context->SegCs, context->SegDs, context->SegEs, context->SegSs, context->SegFs, context->SegGs);
    logLineProc(logLineProcParam, "");
}

void LoadMachineStateSymbols() {
    sgDbgHelpDll.Load();
}

void LogComputerInfoHeader(uint32_t logOptions, void (*logLineProc)(void*, const char*, ...), void* logLineProcParam, const char* headerTitleLine, const SYSTEMTIME* time) {
    if (InterlockedIncrement(&sgRecursionLevel) == 1) {
        if (!logOptions || (logOptions & LOG_OPTION_DEFAULT)) {
            logOptions |= LOG_OPTION_EXEFILE | LOG_OPTION_DATETIME | LOG_OPTION_COMPUTERNAME | LOG_OPTION_USERNAME;

            if (headerTitleLine && *headerTitleLine) {
                logOptions |= LOG_OPTION_TITLE;
            }
        }

        sLogSeparatorLine(logLineProc, logLineProcParam, '=', 1);

        if ((logOptions & LOG_OPTION_TITLE) && headerTitleLine && *headerTitleLine) {
            logLineProc(logLineProcParam, "%s", headerTitleLine);
            logLineProc(logLineProcParam, "");
        }

        if (logOptions & LOG_OPTION_EXEFILE) {
            sLogExeFile(logLineProc, logLineProcParam);
        }

        if (logOptions & LOG_OPTION_DATETIME) {
            SYSTEMTIME currentTime;

            if (!time) {
                GetLocalTime(&currentTime);
                time = &currentTime;
            }

            sLogDateTimeString(logLineProc, logLineProcParam, time);
        }

        if (logOptions & LOG_OPTION_USERNAME) {
            sLogUserName(logLineProc, logLineProcParam);
        }

        if (logOptions & LOG_OPTION_COMPUTERNAME) {
            sLogComputerName(logLineProc, logLineProcParam);
            logLineProc(logLineProcParam, "%-10s%s", "Processor:", Processor::Describe().c_str());
        }

        sLogSeparatorLine(logLineProc, logLineProcParam, '-', 1);
    }

    InterlockedDecrement(&sgRecursionLevel);
}

static DWORD WINAPI MiniDumpThreadProc(void* param) {
    MiniDumpParam* miniDumpParam = static_cast<MiniDumpParam*>(param);
    if (InterlockedCompareExchange(&miniDumpParam->state, DUMP_THREAD_STARTED, DUMP_THREAD_WAITED_FOR) != DUMP_THREAD_WAITED_FOR) {
        return 0;
    }

    if (!sgDbgHelpDll.Load()) {
        miniDumpParam->result = 0;
        return 0;
    }

    MINIDUMP_EXCEPTION_INFORMATION miniDumpExceptionInfo;
    miniDumpExceptionInfo.ThreadId = miniDumpParam->threadId;
    miniDumpExceptionInfo.ExceptionPointers = miniDumpParam->exceptionPointers;
    miniDumpExceptionInfo.ClientPointers = FALSE;

    MINIDUMP_USER_STREAM miniDumpUserStreamArray[16];
    uint32_t count = 0;

    for (uint32_t i = 0; i < miniDumpParam->userStringCount; ++i) {
        const char* string = miniDumpParam->userStrings[i];

        if (string && count < 16) {
            miniDumpUserStreamArray[count].Type = count + 0x1000;
            miniDumpUserStreamArray[count].BufferSize = static_cast<ULONG>(strlen(string) + 1);
            miniDumpUserStreamArray[count].Buffer = const_cast<char*>(string);
            ++count;
        }
    }

    MINIDUMP_USER_STREAM_INFORMATION miniDumpUserStreamInfo;
    miniDumpUserStreamInfo.UserStreamCount = count;
    miniDumpUserStreamInfo.UserStreamArray = miniDumpUserStreamArray;
    miniDumpParam->result = sgDbgHelpDll.MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), miniDumpParam->logfile, MiniDumpWithIndirectlyReferencedMemory, miniDumpParam->exceptionPointers ? &miniDumpExceptionInfo : nullptr, &miniDumpUserStreamInfo, nullptr);

    return 0;
}

/// How long the report waits for the thread that writes the dump to start, and then to end.
static constexpr DWORD LONGEST_DUMP_START_MS = 5000;
static constexpr DWORD LONGEST_DUMP_MS = 60000;

int32_t LogMiniDump(void* logfile, EXCEPTION_POINTERS* exceptionpointers, uint32_t count, const char** strings) {
    int32_t result = 0;
    DWORD threadId = 0;

    if (InterlockedIncrement(&sgRecursionLevel) == 1) {
        // Not on the stack: the thread may be left behind.
        static MiniDumpParam miniDumpParam;
        miniDumpParam.result = 0;
        miniDumpParam.state = DUMP_THREAD_WAITED_FOR;
        miniDumpParam.logfile = logfile;
        miniDumpParam.threadId = GetCurrentThreadId();
        miniDumpParam.userStringCount = count;
        miniDumpParam.userStrings = strings;
        miniDumpParam.exceptionPointers = exceptionpointers;

        if (!GetModuleHandleA("psapi.dll")) {
            LoadLibraryA("psapi.dll");
        }

        HANDLE thread = CreateThread(nullptr, 0, MiniDumpThreadProc, &miniDumpParam, 0, &threadId);

        if (thread) {
            // It never starts in a program that is ending, or whose failing thread is loading a library.
            if (WaitForSingleObject(thread, LONGEST_DUMP_START_MS) == WAIT_TIMEOUT && InterlockedCompareExchange(&miniDumpParam.state, DUMP_THREAD_ABANDONED, DUMP_THREAD_WAITED_FOR) == DUMP_THREAD_STARTED) {
                WaitForSingleObject(thread, LONGEST_DUMP_MS);
            }

            CloseHandle(thread);
            result = miniDumpParam.result;
        }
    }

    InterlockedDecrement(&sgRecursionLevel);

    return result;
}

int32_t LogMiniDumpIsAvailable() {
    return sgDbgHelpDll.Load();
}

template <class T>
static void sReadDebugDirectory(const T* ntHeaders, MODULEDEBUGINFO* info, const uint8_t* base) {
    info->timeDateStamp = ntHeaders->FileHeader.TimeDateStamp;

    if (ntHeaders->OptionalHeader.NumberOfRvaAndSizes < IMAGE_DIRECTORY_ENTRY_DEBUG + 1) {
        return;
    }

    const IMAGE_DATA_DIRECTORY* directory = &ntHeaders->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];

    if (!directory->VirtualAddress || directory->Size < sizeof(IMAGE_DEBUG_DIRECTORY)) {
        return;
    }

    const IMAGE_DEBUG_DIRECTORY* debugDirectory = reinterpret_cast<const IMAGE_DEBUG_DIRECTORY*>(base + directory->VirtualAddress);
    uint32_t count = directory->Size / sizeof(IMAGE_DEBUG_DIRECTORY);

    for (uint32_t i = 0; i < count; ++i, ++debugDirectory) {
        if (debugDirectory->Type == IMAGE_DEBUG_TYPE_CODEVIEW) {
            sReadCodeViewInfo(info, debugDirectory->SizeOfData, IMAGE_DEBUG_TYPE_CODEVIEW, base + debugDirectory->AddressOfRawData);
            return;
        }
    }
}

static __declspec(noinline) void sReadModuleDebugInfo(MODULEDEBUGINFO* info, const uint8_t* base) {
    memset(info, 0, sizeof(*info));

    const IMAGE_DOS_HEADER* dosHeader = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);

    if (dosHeader->e_magic != IMAGE_DOS_SIGNATURE) {
        return;
    }

    if (dosHeader->e_res2[8] == 0xB74F && dosHeader->e_res2[9] == 0x2D98) {
        info->checksum = dosHeader->e_res2[6] + (dosHeader->e_res2[7] << 16);

        if (info->checksum) {
            info->checksum *= 0xFDCA75BB;
        }
    }

    const IMAGE_NT_HEADERS32* ntHeaders = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dosHeader->e_lfanew);

    if (ntHeaders->Signature != IMAGE_NT_SIGNATURE) {
        return;
    }

    switch (ntHeaders->OptionalHeader.Magic) {
        case IMAGE_NT_OPTIONAL_HDR32_MAGIC:
            sReadDebugDirectory(ntHeaders, info, base);
            break;
        case IMAGE_NT_OPTIONAL_HDR64_MAGIC:
            sReadDebugDirectory(reinterpret_cast<const IMAGE_NT_HEADERS64*>(ntHeaders), info, base);
            break;
    }
}

static void sLogModuleLine(void (*logLineProc)(void*, const char*, ...), void* logLineProcParam, void* base, const char* name, uint32_t size) {
    MODULEDEBUGINFO info;

    __try {
        sReadModuleDebugInfo(&info, static_cast<const uint8_t*>(base));
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION || GetExceptionCode() == EXCEPTION_IN_PAGE_ERROR ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        memset(&info, 0, sizeof(info));
    }

    char checksum[10];

    if (info.checksum) {
        sprintf_s(checksum, " %08lX", info.checksum);
    } else {
        checksum[0] = 0;
    }

    logLineProc(logLineProcParam, "DBG-MODULE<%08llX %08lX \"%s\" \"%s\" %lu {%08lx-%04hx-%04hx-%02x%02x%02x%02x%02x%02x%02x%02x} %lu %lu%s>", static_cast<uint64_t>(reinterpret_cast<uintptr_t>(base)), size, name, info.pdbName, info.signature, info.guid.Data1, info.guid.Data2, info.guid.Data3, info.guid.Data4[0], info.guid.Data4[1], info.guid.Data4[2], info.guid.Data4[3], info.guid.Data4[4], info.guid.Data4[5], info.guid.Data4[6], info.guid.Data4[7], info.age, info.timeDateStamp, checksum);
}

// A fault is only caught in a function called from the __try block, not in the block itself.
static __declspec(noinline) void sReadLoaderModules(LOADEDMODULE* modules, size_t& numModules) {
    LIST_ENTRY* head = &NtCurrentTeb()->ProcessEnvironmentBlock->Ldr->InMemoryOrderModuleList;

    for (LIST_ENTRY* link = head->Flink; link != head && numModules != 256; link = link->Flink) {
        LDR_DATA_TABLE_ENTRY* ldrEntry = CONTAINING_RECORD(link, LDR_DATA_TABLE_ENTRY, InMemoryOrderLinks);
        LOADEDMODULE* module = &modules[numModules];
        module->base = ldrEntry->DllBase;
        module->size = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(ldrEntry->Reserved3[1]));

        uint32_t length;

        if (SUniConvertUTF16to8(module->name, 255, reinterpret_cast<const uint16_t*>(ldrEntry->FullDllName.Buffer), ldrEntry->FullDllName.Length, &length, nullptr) > 0) {
            length = 0;
        }

        module->name[length] = 0;

        char* leaf = SStrChrR(module->name, '/');
        char* backslash = SStrChrR(module->name, '\\');

        if (backslash && (!leaf || leaf < backslash)) {
            leaf = backslash;
        }

        if (leaf) {
            ++leaf;
        }

        memmove(module->name, leaf, module->name + length - leaf + 1);
        ++numModules;
    }
}

static void sLogLoadedModules(void (*logLineProc)(void*, const char*, ...), void* logLineProcParam) {
    LOADEDMODULE modules[256];

    logLineProc(logLineProcParam, "");
    sLogHeader(logLineProc, logLineProcParam, "Loaded Modules");

    size_t numModules = 0;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, 0);

    if (snapshot != INVALID_HANDLE_VALUE) {
        MODULEENTRY32 entry;
        entry.dwSize = sizeof(entry);

        if (Module32First(snapshot, &entry)) {
            do {
                if (numModules == 256) {
                    break;
                }

                LOADEDMODULE* module = &modules[numModules];
                module->base = entry.modBaseAddr;
                module->size = entry.modBaseSize;
                SStrCopy(module->name, entry.szModule, sizeof(module->name));
                ++numModules;
                entry.dwSize = sizeof(entry);
            } while (Module32Next(snapshot, &entry));
        }

        CloseHandle(snapshot);
    } else if (GetModuleHandleW(L"ntdll.dll")) {
        __try {
            sReadLoaderModules(modules, numModules);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

    qsort(modules, numModules, sizeof(LOADEDMODULE), sModuleCompareProc);

    for (size_t i = 0; i < numModules; ++i) {
        sLogModuleLine(logLineProc, logLineProcParam, modules[i].base, modules[i].name, modules[i].size);
    }

    if (!numModules) {
        logLineProc(logLineProcParam, "****  CreateToolhelp32Snapshot couldn't enumerate modules, error: %d", GetLastError());
    }
}

void LogMachineState(uint32_t logOptions, void (*logLineProc)(void*, const char*, ...), void* logLineProcParam, uint32_t stackFramesToSkip, CONTEXT* context) {
    if (InterlockedIncrement(&sgRecursionLevel) == 1) {
        if (!logOptions || (logOptions & LOG_OPTION_DEFAULT)) {
            logOptions |= LOG_OPTION_CALLS | LOG_OPTION_STACK | LOG_OPTION_MODULES;

            if (context) {
                logOptions |= LOG_OPTION_REGISTERS | LOG_OPTION_CODE;
            }
        }

        CONTEXT here;

        if (context) {
            here = *context;
            stackFramesToSkip = 0;
        } else {
            RtlCaptureContext(&here);
            logOptions &= ~static_cast<uint32_t>(LOG_OPTION_REGISTERS | LOG_OPTION_CODE);
            stackFramesToSkip = stackFramesToSkip + 1;
        }

        sLogSeparatorLine(logLineProc, logLineProcParam, '-', 1);

        if ((logOptions & LOG_OPTION_REGISTERS) && context) {
            sLogX86ContextRegisters(logLineProc, logLineProcParam, context);
        }

        if (logOptions & LOG_OPTION_CALLS) {
            sLogCalls(logLineProc, logLineProcParam, here, stackFramesToSkip);
        }

        if (logOptions & LOG_OPTION_MODULES) {
            sLogLoadedModules(logLineProc, logLineProcParam);
        }

        if (logOptions & (LOG_OPTION_CODE | LOG_OPTION_STACK)) {
            sLogMemory(logOptions, logLineProc, logLineProcParam, reinterpret_cast<uint8_t*>(here.Rip), reinterpret_cast<uint8_t*>(here.Rsp));
        }

        sLogSeparatorLine(logLineProc, logLineProcParam, '-', 1);
        sShowOutOfMemory(logLineProc, logLineProcParam);
    }

    InterlockedDecrement(&sgRecursionLevel);
}
