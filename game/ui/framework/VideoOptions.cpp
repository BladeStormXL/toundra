#include "game/ui/framework/VideoOptions.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <malloc.h>
#include <vector>
#include "engine/base/Types.h"
#include "engine/console/ConsoleVar.h"
#include "engine/ui/script/FrameScript.h"
#include "engine/ui/script/FrameScript_Object.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/gpu-resources/Types.h"
#include "engine/graphics/device/CGxFormat.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/device/Types.h"
#include "engine/platform/System.h"
#include "engine/storm/stpl.h"
#include "engine/storm/storm.h"
#include "engine/math/C2iVector.h"
#include "engine/math/C3iVector.h"
#include "third-party/lua-5.1/src/lauxlib.h"
#include "third-party/lua-5.1/src/lua.h"
#include "engine/base/Coordinate.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/graphics/device/Screens.h"
#include "game/app/console/ConsoleDevice.h"
#include "game/app/console/HardwareChoice.h"

int32_t Script_SetScreenResolution(lua_State* L);
int32_t Script_SetupFullscreenScale(lua_State* L);
int32_t Script_SetMultisampleFormat(lua_State* L);

static const int32_t s_formatBits[CGxFormat::Formats_Last] = { 16, 24, 24, 30, 16, 24, 24, 32 };

static std::vector<C2iVector> s_resolutions;

/// The screen s_resolutions was read from.
static uint32_t s_resolutionsMonitor;

static TSGrowableArray<C3iVector> s_multisampleFormats;

static int CompareRefreshRates(const void* a, const void* b) {
    int32_t left = *static_cast<const int32_t*>(a);
    int32_t right = *static_cast<const int32_t*>(b);

    if (left < right) {
        return -1;
    }

    return right < left;
}

static int32_t Script_GetGamma(lua_State* L) {
    CVar* gamma = CVar::Lookup("gamma");
    lua_pushnumber(L, 1.0 - gamma->m_floatValue);
    return 1;
}

static int32_t Script_SetGamma(lua_State* L) {
    if (!lua_isnumber(L, 1)) {
        luaL_error(L, "Usage: SetGamma(value)");
        return 0;
    }

    CVar* gamma = CVar::Lookup("gamma");
    char value[16];
    SStrPrintf(value, sizeof(value), "%f", 1.0 - lua_tonumber(L, 1));
    gamma->Set(value, true, false, false, true);
    return 0;
}

static int32_t Script_GetTerrainMip(lua_State* L) {
    CVar* shadowLevel = CVar::Lookup("shadowLevel");
    lua_pushnumber(L, 1.0 - shadowLevel->OwnNumber());
    return 1;
}

static int32_t Script_SetTerrainMip(lua_State* L) {
    if (!lua_isnumber(L, 1)) {
        luaL_error(L, "Usage: SetTerrainMip(value)");
        return 0;
    }

    int32_t value = static_cast<int32_t>(lua_tonumber(L, 1));

    char buffer[16];
    SStrPrintf(buffer, sizeof(buffer), "%d", 1 - value);
    CVar::Lookup("shadowLevel")->Set(buffer, true, false, false, true);

    return 0;
}

static int32_t Script_IsPlayerResolutionAvailable(lua_State* L) {
    if (OsGetNumberOfProcessors() <= 1) {
        lua_pushnil(L);
    } else {
        lua_pushnumber(L, 1.0);
    }

    return 1;
}

static int32_t Script_GetVideoCaps(lua_State* L) {
    CGxCaps& caps = g_theGxDevicePtr->Caps();

    if (caps.m_texFilterAnisotropic) {
        lua_pushnumber(L, 1.0);
    } else {
        lua_pushnil(L);
    }

    if (caps.m_shaderTargets[GxSh_Pixel]) {
        lua_pushnumber(L, 1.0);
    } else {
        lua_pushnil(L);
    }

    if (caps.m_shaderTargets[GxSh_Vertex]) {
        lua_pushnumber(L, 1.0);
    } else {
        lua_pushnil(L);
    }

    if (caps.m_texFilterTrilinear) {
        lua_pushnumber(L, 1.0);
    } else {
        lua_pushnil(L);
    }

    lua_pushnumber(L, caps.m_buffering);

    if (caps.m_maxTexAnisotropy) {
        lua_pushnumber(L, caps.m_maxTexAnisotropy);
    } else {
        lua_pushnil(L);
    }

    if (caps.m_hwCursor) {
        lua_pushnumber(L, 1.0);
    } else {
        lua_pushnil(L);
    }

    return 7;
}

static int32_t Script_IsStereoVideoAvailable(lua_State* L) {
    lua_pushnil(L);
    return 1;
}

static void SetupFormats() {
    const uint32_t monitor = s_requestedFormat.monitor;

    if (s_resolutions.empty() || s_resolutionsMonitor != monitor) {
        s_resolutions = HardwareChoice::ShownSizes(FindResolutions(monitor));
        s_resolutionsMonitor = monitor;
    }
}

static void SetupMultisampleFormats() {
    if (s_multisampleFormats.Count()) {
        return;
    }

    int32_t colorBits = 0;
    const int32_t depthBits = s_formatBits[s_requestedFormat.depthFormat];

    CVar* var = CVar::Lookup("gxColorBits");

    if (var) {
        colorBits = var->m_intValue;
    }

    TSGrowableArray<CGxFormat> formats;
    CGxDevice::AdapterFormats(formats);

    for (uint32_t i = 0; i < formats.Count(); i++) {
        C3iVector format;
        format.x = s_formatBits[formats[i].colorFormat];
        format.y = s_formatBits[formats[i].depthFormat];
        format.z = formats[i].multisampleCount;

        if (format.x != colorBits || format.y != depthBits) {
            continue;
        }

        bool found = false;

        for (uint32_t j = 0; j < s_multisampleFormats.Count(); j++) {
            if (s_multisampleFormats[j].x == format.x && s_multisampleFormats[j].y == format.y && s_multisampleFormats[j].z == format.z) {
                found = true;
                break;
            }
        }

        if (!found) {
            s_multisampleFormats.New(format);
        }
    }
}

static int32_t Script_GetScreenResolutions(lua_State* L) {
    SetupFormats();
    lua_checkstack(L, static_cast<int>(s_resolutions.size()));

    for (uint32_t i = 0; i < s_resolutions.size(); i++) {
        char resolution[64];
        SStrPrintf(resolution, sizeof(resolution), "%dx%d", s_resolutions[i].x, s_resolutions[i].y);
        lua_pushstring(L, resolution);
    }

    return static_cast<uint32_t>(s_resolutions.size());
}

static int32_t Script_GetCurrentResolution(lua_State* L) {
    SetupFormats();

    CVar* gxResolution = CVar::Lookup("gxResolution");

    if (gxResolution && gxResolution->m_stringValue.m_str) {
        int32_t width = 0;
        int32_t height = 0;
        char separator;
        sscanf(gxResolution->m_stringValue.m_str, "%d%c%d", &width, &separator, &height);

        for (uint32_t i = 0; i < s_resolutions.size(); i++) {
            if (width == s_resolutions[i].x && height == s_resolutions[i].y) {
                lua_pushnumber(L, i + 1);
                return 1;
            }
        }
    }

    lua_pushnumber(L, 1.0);
    return 1;
}

static int32_t Script_GetRefreshRates(lua_State* L) {
    SetupFormats();

    uint32_t index = 0;

    if (lua_isnumber(L, 1)) {
        uint32_t count = static_cast<uint32_t>(s_resolutions.size());
        index = count < static_cast<uint32_t>(lua_tonumber(L, 1)) - 1 ? static_cast<uint32_t>(s_resolutions.size()) : static_cast<uint32_t>(lua_tonumber(L, 1)) - 1;
    }

    if (index >= s_resolutions.size()) {
        return 0;
    }

    TSGrowableArray<CGxMonitorMode> modes;
    GxAdapterMonitorModes(modes, s_requestedFormat.monitor);

    int32_t* rates = static_cast<int32_t*>(alloca(sizeof(int32_t) * modes.Count()));
    uint32_t numRates = 0;

    for (uint32_t i = 0; i < modes.Count(); i++) {
        if (s_resolutions[index].x == modes[i].size.x && s_resolutions[index].y == modes[i].size.y) {
            rates[numRates++] = modes[i].refreshRate;
        }
    }

    if (numRates) {
        qsort(rates, numRates, sizeof(int32_t), CompareRefreshRates);
    }

    int32_t results = 0;

    for (uint32_t i = 0; i < numRates; i++) {
        if (i && rates[i] == rates[i - 1]) {
            continue;
        }

        lua_pushnumber(L, rates[i]);
        results++;
    }

    return results;
}

static int32_t Script_GetMultisampleFormats(lua_State* L) {
    SetupMultisampleFormats();
    lua_checkstack(L, 3 * s_multisampleFormats.Count());

    for (uint32_t i = 0; i < s_multisampleFormats.Count(); i++) {
        lua_pushnumber(L, s_multisampleFormats[i].x);
        lua_pushnumber(L, s_multisampleFormats[i].y);
        lua_pushnumber(L, s_multisampleFormats[i].z);
    }

    return 3 * s_multisampleFormats.Count();
}

static int32_t Script_GetCurrentMultisampleFormat(lua_State* L) {
    SetupMultisampleFormats();

    int32_t colorBits = 0;
    const int32_t depthBits = s_formatBits[s_requestedFormat.depthFormat];
    int32_t multisample = 0;

    CVar* var = CVar::Lookup("gxColorBits");

    if (var) {
        colorBits = var->m_intValue;
    }

    var = CVar::Lookup("gxMultisample");

    if (var) {
        multisample = var->m_intValue;
    }

    for (uint32_t i = 0; i < s_multisampleFormats.Count(); i++) {
        if (colorBits == s_multisampleFormats[i].x && depthBits == s_multisampleFormats[i].y && multisample == s_multisampleFormats[i].z) {
            lua_pushnumber(L, i + 1);
            return 1;
        }
    }

    lua_pushnumber(L, 1.0);
    return 1;
}

static int32_t Script_SetupFullscreenScale(lua_State* L) {
    if (lua_type(L, 1) != LUA_TTABLE) {
        luaL_error(L, "Usage: SetupFullscreenScale(frame)");
        return 0;
    }

    lua_rawgeti(L, 1, 0);
    CSimpleFrame* frame = static_cast<CSimpleFrame*>(lua_touserdata(L, -1));
    lua_settop(L, -2);

    if (!frame) {
        luaL_error(L, "SetupFullscreenScale(): Couldn't find 'this' in frame object");
        return 0;
    }

    if (!frame->IsA(CSimpleFrame::GetObjectType())) {
        luaL_error(L, "SetupFullscreenScale(): Wrong object type, expected frame");
        return 0;
    }

    float compensation = CoordinateGetAspectCompensation();

    if (compensation >= 1.0f) {
        frame->SetFrameScale(1.0f, false);
    } else {
        frame->SetFrameScale(compensation, false);
    }

    return 0;
}

static int32_t Script_SetScreenResolution(lua_State* L) {
    SetupFormats();

    uint32_t index = 0;

    if (lua_isnumber(L, 1)) {
        uint32_t count = static_cast<uint32_t>(s_resolutions.size());
        index = count < static_cast<uint32_t>(lua_tonumber(L, 1)) - 1 ? static_cast<uint32_t>(s_resolutions.size()) : static_cast<uint32_t>(lua_tonumber(L, 1)) - 1;
    }

    if (index >= s_resolutions.size()) {
        return 0;
    }

    CVar* gxResolution = CVar::Lookup("gxResolution");

    if (gxResolution && gxResolution->m_stringValue.m_str) {
        int32_t width = 0;
        int32_t height = 0;
        char separator;
        sscanf(gxResolution->m_stringValue.m_str, "%d%c%d", &width, &separator, &height);

        if (width != s_resolutions[index].x || height != s_resolutions[index].y) {
            char value[32];
            SStrPrintf(value, sizeof(value), "%dx%d", s_resolutions[index].x, s_resolutions[index].y);
            gxResolution->Set(value, true, false, false, true);
        }
    }

    return 0;
}

static int32_t Script_SetMultisampleFormat(lua_State* L) {
    SetupMultisampleFormats();

    uint32_t index = 0;

    if (lua_isnumber(L, 1)) {
        uint32_t count = s_multisampleFormats.Count();
        index = count < static_cast<uint32_t>(lua_tonumber(L, 1)) - 1 ? s_multisampleFormats.Count() : static_cast<uint32_t>(lua_tonumber(L, 1)) - 1;
    }

    CVar* colorBits = CVar::Lookup("gxColorBits");
    CVar* multisample = CVar::Lookup("gxMultisample");

    if (colorBits && multisample && index < s_multisampleFormats.Count()) {
        C3iVector& format = s_multisampleFormats[index];

        if (colorBits->m_intValue != format.x || multisample->m_intValue != format.z) {
            char value[32];
            SStrPrintf(value, sizeof(value), "%d", format.x);
            colorBits->Set(value, true, false, false, true);
            SStrPrintf(value, sizeof(value), "%d", format.z);
            multisample->Set(value, true, false, false, true);
        }
    }

    return 0;
}

static int32_t Script_GetMonitorCount(lua_State* L) {
    lua_pushnumber(L, static_cast<lua_Number>(Screens::List().size()));
    return 1;
}

/// The name of a screen, from 1 on, and whether it is the main one.
static int32_t Script_GetMonitorName(lua_State* L) {
    const std::vector<Screens::Screen> screens = Screens::List();
    const lua_Number index = lua_tonumber(L, 1);

    if (!lua_isnumber(L, 1) || index < 1 || index > static_cast<lua_Number>(screens.size())) {
        return 0;
    }

    const Screens::Screen& screen = screens[static_cast<size_t>(index) - 1];
    lua_pushstring(L, screen.name.c_str());
    lua_pushboolean(L, screen.isMain);
    return 2;
}

/// The cards the client can run on: a table each with its name, and whether it shares the processor's memory or is plugged in from outside.
static int32_t Script_GetGxAdapterInfo(lua_State* L) {
    lua_newtable(L);
    int32_t index = 0;

    for (const GxAdapterInfo& adapter : g_theGxDevicePtr->Adapters()) {
        lua_newtable(L);
        lua_pushstring(L, adapter.name.c_str());
        lua_setfield(L, -2, "name");
        lua_pushboolean(L, adapter.isLowPower);
        lua_setfield(L, -2, "isLowPower");
        // The driver does not tell a card in a box of its own from one inside.
        lua_pushboolean(L, false);
        lua_setfield(L, -2, "isExternal");
        lua_rawseti(L, -2, ++index);
    }

    return 1;
}

/// The table the newer interface asks for the cards.
static const char* const s_videoTable = "C_VideoOptions";

static FrameScript_Method s_scriptFunctions[] = {
    { "GetMonitorCount", &Script_GetMonitorCount },
    { "GetMonitorName", &Script_GetMonitorName },
    { "GetScreenResolutions", &Script_GetScreenResolutions },
    { "GetCurrentResolution", &Script_GetCurrentResolution },
    { "SetScreenResolution", &Script_SetScreenResolution },
    { "GetRefreshRates", &Script_GetRefreshRates },
    { "SetupFullscreenScale", &Script_SetupFullscreenScale },
    { "GetMultisampleFormats", &Script_GetMultisampleFormats },
    { "GetCurrentMultisampleFormat", &Script_GetCurrentMultisampleFormat },
    { "SetMultisampleFormat", &Script_SetMultisampleFormat },
    { "GetVideoCaps", &Script_GetVideoCaps },
    { "GetGamma", &Script_GetGamma },
    { "SetGamma", &Script_SetGamma },
    { "GetTerrainMip", &Script_GetTerrainMip },
    { "SetTerrainMip", &Script_SetTerrainMip },
    { "IsStereoVideoAvailable", &Script_IsStereoVideoAvailable },
    { "IsPlayerResolutionAvailable", &Script_IsPlayerResolutionAvailable },
};

void CGVideoOptions::RegisterScriptFunctions() {
    for (uint32_t i = 0; i < sizeof(s_scriptFunctions) / sizeof(s_scriptFunctions[0]); i++) {
        FrameScript_RegisterFunction(s_scriptFunctions[i].name, s_scriptFunctions[i].method);
    }

    lua_State* const L = FrameScript_GetContext();
    lua_getglobal(L, s_videoTable);

    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setglobal(L, s_videoTable);
    }

    lua_pushcfunction(L, Script_GetGxAdapterInfo);
    lua_setfield(L, -2, "GetGxAdapterInfo");
    lua_pop(L, 1);
}

void CGVideoOptions::UnregisterScriptFunctions() {
    for (uint32_t i = 0; i < sizeof(s_scriptFunctions) / sizeof(s_scriptFunctions[0]); i++) {
        FrameScript_UnregisterFunction(s_scriptFunctions[i].name);
    }

    lua_State* const L = FrameScript_GetContext();
    lua_pushnil(L);
    lua_setglobal(L, s_videoTable);
}
