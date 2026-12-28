#pragma once

#include <cstdint>
#include <windows.h>

#define LOG_OPTION_DEFAULT 0x1
#define LOG_OPTION_TITLE 0x2
#define LOG_OPTION_EXEFILE 0x4
#define LOG_OPTION_DATETIME 0x8
#define LOG_OPTION_COMPUTERNAME 0x10
#define LOG_OPTION_USERNAME 0x20
#define LOG_OPTION_REGISTERS 0x10000
#define LOG_OPTION_CALLS 0x20000
#define LOG_OPTION_CODE 0x100000
#define LOG_OPTION_STACK 0x200000
#define LOG_OPTION_MODULES 0x400000

/// What the program adds to the calls of a report. Each writes a text of one line, or answers false when it has none. They run in a
/// program that fails: no lock, no allocation.
struct CALL_NOTES {
    /// About the code at this address.
    bool (*at)(const void* address, char* out, size_t size);
    /// About the program as it is now, from 0 on.
    bool (*line)(size_t which, char* out, size_t size);
};

void SetCallNotes(const CALL_NOTES& notes);
/// Whether the calls that led here cannot be followed back to the start of the thread: they lead to memory that holds no code, and
/// none of those before may take the fault for itself.
bool AreCallsBroken(const CONTEXT& context);
void LoadMachineStateSymbols();
void LogComputerInfoHeader(uint32_t flags, void (*callback)(void*, const char*, ...), void* param, const char* title, const SYSTEMTIME* time);
void LogMachineState(uint32_t flags, void (*callback)(void*, const char*, ...), void* param, uint32_t framestoskip, CONTEXT* context);
int32_t LogMiniDump(void* logfile, EXCEPTION_POINTERS* exceptionpointers, uint32_t count, const char** strings);
int32_t LogMiniDumpIsAvailable();
