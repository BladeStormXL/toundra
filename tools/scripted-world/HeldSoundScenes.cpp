#include "tools/scripted-world/ScriptedWorld.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "engine/console/ConsoleVar.h"
#include "engine/blizzard-core/files/SFile2-Core.h"
#include "engine/services/WorldFileNames.h"
#include "engine/sound/SoundEngine.h"
#include "engine/ui/widgets/CSimpleMovieFrame.h"
#include "game/extensions/Common.h"
#include "game/sound/SoundInterface2.h"
#include "game/ui/framework/GameUI.h"

// Scene "held-sounds": the table "sound" of the extensions, at the login screens and in the world. What is heard is read from
// the mixer, not from what was asked: the voices it mixes and how loud. The files are made here and given by a provider.

static const float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };
static constexpr uint32_t RATE = 48000;

static const ext_sound_api& s_api = ExtensionTables::g_sound;
static std::map<uint64_t, uint32_t> s_told; // how many times the end of each sound was told
static std::map<std::string, std::vector<uint8_t>> s_files;
static std::vector<uint64_t> s_sounds; // those of the step before
static uint64_t s_one;
static uint32_t s_ticks;
static int32_t s_zoneKit;
static uint32_t s_place; // where a loop stood, in milliseconds

// ---- The files

static void Put(std::vector<uint8_t>& bytes, uint32_t value, uint32_t size) {
    for (uint32_t i = 0; i < size; i++) {
        bytes.push_back(static_cast<uint8_t>(value >> (8 * i)));
    }
}

/// A tone of so many milliseconds, 16 bits and one side.
static std::vector<uint8_t> Tone(uint32_t milliseconds) {
    const uint32_t frames = RATE / 1000 * milliseconds;
    std::vector<uint8_t> bytes = { 'R', 'I', 'F', 'F' };
    Put(bytes, 36 + frames * 2, 4);

    for (const char letter : std::string_view("WAVEfmt ")) {
        bytes.push_back(static_cast<uint8_t>(letter));
    }

    Put(bytes, 16, 4);
    Put(bytes, 1, 2);
    Put(bytes, 1, 2);
    Put(bytes, RATE, 4);
    Put(bytes, RATE * 2, 4);
    Put(bytes, 2, 2);
    Put(bytes, 16, 2);

    for (const char letter : std::string_view("data")) {
        bytes.push_back(static_cast<uint8_t>(letter));
    }

    Put(bytes, frames * 2, 4);

    for (uint32_t i = 0; i < frames; i++) {
        Put(bytes, static_cast<uint32_t>(static_cast<int32_t>(8000.0 * std::sin(i * 0.0576))), 2);
    }

    return bytes;
}

static int Provide(const char* name, void (*write)(void* user, const void* bytes, uint32_t size), void* user) {
    std::string key = name;
    std::ranges::transform(key, key.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });
    const auto file = s_files.find(key);

    if (file == s_files.end()) {
        return 0;
    }

    if (write) {
        write(user, file->second.data(), static_cast<uint32_t>(file->second.size()));
    }

    return 1;
}

static void MakeFiles() {
    s_files["held\\loop.wav"] = Tone(2000);
    s_files["held\\long.wav"] = Tone(3000);
    s_files["held\\tick.wav"] = Tone(200);
    // Above 1 MB: read while it plays.
    s_files["held\\music.wav"] = Tone(12000);
    s_files["held\\damaged.wav"] = std::vector<uint8_t>(5000, 0x5A);
    ExtensionTables::g_files.set_provider(Provide);
}

// ---- What is heard

/// The sounds of one name that are mixed, by the volume each was sent with, and how many stand still or are not mixed.
struct Heard {
    std::vector<float> volumes; // of those that can be heard, the lowest first
    uint32_t silent = 0;        // mixed, at no volume
    uint32_t standing = 0;
    float fade = 1.0f; // of the last one that fades
};

static std::span<const SEChannelInfo> Channels() {
    static SEChannelInfo s_info[512];
    uint32_t counts[5];
    const int32_t count = SE2::GetChannelInfo(s_info, 512, 1, 1, 0, 0, &counts[0], &counts[1], &counts[2], &counts[3], &counts[4]);
    return { s_info, static_cast<size_t>(count) };
}

static Heard Hear(const char* name) {
    Heard heard;

    for (const SEChannelInfo& info : Channels()) {
        const SI2SoundUserData* const data = static_cast<const SI2SoundUserData*>(info.m_userData);

        if (!data || !data->m_name || strcmp(data->m_name, name) != 0) {
            continue;
        }

        if (info.m_state != SECHANNELSTATE_PLAYING) {
            heard.standing++;
        } else if (info.m_audibility > 0.0f) {
            heard.volumes.push_back(info.m_volume);
        } else {
            heard.silent++;
        }

        if (info.m_fadingIn || info.m_fadingOut) {
            heard.fade = info.m_fadeVolume;
        }
    }

    std::ranges::sort(heard.volumes);
    return heard;
}

static Heard Ours() {
    return Hear("<EXTENSION SOUND>");
}

/// Where the oldest of our loops is, in milliseconds.
static uint32_t LoopPlace() {
    for (uint32_t id = 1; id < 100000; id++) {
        int32_t isMade = 0;
        SESound* const sound = SE2::GetSoundFromID(id, &isMade);

        if (!sound) {
            continue;
        }

        const SI2SoundUserData* const data = static_cast<const SI2SoundUserData*>(sound->GetUserData());
        const bool isOurs = sound->IsLooping() && sound->IsPlaying() && data && !strcmp(data->m_name, "<EXTENSION SOUND>");
        const uint32_t place = sound->GetPosition();

        if (isMade) {
            sound->Detach();
            delete sound;
        }

        if (isOurs) {
            return place;
        }
    }

    return 0;
}

/// "0.20 0.40 | 1 silent, 2 standing".
static std::string Text(const Heard& heard) {
    std::string text;

    for (const float volume : heard.volumes) {
        char number[16];
        snprintf(number, sizeof(number), "%.2f ", volume);
        text += number;
    }

    return text + "| " + std::to_string(heard.silent) + " silent, " + std::to_string(heard.standing) + " standing";
}

static void Must(const char* wanted, const char* what) {
    const std::string text = Text(Ours());
    Check(text == wanted, "%s: %s", what, text.c_str());
}

/// The music of the zone that plays and does not fade out, 0 for none.
static int32_t ZoneKit() {
    for (const SEChannelInfo& info : Channels()) {
        const SI2SoundUserData* const data = static_cast<const SI2SoundUserData*>(info.m_userData);

        if (data && data->m_group == SI2_SOUND_GROUP_MUSIC && data->m_soundKitId && info.m_state == SECHANNELSTATE_PLAYING && !info.m_fadingOut) {
            return data->m_soundKitId;
        }
    }

    return 0;
}

static bool ZonePlays() {
    return ZoneKit() != 0;
}

// ---- What is asked

static void Set(const char* name, const char* value) {
    CVar::Lookup(name)->Set(value, true, false, false, true);
}

/// The number of a sound, 0 when it is refused.
static uint64_t Play(const char* file, uint32_t channel, uint32_t flags = 0, float volume = 1.0f, float fadeIn = 0.0f) {
    const ext_sound what = { sizeof(ext_sound), 0, file, channel, flags, volume, fadeIn };
    uint64_t sound = 0;
    const int answer = s_api.play(&what, &sound);
    Check((answer == 1) == (sound != 0), "the answer goes with the number");
    return sound;
}

static uint64_t Loop(uint32_t channel, float volume = 1.0f) {
    return Play("Held\\Loop.wav", channel, EXT_SOUND_LOOP, volume);
}

static void Told(uint64_t sound) {
    s_told[sound]++;
}

static bool ToldOnce(std::span<const uint64_t> sounds) {
    return std::ranges::all_of(sounds, [](uint64_t sound) { return s_told[sound] == 1 && !s_api.playing(sound); });
}

static void StopAll() {
    for (const uint64_t sound : s_sounds) {
        s_api.stop(sound, 0.0f);
    }

    s_sounds.clear();
}

// ---- The steps

static void StepsSettings(Script& script) {
    script.After(1000, "a loop on each channel", [] {
        Check(ToldOnce({ &s_one, 1 }), "the music of the login screens ended with them, and was told once");
        Set("Sound_MasterVolume", "1");
        Set("Sound_SFXVolume", "1");
        Set("Sound_MusicVolume", "1");
        Set("Sound_AmbienceVolume", "1");
        // Told apart by their volumes: 0.2 to 0.8.
        s_sounds = { Loop(EXT_SOUND_MASTER, 0.2f), Loop(EXT_SOUND_EFFECTS, 0.4f), Loop(EXT_SOUND_MUSIC, 0.6f), Loop(EXT_SOUND_AMBIENCE, 0.8f) };
    });
    script.After(400, "the effects are off", [] {
        Must("0.20 0.40 0.60 0.80 | 0 silent, 0 standing", "the four are heard");
        Set("Sound_EnableSFX", "0");
    });
    script.After(300, "the music is off", [] {
        Must("0.20 0.60 0.80 | 0 silent, 1 standing", "the effects stand still");
        Set("Sound_EnableSFX", "1");
        Set("Sound_EnableMusic", "0");
    });
    script.After(300, "the ambience is off", [] {
        Must("0.20 0.40 0.80 | 0 silent, 1 standing", "the music stands still");
        Set("Sound_EnableMusic", "1");
        Set("Sound_EnableAmbience", "0");
    });
    script.After(300, "all sound is off", [] {
        Must("0.20 0.40 0.60 | 0 silent, 1 standing", "the ambience stands still");
        Set("Sound_EnableAmbience", "1");
        Set("Sound_EnableAllSound", "0");
    });
    script.After(300, "still off", [] { s_place = LoopPlace(); });
    script.After(1700, "all sound is on again", [] {
        Check(LoopPlace() == s_place, "the loop did not move: %u ms", s_place);
        Must("| 0 silent, 4 standing", "nothing is mixed");
        Check(std::ranges::all_of(s_sounds, [](uint64_t sound) { return s_api.playing(sound); }), "they are still held");
        Set("Sound_EnableAllSound", "1");
        Set("Sound_MasterVolume", "0.5");
        s_api.set_volume(s_sounds[0], 7.0f);
    });
    script.After(300, "the volume of the player", [] {
        const uint32_t moved = (LoopPlace() + 2000 - s_place) % 2000;
        Check(moved > 100 && moved < 1000, "the loop went on from there: %u ms further", moved);
        Must("0.20 0.30 0.40 0.50 | 0 silent, 0 standing", "half of each, and never more than what the player chose");
        Set("Sound_MasterVolume", "1");
        StopAll();
        Must("| 0 silent, 0 standing", "stopped at once");
    });
}

static void StepsOnce(Script& script) {
    script.After(200, "sounds that play once, and those of the scripts", [] {
        s_sounds = { Play("Held\\Long.wav", EXT_SOUND_MASTER), Play("Held\\Long.wav", EXT_SOUND_EFFECTS), Play("Held\\Long.wav", EXT_SOUND_AMBIENCE) };
        RunLua("PlaySoundFile('Held\\\\Long.wav') PlayMusic('Held\\\\Music.wav')");
    });
    script.After(400, "the music goes off", [] {
        Must("1.00 1.00 1.00 | 0 silent, 0 standing", "the three are heard");
        Check(Hear("<SCRIPT SOUND>").volumes.size() == 1 && Hear("<SCRIPT MUSIC>").volumes.size() == 1, "those of the scripts too");
        Set("Sound_EnableMusic", "0");
    });
    script.After(50, "the music of a script", [] {
        const Heard music = Hear("<SCRIPT MUSIC>");
        Check(music.volumes.empty() && music.silent == 1, "it is silent at once, while it fades: %s", Text(music).c_str());
        Set("Sound_EnableMusic", "1");
        Set("Sound_EnableAllSound", "0");
        const Heard ours = Ours();
        Check(!Play("Held\\Tick.wav", EXT_SOUND_MASTER) && !Play("Held\\Tick.wav", EXT_SOUND_EFFECTS), "what plays once is refused: %s", Text(ours).c_str());
    });
    script.After(300, "all sound is off", [] {
        Must("| 3 silent, 0 standing", "they go on unheard");
        const Heard scripts = Hear("<SCRIPT SOUND>");
        Check(scripts.volumes.empty() && scripts.silent == 1, "the sound of the script too: %s", Text(scripts).c_str());
        Check(std::ranges::all_of(s_sounds, [](uint64_t sound) { return s_api.playing(sound) && !s_told[sound]; }), "they are not over");
    });
    script.After(3000, "their end", [] {
        Check(ToldOnce(s_sounds), "each was told once at its end");
        Set("Sound_EnableAllSound", "1");
    });
}

static void StepsPlace(Script& script) {
    script.After(100, "nine loops while their channel is off", [] {
        Set("Sound_EnableAmbience", "0");
        s_sounds.clear();

        for (uint32_t i = 0; i < EXT_SOUND_LOOPS_MOST; i++) {
            s_sounds.push_back(Loop(EXT_SOUND_AMBIENCE));
        }

        Check(std::ranges::count(s_sounds, 0u) == 0 && !Loop(EXT_SOUND_AMBIENCE), "eight are held, the ninth is refused");
        Check(!Play("Held\\Tick.wav", EXT_SOUND_AMBIENCE), "what plays once does not wait");
    });
    script.After(400, "the channel is on", [] {
        Must("| 0 silent, 8 standing", "none is mixed");
        Set("Sound_EnableAmbience", "1");
    });
    script.After(300, "a place is free at once", [] {
        Check(Ours().volumes.size() == 8, "the eight are heard: %s", Text(Ours()).c_str());
        s_api.stop(s_sounds.back(), 0.0f);
        s_sounds.back() = Loop(EXT_SOUND_AMBIENCE);
        Check(s_sounds.back() && !Loop(EXT_SOUND_AMBIENCE), "one more, and no other");
        StopAll();
    });
    script.After(200, "33 sounds", [] {
        for (uint32_t i = 0; i < EXT_SOUNDS_MOST; i++) {
            s_sounds.push_back(Play("Held\\Long.wav", EXT_SOUND_EFFECTS));
        }

        Check(std::ranges::count(s_sounds, 0u) == 0 && !Play("Held\\Tick.wav", EXT_SOUND_EFFECTS), "32 are held, the next is refused");
    });
    script.After(300, "a sound of a script", [] { RunLua("PlaySoundFile('Held\\\\Loop.wav')"); });
    script.After(300, "they stop", [] {
        Check(Hear("<SCRIPT SOUND>").volumes.size() == 1, "it is mixed among them: %s", Text(Hear("<SCRIPT SOUND>")).c_str());
        const std::vector<uint64_t> stopped = s_sounds;
        const uint32_t mixed = SE2::GetNumMixedVoices();
        Check(mixed <= 32 && mixed > 16, "the mixer has its number of voices: %u", mixed);
        const auto isTold = [](uint64_t sound) { return s_told[sound] != 0; };
        const auto before = std::ranges::count_if(stopped, isTold);
        const Heard ours = Ours();
        const auto playing = std::ranges::count(Channels(), SECHANNELSTATE_PLAYING, &SEChannelInfo::m_state);
        const auto others = playing - static_cast<ptrdiff_t>(ours.volumes.size() + ours.silent);
        Check(before > 0 && before <= others, "%d gave their place and are over, for %d sounds of the game", static_cast<int32_t>(before), static_cast<int32_t>(others));
        StopAll();
        s_sounds = stopped;
        Check(std::ranges::count_if(s_sounds, isTold) == before, "nobody is told inside a call");
    });
    script.After(100, "a tick, thirty times in a second", [] {
        Check(ToldOnce(s_sounds), "each was told once");
        s_sounds.clear();
    });

    for (uint32_t i = 0; i < 30; i++) {
        script.After(33, "a tick", [] { s_sounds.push_back(Play("Held\\Tick.wav", EXT_SOUND_EFFECTS)); });
    }

    script.After(600, "the ticks are over", [] {
        Check(s_sounds.size() == 30 && std::ranges::count(s_sounds, 0u) == 0 && ToldOnce(s_sounds), "all thirty played, and each was told once");
    });
}

static void StepsFades(Script& script) {
    script.After(100, "a fade in", [] { s_one = Play("Held\\Loop.wav", EXT_SOUND_EFFECTS, EXT_SOUND_LOOP, 1.0f, 1.0f); });
    script.After(400, "half way, its channel goes off", [] {
        const Heard ours = Ours();
        Check(ours.volumes.size() == 1 && ours.fade > 0.1f && ours.fade < 0.7f, "it rises: %.2f", ours.fade);
        Set("Sound_EnableSFX", "0");
    });
    script.After(1000, "on again", [] {
        const Heard ours = Ours();
        Check(ours.standing == 1 && ours.fade < 0.7f, "the fade stood still too: %.2f", ours.fade);
        Set("Sound_EnableSFX", "1");
    });
    script.After(1000, "a fade out", [] {
        Must("1.00 | 0 silent, 0 standing", "it is whole");
        Check(s_api.stop(s_one, 1.0f) == 1 && !s_api.playing(s_one), "it leaves, and does not count as playing");
    });
    script.After(400, "half way", [] {
        const Heard ours = Ours();
        Check(ours.volumes.size() == 1 && ours.fade > 0.2f && ours.fade < 0.9f && !s_told[s_one], "it falls, and is not told yet: %.2f", ours.fade);
    });
    script.After(900, "a loop that stands still is asked to fade out", [] {
        Check(ToldOnce({ &s_one, 1 }) && !s_api.stop(s_one, 0.0f) && !s_api.set_volume(s_one, 1.0f), "it is over, and its number no longer good");
        Set("Sound_EnableSFX", "0");
        s_one = Loop(EXT_SOUND_EFFECTS);
    });
    script.After(200, "it", [] { s_api.stop(s_one, 5.0f); });
    script.After(100, "ends", [] {
        Check(ToldOnce({ &s_one, 1 }), "at once");
        Set("Sound_EnableSFX", "1");
    });
}

static CSimpleMovieFrame* Film() {
    return static_cast<CSimpleMovieFrame*>(CScriptObject::GetScriptObjectByName("SW_Film", CSimpleMovieFrame::GetObjectType()));
}

static void StepsRefused(Script& script) {
    script.After(100, "what cannot be played", [] {
        const float none = std::numeric_limits<float>::quiet_NaN();
        const float endless = std::numeric_limits<float>::infinity();
        Check(!Play("Held\\Missing.wav", 0) && !Play("", 0) && !Play(std::string(300, 'x').c_str(), 0) && !Play(nullptr, 0), "no file");
        Check(!Play("Held\\Tick.wav", 4) && !Play("Held\\Tick.wav", 0, 2) && !Play("Held\\Tick.wav", 0, 0, none) && !Play("Held\\Tick.wav", 0, 0, 1.0f, endless), "a channel, a flag and numbers that are none");
        ext_sound what = { sizeof(ext_sound) - 1, 0, "Held\\Tick.wav", 0, 0, 1.0f, 0.0f };
        uint64_t sound = 5;
        Check(!s_api.play(&what, &sound) && !s_api.play(nullptr, &sound) && sound == 5, "a struct too small");
        what.struct_size = sizeof(ext_sound);
        Check(!s_api.play(&what, nullptr) && !s_api.stop(5, 0.0f) && !s_api.playing(0), "no place for the number, and numbers of nothing");
        what.file = nullptr;
        what.file_id = 0xFFFFFFF0;
        Check(!s_api.play(&what, &sound), "a data number without a name");
        s_one = Play("Held\\Damaged.wav", 0);
        Check(s_one != 0, "a damaged file is there");
    });
    script.After(500, "a data number", [] {
        Check(ToldOnce({ &s_one, 1 }), "the damaged file is a sound that ended");
        ext_sound what = { sizeof(ext_sound), 0, nullptr, 0, 0, 1.0f, 0.0f };
        char name[SFile::NAME_RESOLVER_SIZE];

        for (uint32_t id = 530000; id < 7000000 && !what.file_id; id++) {
            const bool isSound = WorldFileNames::Find(id, "", name, sizeof(name)) && !_strnicmp(name, "sound", 5);
            what.file_id = isSound && SFile::FileExists(name) ? id : 0;
        }

        s_one = 0;
        Log("a data number of a sound in this data: %u", what.file_id);

        if (what.file_id) {
            Check(s_api.play(&what, &s_one) == 1, "the sound %u, %s", what.file_id, name);
        }
    });
    script.After(400, "a film", [] {
        s_api.stop(s_one, 0.0f);
        s_sounds = { Loop(EXT_SOUND_MASTER), Play("Held\\Long.wav", EXT_SOUND_MASTER, 0, 0.5f) };
    });
    script.After(300, "it begins", [] { CGGameUI::m_inMovie = 1; });
    script.After(300, "it ends", [] {
        Must("0.50 | 0 silent, 1 standing", "the loop stands still, the other goes on");
        Check(!Loop(EXT_SOUND_MASTER) && !Play("Held\\Tick.wav", 0), "nothing starts");
        CGGameUI::m_inMovie = 0;
        RunLua("SW_FILM = CreateFrame('MovieFrame', 'SW_Film', UIParent) SW_FILM:SetAllPoints()");
    });
    script.After(300, "a frame shows a film without sound", [] {
        Must("0.50 1.00 | 0 silent, 0 standing", "the loop is back");
        // One picture that lasts, as after StartMovie with a file.
        CSimpleMovieFrame* const film = Film();
        film->m_layout = MOVIE_LAYOUT_800;
        film->m_frameCount = 1;
        film->m_currentFrame = 0;
        film->m_frameOffset = 0;
        film->m_currentCaption = -1;
        film->m_isPlaying = 1;
        CSimpleMovieFrame::s_currentMovieFrame = film;
    });
    script.After(300, "it is hidden", [] {
        Must("0.50 | 0 silent, 1 standing", "the loop stands still again");
        Check(Film()->m_isPlaying && !Loop(EXT_SOUND_MASTER) && !Play("Held\\Tick.wav", 0), "nothing starts");
        RunLua("SW_FILM:Hide()");
    });
    script.After(200, "it is shown, and at its end", [] {
        Must("0.50 1.00 | 0 silent, 0 standing", "nobody sees it: the loop goes on");
        RunLua("SW_FILM:Show()");
        Film()->m_frameCount = 0;
    });
    script.After(300, "the audio device goes", [] {
        Check(!Film()->m_isPlaying && !CSimpleMovieFrame::s_currentMovieFrame, "the film is over");
        Must("0.50 1.00 | 0 silent, 0 standing", "the loop goes on after it");
        RunLua("Sound_GameSystem_RestartSoundSystem()");
    });
    script.After(300, "another one", [] {
        Check(ToldOnce(s_sounds), "the sounds went with it, and were told");
        s_sounds = { Loop(EXT_SOUND_MASTER) };
    });
    script.After(300, "plays", [] {
        Must("1.00 | 0 silent, 0 standing", "a sound starts on it");
        StopAll();
        Set("Sound_ZoneMusicNoDelay", "1");
    });
}

static void StepsMusic(Script& script) {
    script.When("the zone has its music", ZonePlays, 20000, [] {
        s_zoneKit = ZoneKit();
        s_one = Play("Held\\Music.wav", EXT_SOUND_MUSIC, EXT_SOUND_LOOP);
    });
    script.After(1000, "ours in its place, then another", [] {
        Check(!ZonePlays() && Ours().volumes.size() == 1, "the zone is silent: %s", Text(Ours()).c_str());
        s_sounds = { s_one };
        s_one = Play("Held\\Music.wav", EXT_SOUND_MUSIC, EXT_SOUND_LOOP, 0.5f);
        Check(!s_api.playing(s_sounds[0]) && s_api.playing(s_one), "the first gives its place");
    });
    script.After(200, "the two", [] { Check(Ours().volumes.size() == 2 && !s_told[s_sounds[0]], "the first fades out: %s", Text(Ours()).c_str()); });
    script.After(600, "the music goes off", [] {
        Must("0.50 | 0 silent, 0 standing", "one is left");
        Check(ToldOnce(s_sounds), "the first was told");
        Set("Sound_EnableMusic", "0");
    });
    script.After(500, "and on", [] {
        Must("| 0 silent, 1 standing", "it stands still");
        Set("Sound_EnableMusic", "1");
    });
    script.After(700, "a script stops its music", [] {
        Check(!ZonePlays(), "the zone did not take the place");
        RunLua("StopMusic()");
    });
    script.After(500, "a script plays its own", [] {
        Must("0.50 | 0 silent, 0 standing", "ours went on");
        RunLua("PlayMusic('Held\\\\Music.wav')");
    });
    script.After(800, "ours again", [] {
        Check(ToldOnce({ &s_one, 1 }) && Hear("<SCRIPT MUSIC>").volumes.size() == 1 && !ZonePlays(), "the one of the script has the place");
        s_one = Play("Held\\Music.wav", EXT_SOUND_MUSIC, EXT_SOUND_LOOP);
    });
    script.After(800, "a cinematic has its own", [] {
        Check(Hear("<SCRIPT MUSIC>").volumes.empty() && s_api.playing(s_one) && !ZonePlays(), "the one of the script left it");
        SE2SoundKitProperties properties;
        properties.ResetToDefaults();
        properties.m_group = SI2_SOUND_GROUP_RACIAL_CINEMATIC;
        SI2::PlaySoundKit(s_zoneKit, nullptr, &CGGameUI::m_cinematic.m_cameraMusic, &properties, 0, nullptr, 1, 0);
        s_sounds = { Loop(EXT_SOUND_EFFECTS, 0.5f) };
    });
    script.After(500, "it ends", [] {
        Check(CGGameUI::CameraMusicIsPlaying(), "the music %d of the cinematic plays", s_zoneKit);
        Must("0.50 | 0 silent, 1 standing", "ours stands still, the effects go on");
        Check(!Play("Held\\Tick.wav", EXT_SOUND_MUSIC) && s_api.playing(s_one), "a music that plays once is refused");
        SI2::StopSound(&CGGameUI::m_cinematic.m_cameraMusic, 1, 0.0f, 1);
    });
    script.After(500, "another, without music", [] {
        Must("0.50 1.00 | 0 silent, 0 standing", "ours goes on");
        CGGameUI::m_inCinematic = 1;
        Check(!Play("Held\\Tick.wav", EXT_SOUND_MUSIC), "a music that plays once is refused there too");
        CGGameUI::m_inCinematic = 0;
        StopAll();
        s_api.stop(s_one, 0.3f);
    });
    script.When("the zone has its music back", ZonePlays, 20000, [] {
        Check(ToldOnce({ &s_one, 1 }) && !ExtensionTables::g_heldSounds, "after the end of ours");
        RunLua("PlayMusic('Held\\\\Music.wav')");
    });
    script.After(800, "with nothing of ours, a script plays and stops its music", [] {
        Check(Hear("<SCRIPT MUSIC>").volumes.size() == 1 && !ZonePlays(), "it has the place");
        RunLua("StopMusic()");
    });
    script.When("the zone has it again", ZonePlays, 20000);
    script.After(800, "alone", [] { Check(Hear("<SCRIPT MUSIC>").volumes.empty() && ZonePlays(), "the one of the script is over"); });
}

static void StepsClose(Script& script) {
    script.After(100, "a function that plays when it is told", [] {
        s_api.set_ended([](uint64_t sound) {
            Told(sound);
            s_one = s_ticks++ < 3 ? Play("Held\\Tick.wav", EXT_SOUND_EFFECTS) : 0;
        });
        s_ticks = 0;
        s_one = Play("Held\\Tick.wav", EXT_SOUND_EFFECTS);
    });
    script.After(1800, "the interface is loaded again", [] {
        Check(s_ticks == 4 && !s_one, "four ticks, one after the other: %u", s_ticks);
        s_api.set_ended(Told);
        s_sounds = { Loop(EXT_SOUND_MUSIC), Loop(EXT_SOUND_EFFECTS), Play("Held\\Long.wav", EXT_SOUND_MASTER) };
        RunLua("SW_MARK = 'old' ReloadUI()");
    });
    script.When("the interface is new", [] { std::string mark; return !LuaGlobal("SW_MARK", mark) || mark != "old"; }, 60000);
    script.After(500, "after it", [] {
        Check(ToldOnce(s_sounds), "the sounds stopped with the old one, and were told once");
        Must("| 0 silent, 0 standing", "nothing of ours is left");
        s_sounds = { Loop(EXT_SOUND_AMBIENCE) };
    });
    StepsLogout(script);
    script.After(500, "at the login screens", [] {
        Check(ToldOnce(s_sounds), "so it is at the logout");
        s_sounds = { Loop(EXT_SOUND_EFFECTS) };
    });
    script.After(300, "the DLL goes", [] {
        Must("1.00 | 0 silent, 0 standing", "a loop there");
        ExtensionTables::SoundForget();
        Must("| 0 silent, 0 standing", "it went with the DLL");
        Check(!s_told[s_sounds[0]] && !s_api.playing(s_sounds[0]) && !ExtensionTables::g_heldSounds, "nobody is told");
    });
}

static void SceneHeldSounds(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    script.When("the login screens are there: a music", AtLogin, 120000, [] {
        MakeFiles();
        Set("Sound_EnableAllSound", "1");
        // The window of a run has no focus.
        Set("Sound_EnableSoundWhenGameIsInBG", "1");
        SE2::MuteAllSound(false);
        RunLua("StopGlueMusic()");
        Check(!ExtensionTables::g_heldSounds && s_api.set_ended(Told) == 1, "nothing is held");
        s_one = Play("Held\\Music.wav", EXT_SOUND_MUSIC, EXT_SOUND_LOOP);
    });
    script.After(800, "it", [] {
        Check(Ours().volumes.size() == 1 && s_api.playing(s_one), "is heard: %s", Text(Ours()).c_str());
    });
    StepsEnterWorld(script);
    StepsSettings(script);
    StepsOnce(script);
    StepsPlace(script);
    StepsFades(script);
    StepsRefused(script);
    StepsMusic(script);
    StepsClose(script);
    StepsQuit(script);
}

static SceneEntry s_heldSounds("held-sounds", "sounds an extension holds, by the voices that are mixed: each channel against each setting, fades, limits, damaged and missing files, a film, another audio device, the music of the zone, a reload", SceneHeldSounds);
