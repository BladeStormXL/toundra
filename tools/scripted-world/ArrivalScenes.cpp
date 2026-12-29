#include "tools/scripted-world/ScriptedWorld.h"

#include <windows.h>

#include <dbghelp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <span>
#include <string>
#include <thread>
#include "engine/event/Event.h"
#include "engine/platform/Gui.h"
#include "engine/services/AsyncFile.h"
#include "game/app/LoadingScreen.h"
#include "game/entities/objects/Types.h"
#include "game/network/Types.h"
#include "game/ui/input/InputControl.h"
#include "game/world/World.h"
#include "game/world/map/GroundArrival.h"

// Scene "arrival": the world while its files come from a server of this computer (setting storageAddress), to play with "-clock real". The
// character stands in a town, flies over the land at -speed <yards a second> for -fly <ms>, and stands on the ground again until all is here.
// The log has the longest picture of each part, those that took long, and how often the loading screen came back; the folder Screenshots has
// what the player saw at the end of each.
//
// A picture that takes longer than -stall <ms> (100 without it) has the functions the main thread is in written down, with the names of
// ScriptedWorld64.pdb when that file is beside the program.
//
// With -escape <ms> the player presses Escape that long after the character was sent to the world: the scene passes when the character list
// is there again.

static ArgumentEntry s_speedArgument("speed");
static ArgumentEntry s_flyArgument("fly");
static ArgumentEntry s_standArgument("stand");
static ArgumentEntry s_closeArgument("close");
static ArgumentEntry s_escapeArgument("escape");
static ArgumentEntry s_stallArgument("stall");

static const float TOWN[4] = { -8833.38f, 628.63f, 94.01f, 4.712389f };
static const float HEIGHT = 250.0f;
static const uint32_t FLYING = MOVEMENTFLAG_CAN_FLY | MOVEMENTFLAG_FLYING;

using Clock = std::chrono::steady_clock;

namespace {

/** Says where the main thread is when a picture takes long. */
class StallWatch {
    public:
    static StallWatch& Get() {
        static StallWatch s_watch;
        return s_watch;
    }

    void Start(uint32_t limitMs) {
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &this->m_main, THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, 0);
        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
        SymInitialize(GetCurrentProcess(), nullptr, TRUE);
        this->Picture();
        this->m_isWatching = true;
        EventRegister(EVENT_ID_POLL, [](const void*, void*) -> int32_t {
            Get().Picture();
            return 1;
        });
        std::thread([this, limitMs] { this->Run(limitMs); }).detach();
    }

    /// Before the client ends: what a line of the log needs ends with it.
    void Stop() { this->m_isWatching = false; }

    void Picture() { this->m_last = GetTickCount64(); }

    private:
    HANDLE m_main = nullptr;
    std::atomic<uint64_t> m_last = 0;
    std::atomic<bool> m_isWatching = false;

    void Run(uint32_t limitMs) {
        uint64_t told = 0;

        while (this->m_isWatching && !IsSceneOver()) {
            Sleep(10);
            const uint64_t last = this->m_last;

            if (last != told && GetTickCount64() - last > limitMs) {
                told = last;
                this->Tell();
            }
        }
    }

    void Tell() const {
        std::array<DWORD64, 40> places = {};
        size_t count = 0;
        CONTEXT context = {};
        context.ContextFlags = CONTEXT_FULL;
        SuspendThread(this->m_main);

        // Nothing here takes memory: the thread may have stopped inside the heap.
        if (GetThreadContext(this->m_main, &context)) {
            while (context.Rip && count < places.size()) {
                places[count++] = context.Rip;
                DWORD64 base = 0;
                const PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &base, nullptr);

                if (function) {
                    void* handler = nullptr;
                    DWORD64 frame = 0;
                    RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, context.Rip, function, &context, &handler, &frame, nullptr);
                } else {
                    memcpy(&context.Rip, std::bit_cast<const void*>(context.Rsp), sizeof(context.Rip));
                    context.Rsp += sizeof(context.Rip);
                }
            }
        }

        ResumeThread(this->m_main);
        std::string text;

        for (const DWORD64 place : std::span(places).first(count)) {
            struct {
                SYMBOL_INFO info;
                char rest[256];
            } symbol = {};
            symbol.info.SizeOfStruct = sizeof(SYMBOL_INFO);
            symbol.info.MaxNameLen = sizeof(symbol.rest);
            DWORD64 offset = 0;
            text += SymFromAddr(GetCurrentProcess(), place, &offset, &symbol.info) ? std::string(" < ") + symbol.info.Name : std::string(" < ?");
        }

        Log("stall:%s", text.c_str());
    }
};


/** The pictures of a part of the scene. A test of a step is asked at each picture. */
struct Watch {
    Clock::time_point start;
    Clock::time_point last;
    uint32_t pictures = 0;
    uint32_t over50 = 0;
    uint32_t over100 = 0;
    double longest = 0.0;
    uint32_t screens = 0;
    double screenSeconds = 0.0;
    bool wasScreen = false;

    void Start() {
        *this = {};
        this->start = this->last = Clock::now();
    }

    double Seconds() const { return std::chrono::duration<double>(Clock::now() - this->start).count(); }

    void Picture() {
        const Clock::time_point now = Clock::now();
        const double ms = std::chrono::duration<double, std::milli>(now - this->last).count();
        const bool isScreen = LoadingScreenDrawing();
        this->last = now;
        this->pictures++;
        this->screens += isScreen && !this->wasScreen;
        this->wasScreen = isScreen;

        if (isScreen) {
            this->screenSeconds += ms / 1000.0;
            return;
        }

        this->over50 += ms > 50.0;
        this->over100 += ms > 100.0;
        this->longest = std::max(this->longest, ms);
    }

    void Tell(const char* what) const {
        Log("measure: %s: %u pictures in %.1f s, the longest %.0f ms, %u over 50 ms, %u over 100 ms; the loading screen %u times, %.1f s", what, this->pictures, this->Seconds(), this->longest, this->over50, this->over100, this->screens, this->screenSeconds);
    }
};

} // namespace

static Watch s_watch;
static float s_from[3];

static void SendMode(uint16_t opcode, float speed) {
    Out out;
    out.Packed(g_server.player.guid).U32(1);

    if (speed > 0.0f) {
        out.F32(speed);
    }

    out.Send(opcode);
}

static void Put(float x, float y, float z, uint32_t flags) {
    Thing& self = g_server.player;
    self.place.x = x;
    self.place.y = y;
    self.place.z = z;
    Out out;
    out.Packed(self.guid).U32(1).U32(flags).U16(0).U32(ClockNow());
    out.F32(x).F32(y).F32(z).F32(self.place.facing);

    if (flags & MOVEMENTFLAG_FLYING) {
        out.F32(0.0f);
    }

    out.U32(0).Send(MSG_MOVE_TELEPORT_ACK);
}

/// The client leaves the world after half an hour without the player: by its real clock, that is at once.
static void MoveMouse() {
    PostMessageA(static_cast<HWND>(OsGuiGetWindow(0)), WM_MOUSEMOVE, 0, MAKELPARAM(300, 300));
}

static void Forward(bool isDown) {
    CGInputControl::GetActive()->ToggleControlBit(INPUT_MOVE_PLAYER_FORWARD_KEY, isDown, ClockNow(), 0);
}

/// Looks at the pictures for so long.
static void Look(Script& script, uint32_t ms, const char* what) {
    script.After(0, what, [] { s_watch.Start(); });
    script.When("the pictures go on", [ms] {
        s_watch.Picture();
        return s_watch.Seconds() * 1000.0 > ms;
    }, 600000, [what] {
        s_watch.Tell(what);
        RunLua("Screenshot()");
    });
}

/// Another thread sends the window a message after so long.
static void SendLater(uint32_t ms, UINT message, WPARAM what) {
    std::thread([ms, message, what] {
        Sleep(ms);
        Log("measure: message %u is sent to the window", message);
        PostMessageA(static_cast<HWND>(OsGuiGetWindow(0)), message, what, 0);
    }).detach();
}

static void SceneArrival(Script& script) {
    const float speed = strtof(Option("speed", "100"), nullptr);
    const uint32_t flight = static_cast<uint32_t>(atoi(Option("fly", "30000")));
    const uint32_t escape = static_cast<uint32_t>(atoi(Option("escape", "0")));
    BuildPlayer(0, 1519, TOWN[0], TOWN[1], TOWN[2], TOWN[3]);
    StepsLogin(script);
    script.When("the character list is there: the player moves the mouse", AtCharacterList, 60000, MoveMouse);
    const uint32_t closing = static_cast<uint32_t>(atoi(Option("close", "0")));
    script.After(500, "enter the world", [escape, closing] {
        if (!closing) {
            StallWatch::Get().Start(static_cast<uint32_t>(atoi(Option("stall", "100"))));
        }

        s_watch.Start();
        RunLua("SelectCharacter(1) EnterWorld()");

        // The loading screen holds this thread.
        if (escape) {
            SendLater(escape, WM_KEYDOWN, VK_ESCAPE);
        }

        if (closing) {
            SendLater(closing, WM_CLOSE, 0);
        }
    });

    // The client ends behind the loading screen: no picture comes any more. The time says whether it waited.
    if (closing) {
        return;
    }

    if (escape) {
        // No picture is drawn between the two while the loading screen waits.
        script.When("the player is back at the character list", [escape] { return s_watch.Seconds() * 1000.0 > escape && AtCharacterList() && !LoadingScreenDrawing(); }, 120000, [] {
            Log("measure: back at the character list after %.1f s", s_watch.Seconds());
            StallWatch::Get().Stop();
        });
        StepsQuit(script);
        return;
    }

    script.When("the character is in the world, without the loading screen", [] { return InWorld() && !LoadingScreenDrawing(); }, 600000, [] {
        Log("measure: in the world after %.1f s; %u files are still to come", s_watch.Seconds(), AsyncFileReadComingCount());
        RunLua("Screenshot() "
               "Arrival_Told = 'nothing' "
               "local listener = CreateFrame('Frame') "
               "listener:RegisterEvent('CHAT_MSG_SYSTEM') "
               "listener:SetScript('OnEvent', function(self, event, text) Arrival_Told = 'at ' .. date('%X') .. ' ' .. text end)");
    });
    script.After(300, "look around", [] { Check(GroundArrival::IsAllHere(World::s_currentWorldPos), "what is around the character was here before the loading screen went"); });
    Look(script, static_cast<uint32_t>(atoi(Option("stand", "10000"))), "standing in the town");
    script.After(0, "the character learns to fly and is put high above", [speed] {
        SendMode(SMSG_FORCE_FLIGHT_SPEED_CHANGE, speed);
        SendMode(SMSG_MOVE_SET_CAN_FLY, 0.0f);
        Put(TOWN[0], TOWN[1], HEIGHT, FLYING);
    });
    script.After(1000, "it flies", [] {
        ClientPlace(g_server.player.guid, s_from[0], s_from[1], s_from[2]);
        Forward(true);
    });
    Look(script, flight, "flying");
    script.After(0, "it stops", [] {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        Forward(false);
        ClientPlace(g_server.player.guid, x, y, z);
        Log("measure: it flew %.0f yards; %u files are still to come", s_from[1] - y, AsyncFileReadComingCount());
        Check(s_from[1] - y > 10.0f, "the character flew");
    });
    script.After(0, "the pictures until all is here", [] { s_watch.Start(); });
    script.When("nothing is to come any more", [] {
        s_watch.Picture();
        return s_watch.Seconds() > 5.0 && !AsyncFileReadComingCount() && !LoadingScreenDrawing();
    }, 600000, [] {
        s_watch.Tell("standing until all is here");
        std::string told;
        LuaGlobal("Arrival_Told", told);
        Log("measure: the chat told last: %s", told.c_str());
        RunLua("Screenshot()");
    });
    script.After(1000, "the last picture is written", [] { StallWatch::Get().Stop(); });
    StepsLogout(script);
    StepsQuit(script);
}

static SceneEntry s_arrival("arrival", "the world while its files come from a server of this computer", SceneArrival);
