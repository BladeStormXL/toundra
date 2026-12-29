#include "game/ui/framework/Screen.h"
#include <cstdint>
#include <cstdio>
#include "engine/console/ConsoleVar.h"

float Screen::GetAspectRatio() {
    CVar* resolution = CVar::Lookup("gxResolution");
    int32_t width = 4;
    int32_t height = 3;
    char separator;

    if (resolution) {
        sscanf(resolution->m_stringValue.m_str, "%d%c%d", &width, &separator, &height);
    }

    return static_cast<float>(width) / height;
}
