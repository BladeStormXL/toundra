#include "engine/console/OldClientFile.h"

#include <algorithm>
#include <string>
#include <vector>
#include "engine/console/ConsoleVar.h"
#include "engine/console/Types.h"
#include "engine/storm/storm.h"

// See OldClientFile.h.

namespace {

/// What GraphicsQuality.cpp sets and the old client has too.
constexpr const char* SHARED[] = {
    "farclip",
    "environmentDetail",
    "groundEffectDist",
    "groundEffectDensity",
    "extShadowQuality",
    "mapShadows",
    "particleDensity",
    "weatherDensity",
    "projectedTextures",
    "baseMip",
    "shadowLevel",
    "componentTextureLevel",
    "MaxLights",
    "specular",
    "textureFilteringMode",
};

constexpr const char* OWN_END = "64";

struct Line {
    std::string name;
    std::string value;
};

std::vector<Line> s_oldLines;
bool s_isRead = false;

} // namespace

void OldClientFile::Read() {
    s_isRead = true;
    s_oldLines.clear();

    for (const char* const name : SHARED) {
        if (CVar* const old = CVar::Lookup(name)) {
            const char* const value = old->m_stringValue.m_str;
            s_oldLines.push_back({ old->m_key.m_str, value ? value : "" });
            CVar::Forget(old);
        }

        if (CVar* const own = CVar::Lookup((std::string(name) + OWN_END).c_str())) {
            const std::string value = own->m_stringValue.m_str ? own->m_stringValue.m_str : "";
            CVar::Forget(own);
            // As a line with the usual name would.
            CVar::Register(name, "", CVAR_FLAGS::CVAR_NONE, value.c_str(), nullptr, CATEGORY_DEFAULT, true, nullptr, false);
        }
    }
}

const char* OldClientFile::NameOf(const char* setting) {
    static std::string s_name;

    if (!s_isRead || std::ranges::none_of(SHARED, [setting](const char* name) { return !SStrCmpI(name, setting, STORM_MAX_STR); })) {
        return setting;
    }

    s_name = std::string(setting) + OWN_END;
    return s_name.c_str();
}

bool OldClientFile::IsOwnName(const char* setting) {
    return s_isRead && std::ranges::any_of(SHARED, [setting](const char* name) { return !SStrCmpI((std::string(name) + OWN_END).c_str(), setting, STORM_MAX_STR); });
}

bool OldClientFile::WriteOldLines(int (*callback)(const char* name, const char* value, void* arg), void* arg) {
    return std::ranges::all_of(s_oldLines, [&](const Line& line) { return callback(line.name.c_str(), line.value.c_str(), arg) != 0; });
}
