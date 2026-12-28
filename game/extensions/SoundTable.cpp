#include "game/extensions/Common.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <string>
#include <vector>
#include "engine/console/ConsoleVar.h"
#include "engine/services/WorldFileNames.h"
#include "engine/sound/SoundEngine.h"
#include "engine/ui/widgets/CSimpleMovieFrame.h"
#include "game/sound/SoundInterface2.h"
#include "game/ui/framework/GameUI.h"

// The table "sound": sounds an extension starts and holds by a number, until they end or it stops them. The volume and the
// settings of the player stay above them.

namespace ExtensionTables {
    bool g_heldSounds;
    bool g_heldMusic;

    // How long the music takes to leave its place to another, as the one of the scripts does.
    static constexpr float MUSIC_FADE = 0.5f;
    // What plays once goes after the sounds of the game, which keep their voices when there are too many: just past the default.
    static constexpr int32_t ONCE_PRIORITY = SE2_PRIORITY_DEFAULT + 1;
    // The longest name of a file the client opens, with its ending zero.
    static constexpr size_t FILE_NAME_SIZE = 260;

    struct Channel {
        SI2_SOUND_GROUP group;
        const char* setting; // what turns it off, beside the setting of all sound; null for nothing else
    };

    // By EXT_SOUND_MASTER to EXT_SOUND_AMBIENCE.
    static constexpr Channel CHANNELS[] = {
        { SI2_SOUND_GROUP_SCRIPT_SOUND, nullptr },
        { SI2_SOUND_GROUP_SFX, "Sound_EnableSFX" },
        { SI2_SOUND_GROUP_SCRIPT_MUSIC, "Sound_EnableMusic" },
        { SI2_SOUND_GROUP_AMBIENCE, "Sound_EnableAmbience" },
    };
    static_assert(std::size(CHANNELS) == EXT_SOUND_AMBIENCE + 1);

    struct Held {
        SESound sound;
        uint32_t channel = EXT_SOUND_MASTER;
        bool isLoop = false;
        bool isStopping = false; // it fades out, for `stop` or for another music
    };

    // By their numbers. The engine keeps the address of each SESound: they never move.
    static std::map<uint64_t, Held> s_held;
    // Over, and not told yet.
    static std::vector<uint64_t> s_ended;
    static void (*s_told)(uint64_t sound);

    static void Refresh() {
        g_heldSounds = !s_held.empty() || !s_ended.empty();
        g_heldMusic = std::ranges::any_of(s_held, [](const auto& entry) { return entry.second.channel == EXT_SOUND_MUSIC; });
    }

    // ---- The settings of the player

    static bool IsSet(const char* setting) {
        const CVar* const var = CVar::Lookup(setting);
        return var && var->m_intValue;
    }

    // A film the server asked for, or one a frame shows. A hidden frame draws no film, and never comes to its end.
    static bool IsInFilm() {
        const CSimpleMovieFrame* const frame = CSimpleMovieFrame::s_currentMovieFrame;
        return CGGameUI::m_inMovie || (frame && frame->IsVisible());
    }

    // A cinematic has its own music: that of the zone gives way to it too.
    static bool IsInCinematic() {
        return CGGameUI::SequenceMusicIsPlaying() || CGGameUI::CameraMusicIsPlaying();
    }

    // Asked of the settings themselves: a loop is paused by this, whatever the handlers of the settings mute.
    static bool IsOn(uint32_t channel) {
        const char* const setting = CHANNELS[channel].setting;

        if (IsInFilm() || (channel == EXT_SOUND_MUSIC && IsInCinematic())) {
            return false;
        }

        return IsSet("Sound_EnableAllSound") && (!setting || IsSet(setting));
    }

    // ---- The sounds held

    static Held* Find(uint64_t number) {
        const auto found = OnMainThread() ? s_held.find(number) : s_held.end();
        return found != s_held.end() ? &found->second : nullptr;
    }

    // The music that has the place, not one that leaves it.
    static bool IsMusic(const Held& held) {
        return held.channel == EXT_SOUND_MUSIC && !held.isStopping;
    }

    // It stays held until it is silent.
    static void FadeOut(Held& held, float seconds) {
        held.isStopping = true;
        held.sound.SetFadeOutTime(seconds);
        held.sound.FadeOutNow();
    }

    // The music leaves its place, but for the one of this number.
    static void FadeMusicOut(uint64_t but) {
        for (auto& [number, held] : s_held) {
            if (number != but && IsMusic(held)) {
                FadeOut(held, MUSIC_FADE);
            }
        }
    }

    static void StopAll() {
        for (auto& [number, held] : s_held) {
            held.sound.Stop(1, -1.0f);
            s_ended.push_back(number);
        }

        s_held.clear();
        Refresh();
    }

    // Whether one more may be held. The music it takes the place of does not count.
    static bool HasRoom(const ext_sound& what) {
        uint32_t sounds = 0;
        uint32_t loops = 0;

        for (const auto& [number, held] : s_held) {
            if (what.channel != EXT_SOUND_MUSIC || !IsMusic(held)) {
                sounds++;
                loops += held.isLoop;
            }
        }

        return sounds < EXT_SOUNDS_MOST && (!(what.flags & EXT_SOUND_LOOP) || loops < EXT_SOUND_LOOPS_MOST);
    }

    static bool IsSound(const ext_sound& what) {
        return what.struct_size >= sizeof(ext_sound) && what.channel < std::size(CHANNELS) && !(what.flags & ~EXT_SOUND_LOOP) && std::isfinite(what.volume) && std::isfinite(what.fade_in);
    }

    // The name of its file, empty when it has none the client can open.
    static std::string FileOf(const ext_sound& what) {
        if (what.file) {
            const std::string name = what.file;
            return name.size() < FILE_NAME_SIZE ? name : std::string();
        }

        char name[FILE_NAME_SIZE];
        return what.file_id && WorldFileNames::Find(what.file_id, "ogg", name, sizeof(name)) ? name : std::string();
    }

    static bool Start(Held& held, const ext_sound& what, const char* file) {
        held.channel = what.channel;
        held.isLoop = what.flags & EXT_SOUND_LOOP;

        // A loop is kept when nobody can hear it, and goes before what plays once, as the sounds of a zone do.
        if (!held.sound.Create2D(file, held.isLoop, 0, 0, false, held.isLoop, 0, held.isLoop ? static_cast<int32_t>(SI2_PRIORITY_ZONE) : ONCE_PRIORITY, 0)) {
            return false;
        }

        SI2SoundUserData* const data = new SI2SoundUserData();
        data->m_name = "<EXTENSION SOUND>";
        held.sound.SetUserData(data);
        held.sound.SetChannelGroup(SI2::s_channelGroupNames[CHANNELS[held.channel].group], true);
        held.sound.SetVolume(what.volume);
        held.sound.SetFadeInTime(std::max(what.fade_in, 0.0f));
        held.sound.SetPaused(!IsOn(held.channel));
        held.sound.CompleteNonBlockingLoad();
        held.sound.Play();
        return true;
    }

    // ---- The table

    static int ApiPlay(const ext_sound* what, uint64_t* sound) {
        if (!OnMainThread() || !what || !sound || !IsSound(*what)) {
            return 0;
        }

        // Nothing starts in a film, and what plays once does not wait for its channel.
        if (IsInFilm() || (!(what->flags & EXT_SOUND_LOOP) && !IsOn(what->channel))) {
            return 0;
        }

        const std::string file = FileOf(*what);

        if (file.empty() || !HasRoom(*what)) {
            return 0;
        }

        const uint64_t number = NewNumber(0);

        if (!Start(s_held[number], *what, file.c_str())) {
            s_held.erase(number);
            return 0;
        }

        if (what->channel == EXT_SOUND_MUSIC) {
            FadeMusicOut(number);
            SI2::GiveMusicPlace();
        }

        Refresh();
        *sound = number;
        return 1;
    }

    static int ApiStop(uint64_t sound, float fade) {
        Held* const held = Find(sound);

        if (!held || !std::isfinite(fade)) {
            return 0;
        }

        if (fade > 0.0f) {
            FadeOut(*held, fade);
            return 1;
        }

        held->sound.Stop(1, -1.0f);
        s_held.erase(sound);
        s_ended.push_back(sound);
        Refresh();
        return 1;
    }

    static int ApiPlaying(uint64_t sound) {
        Held* const held = Find(sound);
        return held && !held->isStopping && held->sound.IsPlaying();
    }

    static int ApiSetVolume(uint64_t sound, float volume) {
        Held* const held = Find(sound);

        if (!held || !std::isfinite(volume)) {
            return 0;
        }

        held->sound.SetVolume(volume);
        return 1;
    }

    static int ApiSetEnded(void (*fn)(uint64_t sound)) {
        if (!OnMainThread()) {
            return 0;
        }

        s_told = fn;
        return 1;
    }

    // ---- What the client tells

    static void EndedBody(void* user) {
        s_told(*static_cast<const uint64_t*>(user));
    }

    static void TellEnded() {
        // The function may stop other sounds: those are for the next frame.
        std::vector<uint64_t> ended;
        ended.swap(s_ended);
        Refresh();

        for (uint64_t number : ended) {
            if (s_told) {
                RunFunction("sound", "set_ended", EndedBody, &number);
            }
        }
    }

    void HeldSoundsWork() {
        for (auto entry = s_held.begin(); entry != s_held.end();) {
            Held& held = entry->second;

            if (!held.sound.IsPlaying()) {
                held.sound.Detach();
                s_ended.push_back(entry->first);
                entry = s_held.erase(entry);
                continue;
            }

            if (held.isLoop) {
                held.sound.SetPaused(!IsOn(held.channel));
            }

            ++entry;
        }

        Refresh();

        if (OnMainThread()) {
            TellEnded();
        }
    }

    void ScriptMusicWork() {
        FadeMusicOut(0);
    }

    void SoundContextClosed() {
        StopAll();
    }

    void SoundForget() {
        StopServing();
        s_told = nullptr;
        StopAll();
        s_ended.clear();
        Refresh();
    }

    const ext_sound_api g_sound = {
        sizeof(ext_sound_api),
        EXT_SOUND_VERSION,
        ApiPlay,
        ApiStop,
        ApiPlaying,
        ApiSetVolume,
        ApiSetEnded,
    };
}
