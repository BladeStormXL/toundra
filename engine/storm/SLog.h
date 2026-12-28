#pragma once

#include <cstdint>
#include <windows.h>
#include "engine/storm/storm.h"

struct HLOCKEDLOG__ {
    int32_t unused;
};

using HLOCKEDLOG = HLOCKEDLOG__*;

struct _LOG {
    HSLOG log;
    _LOG* next;
    char filename[MAX_PATH];
    void* file;
    uint32_t flags;
    uint32_t bufferused;
    uint32_t pendpoint;
    int32_t indent;
    int32_t timeStamp;
    /// In memory: the end of the first lines, which stay; the lines after them make room for new ones.
    uint32_t first;
    char buffer[65536];
};
