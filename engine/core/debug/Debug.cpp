#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "engine/core/debug/Debug.h"
#include "engine/core/text/Path.h"
#include "engine/core/text/String.h"
#include "engine/core/system/Using.h"

static System_Debug::UsingDebug s_usingDebug;

Toundra::Debug::AssertCallback System_Debug::s_AssertCallback = Toundra::Debug::DefaultCallback;

char System_Debug::s_CanonBuffer[1024];

char* System_Debug::s_CanonHead = System_Debug::s_CanonBuffer;

char* System_Debug::s_CanonTail = System_Debug::s_CanonBuffer;

void Toundra::Debug::SetAssertHandler(AssertCallback handler) {
    System_Debug::s_AssertCallback = handler;
}

char* Toundra::Debug::CanonicalStr(const char* src, char* dst, uint32_t maxchars) {
    char buffer[512];
    Toundra::String::MakeUnivPath(src, buffer, sizeof(buffer));
    Toundra::String::Copy(dst, buffer, maxchars);

    for (const char* prefix = System_Debug::s_CanonHead; prefix < System_Debug::s_CanonTail;) {
        const char* current = prefix;
        uint32_t length = prefix ? static_cast<uint32_t>(strlen(prefix)) : 0;
        prefix += length + 1;

        if (current && !_strnicmp(buffer, current, length)) {
            Toundra::String::Copy(dst, buffer + length, maxchars);
            break;
        }
    }

    return dst;
}

void Toundra::Debug::StderrOutput(const char* text) {
    if (text) {
        fputs(text, stderr);
    }
}

void Toundra::Debug::Printf(void (*output)(const char*), const char* format, ...) {
    char buffer[4096];

    if (format) {
        va_list args;
        va_start(args, format);
        vsnoprintf(buffer, sizeof(buffer), format, args);
        va_end(args);
        buffer[sizeof(buffer) - 1] = '\0';
    } else {
        buffer[0] = '\0';
    }

    output(buffer);
}

System_Debug::UsingDebug::UsingDebug() : Toundra::Using::Use("Toundra::Debug") {
    System_Using::Intern(this->m_name)->shutdownproc = System_Debug::ShutdownProc;
    Toundra::Using::DependsOn("Toundra::Debug", "Toundra::Memory");
}
