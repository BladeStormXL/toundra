#include "game/sound/voice/VoiceChat.h"
#include <cstdint>
#include "engine/base/CDataStore.h"
#include "engine/ui/script/FrameScript.h"
#include "engine/ui/script/FrameScript_Object.h"
#include "game/entities/objects/WGUID.h"
#include "game/network/Types.h"
#include "game/network/client-services/ClientServices.h"
#include "game/ui/chat/ChatFrame.h"
#include "third-party/lua-5.1/src/lua.h"

namespace {

int32_t PushNil(lua_State* L) {
    lua_pushnil(L);
    return 1;
}

int32_t PushNothing(lua_State*) {
    return 0;
}

// No device is open.
int32_t PushNoDevice(lua_State* L) {
    lua_pushnumber(L, -1.0);
    return 1;
}

int32_t Script_VoiceEnumerateOutputDevices(lua_State* L) {
    return lua_isnumber(L, 1) ? PushNil(L) : 0;
}

int32_t Script_GetNumVoiceSessions(lua_State* L) {
    lua_pushnumber(L, 0.0);
    return 1;
}

// A unit that is a player answers nil: it is in no voice session.
int32_t Script_GetVoiceStatus(lua_State* L) {
    if (!lua_isstring(L, 1)) {
        return 0;
    }

    WOWGUID guid = WOWGUID();
    CGChat::ChatTokenToGUID(lua_tolstring(L, 1, nullptr), guid);
    return guid ? PushNil(L) : 0;
}

int32_t Script_UnitIsTalking(lua_State* L) {
    return lua_isstring(L, 1) ? PushNil(L) : 0;
}

// 0 or less leaves the active channel, which always works; no other session exists.
int32_t Script_SetActiveVoiceChannelBySessionID(lua_State* L) {
    if (!lua_isnumber(L, 1) || static_cast<int32_t>(lua_tonumber(L, 1)) > 0) {
        return PushNil(L);
    }

    CGChat::ClearActiveVoiceChannel();
    lua_pushnumber(L, 1.0);
    return 1;
}

const FrameScript_Method s_scriptFunctions[] = {
    { "VoiceEnumerateOutputDevices", &Script_VoiceEnumerateOutputDevices },
    { "VoiceEnumerateCaptureDevices", &PushNothing },
    { "VoiceSelectOutputDevice", &PushNothing },
    { "VoiceSelectCaptureDevice", &PushNothing },
    { "VoiceGetCurrentOutputDevice", &PushNoDevice },
    { "VoiceGetCurrentCaptureDevice", &PushNoDevice },
    { "GetVoiceStatus", &Script_GetVoiceStatus },
    { "GetNumVoiceSessions", &Script_GetNumVoiceSessions },
    { "GetVoiceSessionInfo", &PushNil },
    { "GetVoiceCurrentSessionID", &PushNil },
    { "SetActiveVoiceChannelBySessionID", &Script_SetActiveVoiceChannelBySessionID },
    { "GetNumVoiceSessionMembersBySessionID", &PushNothing },
    { "GetVoiceSessionMemberInfoBySessionID", &PushNothing },
    { "VoiceIsDisabledByClient", &PushNil },
    { "UnitIsTalking", &Script_UnitIsTalking },
};

// Marks the whole message as read.
int32_t DropMessage(void*, NETMESSAGE, uint32_t, CDataStore* msg) {
    msg->m_read = msg->m_size;
    return 1;
}

const NETMESSAGE s_droppedMessages[] = {
    SMSG_VOICE_SESSION_ROSTER_UPDATE,
    SMSG_VOICE_SESSION_LEAVE,
    SMSG_VOICE_SET_TALKER_MUTED,
    SMSG_VOICE_PARENTAL_CONTROLS,
    SMSG_AVAILABLE_VOICE_CHANNEL,
    SMSG_COMSAT_RECONNECT_TRY,
    SMSG_COMSAT_DISCONNECT,
    SMSG_COMSAT_CONNECT_FAIL,
    SMSG_VOICESESSION_FULL,
    SMSG_VOICE_CHAT_STATUS,
};

} // namespace

void VoiceChat::SendSessionEnable() {
    CDataStore msg;
    msg.Put(static_cast<uint32_t>(CMSG_VOICE_SESSION_ENABLE));
    msg.Put(static_cast<uint8_t>(0));
    msg.Put(static_cast<uint8_t>(0));
    msg.Finalize();
    ClientServices::Send2(&msg);
}

void VoiceChat::RegisterScriptFunctions() {
    for (const FrameScript_Method& function : s_scriptFunctions) {
        FrameScript_RegisterFunction(function.name, function.method);
    }
}

void VoiceChat::UnregisterScriptFunctions() {
    for (const FrameScript_Method& function : s_scriptFunctions) {
        FrameScript_UnregisterFunction(function.name);
    }
}

void VoiceChat::RegisterMessageHandlers() {
    for (NETMESSAGE message : s_droppedMessages) {
        ClientServices::SetMessageHandler(message, DropMessage, nullptr);
    }
}

void VoiceChat::ClearMessageHandlers() {
    for (NETMESSAGE message : s_droppedMessages) {
        ClientServices::ClearMessageHandler(message);
    }
}
