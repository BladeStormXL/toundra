#pragma once

#include <cstdint>
#include "engine/core/system/Using.h"

namespace Toundra {
namespace Debug {

using AssertCallback = void (*)(const char* expression, const char* message, const char* fileName, uint32_t lineNumber);

void Breakpoint();
char* CanonicalStr(const char* src, char* dst, uint32_t maxchars);
void DefaultCallback(const char* expression, const char* message, const char* fileName, uint32_t lineNumber);
void Printf(void (*output)(const char*), const char* format, ...);
void SetAssertHandler(AssertCallback handler);
void StderrOutput(const char* text);

}
}

namespace System_Debug {

class UsingDebug : public Toundra::Using::Use {
    public:
    UsingDebug();
};

extern Toundra::Debug::AssertCallback s_AssertCallback;
extern char s_CanonBuffer[1024];
extern char* s_CanonHead;
extern char* s_CanonTail;

void ShutdownProc();

}
