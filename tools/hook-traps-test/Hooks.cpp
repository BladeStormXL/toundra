#include "Hooks.h"
#include <windows.h>
#include <dbghelp.h>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "Marked.h"

// The addresses come from the debug information: a function whose address the program takes would be spared by the optimiser.

static int s_seen[20];
static int s_missed;

int Seen(int trap) {
    return s_seen[trap];
}

int Missed() {
    return s_missed;
}

void Check(const char* trap, bool isSeen) {
    s_missed += !isSeen;
    printf("%-4s %s\n", isSeen ? "ok" : "FAIL", trap);
}

template <class F> static F Put(const char* name, F mine) {
    alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 256] = {};
    SYMBOL_INFO* const symbol = static_cast<SYMBOL_INFO*>(static_cast<void*>(buffer));
    symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol->MaxNameLen = 255;
    uint8_t* const entry = SymFromName(GetCurrentProcess(), name, symbol) ? std::bit_cast<uint8_t*>(symbol->Address) : nullptr;

    if (!entry || entry[0] != 0x66 || entry[1] != 0x90) {
        printf("FAIL %s: %s\n", name, entry ? "no place" : "not in the program");
        s_missed++;
        return mine;
    }

    // As game/extensions/HooksTable.cpp writes it.
    DWORD before = 0;
    VirtualProtect(entry - 16, 18, PAGE_EXECUTE_READWRITE, &before);
    memcpy(entry - 16, &mine, 8);
    memcpy(entry - 8, "\xFF\x25\xF2\xFF\xFF\xFF", 6);
    memcpy(entry, "\xEB\xF6", 2);
    VirtualProtect(entry - 16, 18, before, &before);
    return std::bit_cast<F>(entry + 2);
}

#define HOOK(trap, result, arguments) \
    static result(*s_next##trap) arguments; \
    static result Mine##trap arguments

HOOK(1, int, (int a)) {
    return s_next1(a) + 1000;
}

HOOK(2, int, (int a, int)) {
    return s_next2(a, 100);
}

HOOK(3, int, (int a, int unused)) {
    s_seen[3] += unused;
    return s_next3(a, unused);
}

HOOK(4, bool, ()) {
    s_next4();
    return false;
}

HOOK(5, int, (int a)) {
    s_seen[5]++;
    g_state = 77;
    return s_next5(a);
}

HOOK(7, int, (int, int)) {
    return 1;
}

HOOK(8, int, (int a)) {
    s_seen[8]++;
    return s_next8(a);
}

HOOK(9, int, (Square*, int)) {
    return 500;
}

static int s_other = 4242;

HOOK(10, int*, (int* p)) {
    s_next10(p);
    return &s_other;
}

HOOK(11, int, (int (*)(int), int)) {
    s_seen[11]++;
    return 1;
}

HOOK(12, int, (int a)) {
    return s_seen[12] = s_next12(a);
}

HOOK(13, int, (const Vec* v, const int* k)) {
    s_seen[13] += static_cast<int>(v->x * 99 + v->z) + *k;
    return 1000;
}

HOOK(14, Vec, (float a)) {
    Vec v = s_next14(a);
    v.y = 99.0f;
    return v;
}

HOOK(15, int, (int n)) {
    s_seen[15]++;
    return s_next15(n);
}

HOOK(16, void, (int)) {}

void HooksPut() {
    SymSetOptions(SYMOPT_UNDNAME);
    SymInitialize(GetCurrentProcess(), nullptr, TRUE);
    s_next1 = Put("Small", &Mine1);
    s_next2 = Put("AlwaysSeven", &Mine2);
    s_next3 = Put("Ignores", &Mine3);
    s_next4 = Put("AlwaysTrue", &Mine4);
    s_next5 = Put("OnlyReads", &Mine5);
    s_next7 = Put("TwinA", &Mine7);
    s_next8 = Put("Tail", &Mine8);
    s_next9 = Put("Square::Sides", &Mine9);
    s_next10 = Put("GivesItsArgument", &Mine10);
    s_next11 = Put("Special", &Mine11);
    s_next12 = Put("Dropped", &Mine12);
    s_next13 = Put("LoadsBoth", &Mine13);
    s_next14 = Put("ByValue", &Mine14);
    s_next15 = Put("Walk", &Mine15);
    s_next16 = Put("Ends", &Mine16);
}
