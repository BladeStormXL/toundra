#include "engine/console/UnreadSettings.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/Types.h"

// See UnreadSettings.h.

namespace {

constexpr uint32_t MACHINE = CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CONFIG;
constexpr uint32_t ACCOUNT = CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT;
constexpr uint32_t CHARACTER = CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CHARACTER;

constexpr UnreadSettings::Setting SETTINGS[] = {
    // The device and the picture.
    { "DesktopGamma", "0", MACHINE },
    { "fixedFunction", "0", MACHINE },
    { "gxAspect", "1", MACHINE },
    { "gxCursor", "1", MACHINE },
    { "gxDepthBits", "24", MACHINE },
    { "gxFixLag", "0", MACHINE },
    { "gxMultisampleQuality", "0.0", MACHINE },
    { "gxOverride", "", MACHINE },
    { "gxStereoConvergence", "1", MACHINE },
    { "gxStereoEnabled", "0", MACHINE },
    { "gxStereoSeparation", "25", MACHINE },
    { "gxTextureCacheSize", "0", MACHINE },
    { "gxTripleBuffer", "0", MACHINE },
    { "horizonNearclipScale", "0.7", MACHINE },
    { "lod", "0", MACHINE },
    { "mapObjLightLOD", "0", MACHINE },
    { "nearclip", "0.2", MACHINE },
    { "texLodBias", "0.0", MACHINE },
    { "textureCacheSize", "32", MACHINE },
    { "UIFaster", "3", MACHINE },
    { "waterLOD", "0", MACHINE },
    { "widescreen", "1", MACHINE },
    // The models and the characters.
    { "componentCompress", "1", MACHINE },
    { "componentThread", "1", MACHINE },
    { "M2BatchDoodads", "1", MACHINE },
    { "M2BatchParticles", "1", MACHINE },
    { "M2Faster", "1", MACHINE },
    { "M2FasterDebug", "0", MACHINE },
    { "M2ForceAdditiveParticleSort", "0", MACHINE },
    { "M2UseClipPlanes", "1", MACHINE },
    { "M2UseThreads", "1", MACHINE },
    { "M2UseZFill", "1", MACHINE },
    { "SplineOpt", "1", MACHINE },
    // The processor, the memory and the files.
    { "asyncHandlerTimeout", "100", MACHINE },
    { "asyncThreadSleep", "0", MACHINE },
    { "heapAllocTracking", "1", MACHINE },
    { "processAffinityMask", "0", MACHINE },
    { "timingMethod", "0", MACHINE },
    { "timingTestError", "0", MACHINE },
    { "worldPoolUsage", "Dynamic", MACHINE },
    // The sound, and the voice chat that is no more.
    { "ChatAmbienceVolume", "0.3", MACHINE },
    { "ChatMusicVolume", "0.3", MACHINE },
    { "ChatSoundVolume", "0.4", MACHINE },
    { "EnableMicrophone", "1", MACHINE },
    { "EnableVoiceChat", "0", MACHINE },
    { "InboundChatVolume", "1.0", MACHINE },
    { "OutboundChatVolume", "1.0", MACHINE },
    { "PushToTalkButton", "`", MACHINE },
    { "Sound_DSPBufferSize", "0", MACHINE },
    { "Sound_EnableHardware", "0", MACHINE },
    { "Sound_EnableMixMode2", "0", MACHINE },
    { "Sound_EnableMode2", "0", MACHINE },
    { "Sound_EnableSoftwareHRTF", "0", MACHINE },
    { "Sound_MaxCacheableSizeInBytes", "1048576", MACHINE },
    { "Sound_OutputQuality", "1", MACHINE },
    { "Sound_VoiceChatInputDriverIndex", "0", MACHINE },
    { "Sound_VoiceChatInputDriverName", "Primary Sound Capture Driver", MACHINE },
    { "Sound_VoiceChatOutputDriverIndex", "0", MACHINE },
    { "Sound_VoiceChatOutputDriverName", "Primary Sound Driver", MACHINE },
    { "StartTalkingDelay", "0.0", MACHINE },
    { "StartTalkingTime", "1.0", MACHINE },
    { "StopTalkingDelay", "0.0", MACHINE },
    { "StopTalkingTime", "2.0", MACHINE },
    { "useEnglishAudio", "0", MACHINE },
    { "VoiceActivationSensitivity", "0.4", MACHINE },
    { "VoiceChatMode", "0", MACHINE },
    { "VoiceChatSelfMute", "0", MACHINE },
    // The mouse.
    { "enableWowMouse", "0", MACHINE },
    // The interface.
    { "advancedWatchFrame", "0", ACCOUNT },
    { "auctionDisplayOnCharacter", "0", ACCOUNT },
    { "autojoinBGVoice", "0", ACCOUNT },
    { "autojoinPartyVoice", "1", ACCOUNT },
    { "colorChatNamesByClass", "0", ACCOUNT },
    { "lfgAutoFill", "0", ACCOUNT },
    { "lfgAutoJoin", "0", ACCOUNT },
    { "PushToTalkSound", "0", ACCOUNT },
    { "talentFrameShown", "0", ACCOUNT },
    { "timeMgrAlarmMessage", "", ACCOUNT },
    { "timeMgrAlarmTime", "0", ACCOUNT },
    { "watchFrameBaseAlpha", "0", ACCOUNT },
    { "watchFrameIgnoreCursor", "0", ACCOUNT },
    { "watchFrameState", "0", ACCOUNT },
    { "combatLogOn", "1", CHARACTER },
    { "friendsSmallView", "0", CHARACTER },
    { "friendsViewButtons", "0", CHARACTER },
    { "showQuestObjectivesOnMap", "1", CHARACTER },
};

void Register(bool ofMachine) {
    for (const UnreadSettings::Setting& setting : SETTINGS) {
        const CVar* const var = CVar::LookupRegistered(setting.name);

        // A part of the client that still registers one of them itself keeps it.
        if ((setting.scope == MACHINE) == ofMachine && !(var && (var->m_flags & CVAR_FLAGS::CVAR_CODE_REGISTERED) && !(var->m_flags & CVAR_FLAGS::CVAR_DECLARED))) {
            CVar::Register(setting.name, nullptr, setting.scope, setting.value, nullptr, CATEGORY_DEFAULT, false, nullptr, false);
        }
    }
}

} // namespace

std::span<const UnreadSettings::Setting> UnreadSettings::List() {
    return SETTINGS;
}

void UnreadSettings::RegisterOfMachine() {
    Register(true);
}

void UnreadSettings::RegisterOfGame() {
    Register(false);
}
