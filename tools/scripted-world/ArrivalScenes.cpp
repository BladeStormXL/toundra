#include "tools/scripted-world/ScriptedWorld.h"

#include <windows.h>

#include <dbghelp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>
#include "engine/core/files/SFile2-Core.h"
#include "engine/core/files/StorageFiles.h"
#include "engine/event/Event.h"
#include "engine/models/ModelBlob.h"
#include "engine/platform/Gui.h"
#include "engine/services/AsyncFile.h"
#include "game/app/LoadingScreen.h"
#include "game/data/Tables.h"
#include "game/data/records/ChrRacesRec.h"
#include "game/data/records/GameObjectDisplayInfoRec.h"
#include "game/entities/game-objects/GameObjectTypes.h"
#include "game/entities/manager/CClientObjCreate.h"
#include "game/entities/objects/Types.h"
#include "game/extensions/Common.h"
#include "game/network/Types.h"
#include "game/ui/framework/GameUI.h"
#include "game/ui/framework/WorldFrame.h"
#include "game/ui/input/InputControl.h"
#include "game/world/World.h"
#include "game/world/camera/Camera.h"
#include "game/world/map/GroundArrival.h"
#include "tools/scripted-world/Fields.h"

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
//
// With -case <name> a single file is late: the scene writes its name in Hold.txt of the run folder, for the server (--hold), and takes it
// out some seconds later. What the character stands on has to be there when the loading screen goes.
//   building   the tile is on this computer and the city that stands on it is not: when it enters the world, sent far away, and on another map
//   floor      a platform high in the air, that is a model
//   transport  the character enters the world on a transport
//   refused    the player presses Escape, and the server does not let the character go
//   film       a film plays when the character enters the world, and the player skips it
//   air        as "refused", but there is no ground yet below the character: the player leaves the realm
//   map        the player presses Escape while the list of the tiles of another map is late, and leaves the realm
// In these the character walks over a floor that is there while a model beside it is late: the loading screen has to stay away.
//   slope      uphill, at the speed of a mount
//   ledge      over the edge of a platform high in the air
//   jump       the same with a jump
//   bridge     from a platform onto the model that is late: there it has to wait

static ArgumentEntry s_speedArgument("speed");
static ArgumentEntry s_flyArgument("fly");
static ArgumentEntry s_standArgument("stand");
static ArgumentEntry s_closeArgument("close");
static ArgumentEntry s_escapeArgument("escape");
static ArgumentEntry s_stallArgument("stall");
static ArgumentEntry s_caseArgument("case");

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
/// What an extension got that read on a thread of its own.
static std::atomic<int> s_threadRead = -1;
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

/// How long a file of a case is late.
static const uint32_t LATE = 5000;
static const char HOLD_FILE[] = "Hold.txt";
static std::vector<StorageFiles::Arrival> s_before;

/// The server holds a file back from here on, and for `LATE` more once `Go` was called.
static void HoldBack(const std::string& name) {
    std::ofstream(HOLD_FILE, std::ios::binary) << name << '\n';
}

/// The loading screen holds this thread: another one ends it.
static void Go() {
    s_watch.Start();
    std::thread([] {
        Sleep(LATE);
        std::ofstream(HOLD_FILE, std::ios::binary);
    }).detach();
}

/// Has a tile come, with what one needs of its map.
static void StepsTile(Script& script, const char* map, const char* tile) {
    script.After(100, "the tile comes", [map, tile] {
        const std::string folder = std::string("World\\Maps\\") + map + '\\';

        for (const std::string& name : { folder + map + ".wdt", folder + map + ".wdl", folder + tile + ".adt" }) {
            Check(SFile::WhereIs(name.c_str()) != Whereabouts::Unknown, "the storage has %s", name.c_str());
            s_before.push_back(SFile::Bring(name.c_str(), Casc::Priority::Now));
        }
    });
    script.When("the tile is here", [] { return std::ranges::all_of(s_before, &StorageFiles::Arrival::HasEnded); }, 60000, [] { s_before.clear(); });
}

/// Waits for the world after `Go`, and looks at what is there then.
static void StepsShown(Script& script, const char* what, float height) {
    script.When("the world shows", [] {
        s_watch.Picture();
        return s_watch.Seconds() > 1.0 && InWorld() && !LoadingScreenDrawing();
    }, 60000, [what, height] {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        ClientPlace(g_server.player.guid, x, y, z);
        Log("measure: %s: the world shows after %.1f s, the character is at the height %.2f, it was put at %.2f", what, s_watch.Seconds(), z, height);
        Check(s_watch.Seconds() * 1000.0 >= LATE, "%s: the loading screen waited for the file that was late", what);
        Check(!GroundArrival::IsGroundMissing(C3Vector(x, y, z), GroundArrival::Lack::NotMade), "%s: the ground is there", what);
        Check(fabsf(z - height) < 4.0f, "%s: the character did not fall", what);
        RunLua("Screenshot() CameraZoomOut(15)");
    });
    script.After(1500, "it stands there", [what, height] {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        ClientPlace(g_server.player.guid, x, y, z);
        Check(fabsf(z - height) < 4.0f && !LoadingScreenDrawing(), "%s: it did not fall later either, at %.2f", what, z);
        RunLua("Screenshot()");
    });
    script.After(300, "the picture is written", [] {});
}

static const char STORMWIND[] = "World\\wmo\\Azeroth\\Buildings\\Stormwind\\Stormwind.wmo";
static const char IRONFORGE[] = "World\\wmo\\KhazModan\\Cities\\Ironforge\\ironforge.wmo";
static const char ORGRIMMAR[] = "World\\wmo\\Kalimdor\\Ogrimmar\\Ogrimmar.wmo";
static const float ANVIL[3] = { -4918.88f, -940.406f, 501.564f };
static const float VALLEY[3] = { 1629.36f, -4373.39f, 31.2564f };

static void CaseBuilding(Script& script) {
    StepsTile(script, "Azeroth", "Azeroth_30_48");
    script.After(0, "enter the world", [] {
        HoldBack(STORMWIND);
        Go();
        RunLua("SelectCharacter(1) EnterWorld()");
    });
    StepsShown(script, "at the login", TOWN[2]);
    StepsTile(script, "Azeroth", "Azeroth_33_41");
    script.After(0, "the server sends it far away", [] {
        HoldBack(IRONFORGE);

        // What a file that is late looks like to an extension.
        const auto read = [] { return ExtensionTables::g_files.read(IRONFORGE, 0, UINT32_MAX, [](void*, const void*, uint32_t) {}, nullptr); };
        Check(ExtensionTables::g_files.where(IRONFORGE) == EXT_FILE_WHERE_COMING && read() == EXT_FILE_COMING, "a read of a file that is not here says that it comes");
        Check(ExtensionTables::g_files.read("World\\No such file.wmo", 0, UINT32_MAX, [](void*, const void*, uint32_t) {}, nullptr) == EXT_FILE_NOT_FOUND, "a read of a file that is nowhere says so");
        std::thread([read] { s_threadRead = read(); }).detach();
        Go();
        Put(ANVIL[0], ANVIL[1], ANVIL[2], 0);
    });
    StepsShown(script, "sent far away", ANVIL[2]);
    script.After(0, "the read of another thread", [] { Check(s_threadRead == EXT_FILE_OK, "the read of another thread waited for the file: %d", s_threadRead.load()); });
    StepsTile(script, "Kalimdor", "Kalimdor_40_28");
    script.After(0, "the server sends it to another map", [] {
        HoldBack(ORGRIMMAR);
        Go();
        ServerChangeMap(1, VALLEY[0], VALLEY[1], VALLEY[2], 0.0f);
    });
    StepsShown(script, "on another map", VALLEY[2]);
}

static void EnterWorld() {
    s_watch.Start();
    RunLua("SelectCharacter(1) EnterWorld()");
}

static void StepsTown(Script& script) {
    script.After(100, "enter the world", EnterWorld);
    script.When("the character is in the world, and all is here", [] { return InWorld() && !LoadingScreenDrawing() && !AsyncFileReadComingCount(); }, 120000);
}

static Thing s_platform;
/// Over open land: above a city nothing is drawn but what belongs to the city.
static const float VILLAGE[3] = { -9464.0f, 62.0f, 56.0f };
static const float PLATFORM = 120.0f;

/// The file of a model that a game object may have.
static std::string ModelFile(const char* model) {
    const uint32_t display = GameObjectDisplay(model, 0);
    const GameObjectDisplayInfoRec* const shown = g_table<GameObjectDisplayInfoRec>.Find(static_cast<int32_t>(display));
    Check(shown != nullptr, "the files of the game have a %s", model);
    std::string name = shown ? shown->m_modelName : "";

    if (name.ends_with(".mdx") || name.ends_with(".MDX")) {
        name.replace(name.size() - 4, 4, ".m2");
    }

    return name;
}

/// A game object that is there with the first of what the server tells.
static Thing MakePlatform(const char* model, uint32_t low, float x, float y, float z) {
    Thing platform = MakeGameObject(700000 + low, 9000 + low, "Scene Platform", TYPE_TRANSPORT, GameObjectDisplay(model, 0), x, y, z, 0.0f);
    platform.Set(F_GAMEOBJECT_FLAGS, CGGameObjectData::FLAG_TRANSPORT);
    platform.extraFlags = OBJECT_UPDATE_FLAGS::UPDATEFLAG_TRANSPORT;
    return platform;
}

static void MakeLatePlatform(const char* model) {
    HoldBack(ModelFile(model));
    s_platform = MakePlatform(model, 1, VILLAGE[0], VILLAGE[1], PLATFORM);
}

static void CaseFloor(Script& script) {
    Place& place = g_server.player.place;
    place.x = VILLAGE[0];
    place.y = VILLAGE[1];
    place.z = VILLAGE[2];
    StepsTown(script);
    script.After(100, "a platform is made", [] {
        MakeLatePlatform("HF_Elevator_Lift");
        Update().Create(s_platform).Send();
    });
    script.After(500, "the server puts the character on it", [] {
        Go();
        Put(VILLAGE[0], VILLAGE[1], PLATFORM + 2.0f, 0);
        Forward(true);
    });
    script.After(200, "it does not go on", [] {
        Forward(false);
        Check(LoadingScreenDrawing(), "the loading screen is back while there is no floor");
    });
    StepsShown(script, "on a platform", PLATFORM);
    script.After(0, "it stopped when the loading screen came", [] {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        ClientPlace(g_server.player.guid, x, y, z);
        const float way = hypotf(x - VILLAGE[0], y - VILLAGE[1]);
        Check(way < 2.0f, "the character does not run on after the loading screen, it went %.2f yards", way);
    });
}

static void CaseTransport(Script& script) {
    script.After(100, "enter the world on a transport", [] {
        MakeLatePlatform("transportship");
        Place& place = g_server.player.place;
        place.x = VILLAGE[0];
        place.y = VILLAGE[1];
        place.z = PLATFORM + 12.0f;
        place.transport = s_platform.guid;
        place.tz = 12.0f;
        g_server.carried.insert(g_server.carried.begin(), s_platform);
        Go();
        RunLua("SelectCharacter(1) EnterWorld()");
    });
    script.When("the world shows", [] { return InWorld() && !LoadingScreenDrawing(); }, 60000, [] {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        ClientPlace(g_server.player.guid, x, y, z);
        C3Vector deck;
        float share = 1.0f;
        Log("measure: on a transport: the world shows after %.1f s, the character is at the height %.2f", s_watch.Seconds(), z);
        Check(s_watch.Seconds() * 1000.0 >= LATE, "the loading screen waited for the transport");
        Check(World::Intersect(C3Vector(x, y, z + 1.0f), C3Vector(x, y, z - 3.0f), &deck, &share, WORLD_QUERY_COLLISION_MASK, nullptr) != 0, "the transport is there");
        Check(z > PLATFORM - 1.0f, "the character did not fall");
        RunLua("Screenshot() CameraZoomOut(15)");
    });
    script.After(1500, "it stands there", [] {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        ClientPlace(g_server.player.guid, x, y, z);
        Check(z > PLATFORM - 1.0f && !LoadingScreenDrawing(), "it did not fall later either, at %.2f, and the loading screen does not come back", z);
        RunLua("Screenshot()");
    });
    script.After(300, "the picture is written", [] {});
}

static void RefuseLogout() {
    g_server.answerLogout = false;
    g_server.onSent = [](uint32_t opcode, const uint8_t*, uint32_t) {
        if (opcode == CMSG_LOGOUT_REQUEST) {
            Out().U32(1).U8(0).Send(SMSG_LOGOUT_RESPONSE);
        }
    };
}

static void CaseRefused(Script& script) {
    StepsTown(script);
    StepsTile(script, "Azeroth", "Azeroth_33_41");
    script.After(0, "the server sends it far away, and the player does not want to wait", [] {
        RefuseLogout();
        HoldBack(IRONFORGE);
        Go();
        Put(ANVIL[0], ANVIL[1], ANVIL[2], 0);
        SendLater(1500, WM_KEYDOWN, VK_ESCAPE);
    });
    StepsShown(script, "the server does not let it go", ANVIL[2]);
    script.After(0, "the server lets it go again", [] {
        const uint32_t asked = LinkSentCount(CMSG_LOGOUT_REQUEST);
        Check(asked >= 1 && asked <= 1 + LATE / 2000, "the server was asked now and then, %u times", asked);
        g_server.onSent = nullptr;
        g_server.answerLogout = true;
    });
}

/// Waits for the login screen after the player pressed Escape and the server did not let the character go.
static void StepsLeft(Script& script) {
    static uint32_t s_worldPictures;
    script.When("the player is at the login screen", [] {
        const bool isBack = AtLogin() && !LoadingScreenDrawing();
        s_worldPictures += !isBack && s_watch.Seconds() > 1.0 && InWorld() && !LoadingScreenDrawing();
        return isBack;
    }, 60000, [] {
        Check(!s_worldPictures, "the world was not shown meanwhile, %u pictures", s_worldPictures);
        const uint32_t asked = LinkSentCount(CMSG_LOGOUT_REQUEST);
        Log("measure: the login screen is there after %.1f s, the server was asked %u times", s_watch.Seconds(), asked);
        Check(asked == 3, "the server was asked three times before the player left the realm, %u times", asked);
        g_server.onSent = nullptr;
        g_server.answerLogout = true;
        std::ofstream(HOLD_FILE, std::ios::binary);
        RunLua("Screenshot()");
    });
    script.After(300, "the picture is written", [] {});
}

static void CaseAir(Script& script) {
    StepsTown(script);
    script.After(0, "the server sends it to a place without its ground, and the player does not want to wait", [] {
        RefuseLogout();
        HoldBack("World\\Maps\\Azeroth\\Azeroth_33_41.adt");
        s_watch.Start();
        Put(ANVIL[0], ANVIL[1], ANVIL[2], 0);
        SendLater(1500, WM_KEYDOWN, VK_ESCAPE);
    });
    StepsLeft(script);
}

static void CaseMap(Script& script) {
    static const char TILES[] = "World\\Maps\\Kalimdor\\Kalimdor.wdt";
    StepsTown(script);
    script.After(0, "the server sends it to another map, and the player does not want to wait", [] {
        Check(SFile::WhereIs(TILES) == Whereabouts::NotHere, "the list of the tiles is not here");
        RefuseLogout();
        HoldBack(TILES);
        s_watch.Start();
        SendLater(1500, WM_KEYDOWN, VK_ESCAPE);
        ServerChangeMap(1, VALLEY[0], VALLEY[1], VALLEY[2], 0.0f);
    });
    StepsLeft(script);
}

static C3Vector PlaceOfPlayer() {
    C3Vector place;
    ClientPlace(g_server.player.guid, place.x, place.y, place.z);
    return place;
}

/// Puts a model beside the character that is late for longer than the next steps last.
static void MakeLateNeighbour(const char* model, float x, float y, float z) {
    const std::string file = ModelFile(model);
    C3Vector low, high;
    const bool isKnown = ModelBlobQuery(file.substr(0, file.rfind('.')).c_str(), low, high) != 0;
    Log("measure: %s is late, its size is %s: %.1f %.1f %.1f to %.1f %.1f %.1f", file.c_str(), isKnown ? "known" : "not known", low.x, low.y, low.z, high.x, high.y, high.z);
    HoldBack(file);
    Update().Create(MakePlatform(model, 2, x, y, z)).Send();
}

/// The character goes on until a test is met, and the loading screen does not come back.
static void StepsOnItsWay(Script& script, const char* what, std::function<bool()> isDone) {
    script.When(what, [isDone] {
        s_watch.Picture();
        return isDone() || s_watch.screens || s_watch.Seconds() > 6.0;
    }, 20000, [what, isDone] {
        const C3Vector place = PlaceOfPlayer();
        Log("measure: %s: %u pictures, the loading screen %u times, at %.2f %.2f %.2f", what, s_watch.pictures, s_watch.screens, place.x, place.y, place.z);
        Check(isDone(), "%s: the character came there", what);
        Forward(false);
        Check(AsyncFileReadComingCount() > 0, "%s: the model beside it was still late", what);
        Check(!s_watch.screens, "%s: the loading screen did not come back", what);
        std::ofstream(HOLD_FILE, std::ios::binary);
        RunLua("Screenshot()");
    });
    script.After(300, "the picture is written", [] {});
}

/// The height of the land, or nothing there.
static std::optional<float> LandAt(float x, float y) {
    C3Vector hit;
    float share = 1.0f;
    return World::Intersect(C3Vector(x, y, 1000.0f), C3Vector(x, y, -1000.0f), &hit, &share, WORLD_QUERY_TERRAIN, nullptr) ? std::optional(hit.z) : std::nullopt;
}

static const float SLOPE_LENGTH = 10.0f;

/// The place around the village where the land goes up most evenly by 45 degrees, and the direction.
static std::optional<Place> FindSlope() {
    std::optional<Place> best;
    float bestError = 0.25f;

    for (float x = VILLAGE[0] - 500.0f; x < VILLAGE[0] + 500.0f; x += 5.0f) {
        for (float y = VILLAGE[1] - 500.0f; y < VILLAGE[1] + 500.0f; y += 5.0f) {
            const std::optional<float> start = LandAt(x, y);

            for (float facing = 0.0f; start && facing < 6.2f; facing += 0.785398f) {
                float before = *start;
                float error = 0.0f;

                for (float way = 2.0f; way <= SLOPE_LENGTH && error < bestError; way += 2.0f) {
                    const std::optional<float> land = LandAt(x + cosf(facing) * way, y + sinf(facing) * way);
                    error = land ? std::max(error, fabsf((*land - before) / 2.0f - 1.0f)) : 1.0f;
                    before = land.value_or(before);
                }

                // It is level to the sides, or one slides down there, and nothing stands in the way.
                for (float way = 0.0f; way <= SLOPE_LENGTH && error < bestError; way += 2.0f) {
                    const float ahead = x + cosf(facing) * way, side = y + sinf(facing) * way;
                    const std::optional<float> left = LandAt(ahead - sinf(facing), side + cosf(facing));
                    const std::optional<float> right = LandAt(ahead + sinf(facing), side - cosf(facing));
                    error = left && right ? std::max(error, fabsf(*left - *right) / 2.0f) : 1.0f;
                }

                C3Vector hit;
                float share = 1.0f;

                if (error < bestError && !World::Intersect(C3Vector(x, y, *start + 1.5f), C3Vector(x + cosf(facing) * SLOPE_LENGTH, y + sinf(facing) * SLOPE_LENGTH, before + 1.5f), &hit, &share, WORLD_QUERY_COLLISION_MASK, nullptr)) {
                    bestError = error;
                    best.emplace();
                    best->x = x;
                    best->y = y;
                    best->z = *start;
                    best->facing = facing;
                }
            }
        }
    }

    if (best) {
        Log("measure: the slope at %.1f %.1f %.1f in the direction %.2f is 45 degrees, wrong by %.2f yards a yard at most", best->x, best->y, best->z, best->facing, bestError);
    }

    return best;
}

static void StepsVillage(Script& script) {
    Place& place = g_server.player.place;
    place.x = VILLAGE[0];
    place.y = VILLAGE[1];
    place.z = VILLAGE[2];
    place.facing = 0.0f;
    StepsTown(script);
}

static void CaseSlope(Script& script) {
    static float s_start;
    StepsVillage(script);
    script.After(100, "it is put below a slope", [] {
        const std::optional<Place> slope = FindSlope();
        Check(slope.has_value(), "there is a slope near the village");

        if (slope) {
            g_server.player.place.facing = slope->facing;
            Put(slope->x, slope->y, slope->z + 0.1f, 0);
        }
    });
    script.When("all is here", [] { return InWorld() && !LoadingScreenDrawing() && !AsyncFileReadComingCount(); }, 60000);
    script.After(1000, "a model beside it is late", [] {
        const Place& place = g_server.player.place;
        MakeLateNeighbour("HF_Elevator_Lift", place.x - cosf(place.facing) * 30.0f, place.y - sinf(place.facing) * 30.0f, place.z);
        Out().Packed(g_server.player.guid).U32(1).U8(0).F32(14.0f).Send(SMSG_FORCE_RUN_SPEED_CHANGE);
    });
    script.After(500, "it goes up", [] {
        s_start = PlaceOfPlayer().z;
        s_watch.Start();
        Forward(true);
    });
    StepsOnItsWay(script, "up a slope", [] { return PlaceOfPlayer().z > s_start + SLOPE_LENGTH * 0.7f; });
}

/// The model that is there, and the one that is late: they are as large as each other.
static const char LIFT[] = "HF_Elevator_Lift_02";
static const char LATE_LIFT[] = "HF_Elevator_Lift.m";
static const float SIDE = 20.0f;

/// The way from the middle of the platform to an edge without a railing.
static float FindWayOut() {
    static World::FacetData s_facets;

    for (float facing = 0.0f; facing < 6.2f; facing += 0.392699f) {
        uint32_t walls = 0;

        // What a body walks through, above what it steps over.
        for (float way = 1.0f; way < SIDE; way += 1.0f) {
            const C3Vector place(VILLAGE[0] + cosf(facing) * way, VILLAGE[1] + sinf(facing) * way, PLATFORM);
            CAaBox box(C3Vector(place.x - 0.5f, place.y - 0.5f, place.z + 0.7f), C3Vector(place.x + 0.5f, place.y + 0.5f, place.z + 1.8f));
            World::GetFacets(&box, &s_facets, WORLD_QUERY_COLLISION_MASK, nullptr);
            walls += s_facets.facets.Count();
        }

        if (!walls) {
            Log("measure: the way down is in the direction %.2f", facing);
            return facing;
        }
    }

    Check(false, "the platform has an edge without a railing");
    return 0.0f;
}

/// Puts the character on a platform high in the air that is there.
static void StepsOnPlatform(Script& script) {
    StepsVillage(script);
    script.After(100, "a platform is made", [] {
        // One that carries nobody: who stands on a transport is held for that one only.
        s_platform = MakeGameObject(700001, 9001, "Scene Platform", TYPE_GENERIC, GameObjectDisplay(LIFT, 0), VILLAGE[0], VILLAGE[1], PLATFORM, 0.0f);
        Update().Create(s_platform).Send();
    });
    script.When("it is here", [] { return !AsyncFileReadComingCount() && !LoadingScreenDrawing(); }, 60000);
    script.After(1000, "the character is put on it", [] {
        g_server.player.place.facing = FindWayOut();
        Put(VILLAGE[0], VILLAGE[1], PLATFORM + 5.0f, 0);
    });
    script.After(2000, "it stands there", [] {
        Log("measure: it stands on the platform at %.2f", PlaceOfPlayer().z);
        Check(PlaceOfPlayer().z > PLATFORM - 4.0f, "it stands on the platform");
    });
}

static void StepsDown(Script& script, bool isJump) {
    StepsOnPlatform(script);
    script.After(0, "a model behind it is late", [] {
        const float facing = g_server.player.place.facing;
        MakeLateNeighbour(LATE_LIFT, VILLAGE[0] - cosf(facing) * SIDE, VILLAGE[1] - sinf(facing) * SIDE, PLATFORM);
    });
    script.After(500, "it runs", [isJump] {
        s_watch.Start();
        Forward(true);

        if (isJump) {
            RunLua("JumpOrAscendStart()");
        }
    });
    // It may land on a roof or in a tree.
    StepsOnItsWay(script, isJump ? "a jump into the depth" : "over an edge", [] { return PlaceOfPlayer().z < PLATFORM - 40.0f; });
}

static void CaseLedge(Script& script) {
    StepsDown(script, false);
}

static void CaseJump(Script& script) {
    StepsDown(script, true);
}

static void CaseBridge(Script& script) {
    static float s_height;
    StepsOnPlatform(script);
    script.After(0, "the bridge beside it is late", [] {
        const float facing = g_server.player.place.facing;
        s_height = PlaceOfPlayer().z;
        MakeLateNeighbour(LATE_LIFT, VILLAGE[0] + cosf(facing) * SIDE / 2.0f, VILLAGE[1] + sinf(facing) * SIDE / 2.0f, PLATFORM);
    });
    script.After(500, "it runs", [] {
        s_watch.Start();
        Forward(true);
    });
    script.When("it is at the edge", [] {
        s_watch.Picture();
        return s_watch.screens || PlaceOfPlayer().z < s_height - 4.0f;
    }, 20000, [] {
        Forward(false);
        // The edge is a ramp.
        Check(s_watch.screens == 1 && PlaceOfPlayer().z > s_height - 3.0f, "the loading screen comes before the character falls, at %.2f", PlaceOfPlayer().z);
        s_height = PlaceOfPlayer().z;
        Go();
    });
    script.When("the world shows", [] { return InWorld() && !LoadingScreenDrawing(); }, 60000, [] {
        Log("measure: at a bridge: the world shows after %.1f s, the character is at the height %.2f", s_watch.Seconds(), PlaceOfPlayer().z);
        Check(s_watch.Seconds() * 1000.0 >= LATE - 500, "it waited for the bridge");
        RunLua("Screenshot() CameraZoomOut(15)");
    });
    script.After(1500, "it stands there", [] {
        Check(PlaceOfPlayer().z > s_height - 1.0f && !LoadingScreenDrawing(), "it did not fall, at %.2f", PlaceOfPlayer().z);
        RunLua("Screenshot()");
    });
    script.After(300, "the picture is written", [] {});
}

static void CaseFilm(Script& script) {
    script.After(100, "enter the world with a film", [] {
        g_server.onPlayerLogin = [] {
            Out().U32(g_table<ChrRacesRec>.Find(1)->m_cinematicSequenceID).Send(SMSG_TRIGGER_CINEMATIC);
            ServerSendLogin();
        };
        EnterWorld();
    });
    script.When("the film plays", [] { return InWorld() && !LoadingScreenDrawing() && CGGameUI::m_inCinematic && CGWorldFrame::GetActiveCamera()->IsModelCameraLoaded(); }, 120000);
    script.After(3000, "the player skips it", [] {
        const C3Vector eye = CGWorldFrame::GetActiveCamera()->m_position;
        Log("measure: the film shows the world from %.0f %.0f %.0f", eye.x, eye.y, eye.z);
        Check(CGGameUI::m_inCinematic && (eye.x || eye.y), "the film goes on, from a place of the world");
        RunLua("Screenshot() StopCinematic()");
    });
    script.When("the film is over", [] { return !CGGameUI::m_inCinematic && !LoadingScreenDrawing(); }, 60000, [] {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        ClientPlace(g_server.player.guid, x, y, z);
        Check(!GroundArrival::IsGroundMissing(C3Vector(x, y, z), GroundArrival::Lack::NotMade) && fabsf(z - TOWN[2]) < 4.0f, "the character stands on its ground after the film");
    });
    script.After(3000, "the world is no longer dark", [] { RunLua("Screenshot()"); });
    script.After(300, "the picture is written", [] {});
}

static bool StepsOfCase(Script& script, const std::string& name) {
    static const std::map<std::string, void (*)(Script&)> CASES = {
        { "building", CaseBuilding }, { "floor", CaseFloor }, { "transport", CaseTransport }, { "refused", CaseRefused }, { "film", CaseFilm }, { "air", CaseAir },
        { "map", CaseMap },           { "slope", CaseSlope }, { "ledge", CaseLedge },         { "jump", CaseJump },       { "bridge", CaseBridge },
    };
    const auto found = CASES.find(name);

    if (found == CASES.end()) {
        return false;
    }

    script.After(0, "watch the pictures", [] { StallWatch::Get().Start(static_cast<uint32_t>(atoi(Option("stall", "100")))); });
    found->second(script);
    script.After(0, "watch no more", [] { StallWatch::Get().Stop(); });

    // These end at the login screen.
    if (name != "air" && name != "map") {
        StepsLogout(script);
    }

    StepsQuit(script);
    return true;
}

static void SceneArrival(Script& script) {
    const float speed = strtof(Option("speed", "100"), nullptr);
    const uint32_t flight = static_cast<uint32_t>(atoi(Option("fly", "30000")));
    const uint32_t escape = static_cast<uint32_t>(atoi(Option("escape", "0")));
    BuildPlayer(0, 1519, TOWN[0], TOWN[1], TOWN[2], TOWN[3]);
    StepsLogin(script);
    script.When("the character list is there: the player moves the mouse", AtCharacterList, 60000, MoveMouse);

    if (const std::string name = Option("case", ""); !name.empty()) {
        Check(StepsOfCase(script, name), "the scene knows the case %s", name.c_str());
        return;
    }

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
