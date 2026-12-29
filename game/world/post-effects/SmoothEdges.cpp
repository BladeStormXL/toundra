#include "game/world/post-effects/SmoothEdges.h"

#include "engine/console/ConsoleVar.h"
#include "engine/console/Types.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/EdgeSmoothingRenderer.h"

namespace {

CVar* s_mode;
CVar* s_quality;
CVar* s_extraSharpness;
CVar* s_halfFloat;

CVar* Add(const char* name, const char* help, const char* value, const CVarLimits& limits) {
    return CVar::Register(name, help, CVAR_FLAGS::CVAR_ARCHIVE, value, nullptr, CATEGORY_GRAPHICS, false, nullptr, false, limits);
}

} // namespace

void SmoothEdges::Register() {
    s_mode = Add("ffxAntiAliasingMode", "Smooths the edges of the world with the programs of the newer client: 0 off, 4 on (CMAA2). The other values smooth nothing. It takes a picture without multisampling", "4", CVarLimits::Whole(0, 4));
    s_quality = Add("CMAA2Quality", "How faint an edge ffxAntiAliasingMode 4 still smooths (0-3), 3 for the faintest", "3", CVarLimits::Whole(0, 3));
    s_extraSharpness = Add("CMAA2ExtraSharpness", "ffxAntiAliasingMode 4 leaves thin shapes more of their corners (0-1)", "0", CVarLimits::Switch());
    s_halfFloat = Add("CMAA2HalfFloat", "ffxAntiAliasingMode 4 counts with 16 bits where the card gains from it (0-1)", "0", CVarLimits::Switch());
}

void SmoothEdges::Draw() {
    EdgeSmoothingRenderer* const renderer = g_theGxDevicePtr ? g_theGxDevicePtr->EdgeSmoothing() : nullptr;

    if (!renderer || !s_mode) {
        return;
    }

    ModernPrograms::SmoothingSettings settings;
    settings.ffxAntiAliasingMode = static_cast<uint32_t>(s_mode->m_intValue);
    settings.cmaa2Quality = static_cast<uint32_t>(s_quality->m_intValue);
    settings.cmaa2ExtraSharpness = s_extraSharpness->m_intValue != 0;
    settings.cmaa2HalfFloat = s_halfFloat->m_intValue != 0;
    renderer->Smooth(settings);
}
