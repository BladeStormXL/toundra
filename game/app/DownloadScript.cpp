#include "game/app/DownloadScript.h"
#include <optional>
#include "engine/ui/script/FrameScript.h"
#include "engine/ui/script/FrameScript_Object.h"
#include "game/ui/framework/GameUI.h"
#include "game/ui/framework/Types.h"
#include "game/ui/login/CGlueMgr.h"
#include "game/ui/login/Types.h"
#include "third-party/lua-5.1/src/lua.h"

static DownloadScript::Progress s_progress;

/// 0 nothing comes, 1 files come, 2 something around the player waits for one, 3 it waits and nothing can come.
static int32_t IconOf(const DownloadScript::Progress& progress) {
    const bool isStuck = progress.state == 3 || progress.state == 4;

    if (progress.isAwaited) {
        return isStuck ? 3 : 2;
    }

    return progress.state == 2 ? 1 : 0;
}

static int32_t Script_GetFileStreamingStatus(lua_State* L) {
    lua_pushnumber(L, IconOf(s_progress));
    return 1;
}

static int32_t Script_GetBackgroundLoadingStatus(lua_State* L) {
    lua_pushnumber(L, s_progress.state == 2 && s_progress.bytesDone < s_progress.bytesTotal ? 1 : 0);
    return 1;
}

/// From 0 to 1; 1 as well when nothing is to come.
static int32_t Script_GetDownloadedPercentage(lua_State* L) {
    lua_pushnumber(L, s_progress.bytesTotal ? static_cast<double>(s_progress.bytesDone) / static_cast<double>(s_progress.bytesTotal) : 1.0);
    return 1;
}

/// In megabits a second.
static int32_t Script_GetAvailableBandwidth(lua_State* L) {
    lua_pushnumber(L, static_cast<double>(s_progress.bytesPerSecond) * 8.0 / 1'000'000.0);
    return 1;
}

static FrameScript_Method s_functions[] = {
    { "GetFileStreamingStatus", &Script_GetFileStreamingStatus },
    { "GetBackgroundLoadingStatus", &Script_GetBackgroundLoadingStatus },
    { "GetDownloadedPercentage", &Script_GetDownloadedPercentage },
    { "GetAvailableBandwidth", &Script_GetAvailableBandwidth },
};

void DownloadScript::RegisterFunctions() {
    for (const FrameScript_Method& function : s_functions) {
        FrameScript_RegisterFunction(function.name, function.method);
    }
}

void DownloadScript::UnregisterFunctions() {
    for (const FrameScript_Method& function : s_functions) {
        FrameScript_UnregisterFunction(function.name);
    }
}

void DownloadScript::Tell(const Progress& progress) {
    if (progress == s_progress) {
        return;
    }

    const int32_t lastIcon = IconOf(s_progress);
    s_progress = progress;
    const int32_t icon = IconOf(progress);
    const bool isInGame = CGGameUI::m_initialized;

    if (!isInGame && !CGlueMgr::IsShown()) {
        return;
    }

    if (icon != lastIcon) {
        FrameScript_SignalEvent(isInGame ? static_cast<uint32_t>(SCRIPT_EVENT_STREAMING_ICON) : static_cast<uint32_t>(GLUE_EVENT_STREAMING_ICON), "%d", icon);
    }

    FrameScript_SignalEvent(isInGame ? static_cast<uint32_t>(SCRIPT_EVENT_STORAGE_DOWNLOAD_UPDATE) : static_cast<uint32_t>(GLUE_EVENT_STORAGE_DOWNLOAD_UPDATE), "%d%d%d%d", progress.state,
        static_cast<int32_t>(progress.bytesDone >> 20), static_cast<int32_t>(progress.bytesTotal >> 20), static_cast<int32_t>(progress.bytesPerSecond >> 10));
}
