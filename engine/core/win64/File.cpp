#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <windows.h>
#include "engine/core/streaming/Streaming.h"
#include "engine/core/debug/ErrorStack.h"
#include "engine/core/files/File.h"
#include "engine/core/memory/MemoryStorm.h"
#include "engine/core/text/Path.h"
#include "engine/core/text/String.h"
#include "engine/core/system/Time.h"
#include "engine/core/threads/ThreadLocalStorage.h"

void System_File::Stacked::Throttle(int64_t bytes, int64_t elapsed) {
    if (s_throttleDelay > 0) {
        Sleep(s_throttleDelay);
    }

    s_throttleDebt += static_cast<int64_t>(static_cast<double>(bytes) / static_cast<double>(s_throttleRate) * 1000000000.0f) - elapsed;

    if (s_throttleDebt < -1000000000) {
        s_throttleDebt = -1000000000;
        return;
    }

    if (s_throttleDebt > 10000000) {
        int32_t milliseconds = static_cast<int32_t>(s_throttleDebt / 1000000);
        s_throttleDebt -= milliseconds * 1000000;
        Sleep(milliseconds);
    }
}
