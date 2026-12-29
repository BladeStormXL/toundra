#include "tools/scripted-world/ScriptedWorld.h"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "engine/math/C3Vector.h"
#include "engine/ui/frames/CLayoutFrame.h"
#include "game/entities/game-objects/GameObjectDef.h"
#include "game/entities/movement/Movement.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/objects/WGUID.h"
#include "game/entities/units/Types.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitCombat_C.h"
#include "game/entities/units/UnitNamePlate.h"
#include "game/entities/units/UnitState.h"
#include "game/ui/world-overlay/NamePlateFrame.h"
#include "game/world/map/CMap.h"
#include "tools/scripted-world/Fields.h"

// Scene "crowd-load": what a crowd costs. A third are players in armour, the others creatures; half of them fight in pairs,
// blow for blow, the other half run to and fro, the players by their own keys and the creatures on the paths of the server;
// each has ten auras, and those that are enemies have their plate.
// `-crowd <n>` says how many, 100 without it. The times go to the log. The trace says at each tick where all of them and their
// plates are, to the last bit: it is the same whatever the number of threads. With some hundreds a few still slide off what they
// stand on when the clock is set: compare two runs whose models were read at the same frame, which the log says.

static ArgumentEntry s_crowdArgument("crowd");

static const float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };
static const uint32_t DISPLAYS[] = { 13, 15, 16, 17, 19, 21, 26, 31 };
static const uint32_t FACTION_MONSTER = 14;
static const uint32_t FACTION_FRIENDLY = 35;
static const uint32_t AURAS = 10;
static const uint32_t TICK_MS = 100;
/// A blow of each fighter in that many ticks, and a run of each runner.
static const uint32_t TICKS_OF_A_BLOW = 15;
static const uint32_t TICKS_OF_A_RUN = 20;
/// A player covers its way at 7 yards a second and then lets go of the key.
static const uint32_t TICKS_OF_A_PLAYER_RUN = 17;
static const float WAY_OF_A_PLAYER = 7.0f * 0.001f * TICKS_OF_A_PLAYER_RUN * TICK_MS;
static const float WAY_OF_A_CREATURE = 6.0f;

/** One of the crowd: where it stands, and for a runner where it goes and comes back from. */
struct Member {
    Thing thing;
    C3Vector here;
    C3Vector there;
};

static std::vector<Member> s_crowd;
static uint32_t s_tick;
static uint32_t s_spline;

static C3Vector OnGround(float front, float side) {
    C3Vector spot;
    spot.x = PLACE[0] + front * cosf(PLACE[3]) - side * sinf(PLACE[3]);
    spot.y = PLACE[1] + front * sinf(PLACE[3]) + side * cosf(PLACE[3]);
    spot.z = PLACE[2];
    float height = 0.0f;

    if (CMap::QueryHeight({ spot.x, spot.y, PLACE[2] + 3.0f }, 50.0f, &height)) {
        spot.z = height;
    }

    return spot;
}

static bool IsFighter(uint32_t i) {
    return i / 2 % 2 == 0;
}

static bool IsPlayer(uint32_t i) {
    return i % 3 == 0;
}

static Thing MakeMember(uint32_t i, const C3Vector& at, float facing) {
    char name[32];
    snprintf(name, sizeof(name), "Crowd %03u", i);
    Thing thing;

    if (IsPlayer(i)) {
        thing = MakePlayer(6500 + i, name, at.x, at.y, at.z, facing);

        for (uint16_t slot = 0; slot < 19; slot++) {
            const uint16_t field = static_cast<uint16_t>(F_PLAYER_VISIBLE_ITEM_1 + 2 * slot);
            thing.Set(field, g_server.player.Get(field));
        }
    } else {
        const uint32_t entry = 930000 + i;
        const uint32_t display = DISPLAYS[i % std::size(DISPLAYS)];
        g_server.creatures[entry] = { name, "", 7, display };
        thing = MakeUnit(entry, 9000 + i, name, at.x, at.y, at.z, facing);
        thing.Set(F_UNIT_DISPLAYID, display).Set(F_UNIT_NATIVEDISPLAYID, display);
        thing.Set(F_UNIT_FACTIONTEMPLATE, i % 4 == 3 ? FACTION_FRIENDLY : FACTION_MONSTER);
    }

    return thing;
}

/** Solid things among them, one for eight: every other one stands in the way of a runner. */
static void MakeThings(uint32_t count) {
    const uint32_t entry = 940000;
    const uint32_t display = GameObjectDisplay("mailbox", 0);
    Check(display != 0, "no mailbox to put in the way");
    Update update;

    for (uint32_t i = 2; i < count; i += 8) {
        const Member& member = s_crowd[i];
        const float share = i / 8 % 2 ? 0.5f : -0.3f;
        const float x = member.here.x + share * (member.there.x - member.here.x);
        const float y = member.here.y + share * (member.there.y - member.here.y);
        update.Create(MakeGameObject(entry, 7000 + i, "Crowd Mailbox", TYPE_GENERIC, display, x, y, member.here.z, PLACE[3]));
    }

    update.Send();
}

static void MakeCrowd(uint32_t count) {
    s_crowd.clear();
    s_crowd.reserve(count);
    const uint32_t row = static_cast<uint32_t>(ceilf(sqrtf(static_cast<float>(count))));

    for (uint32_t first = 0; first < count; first += 50) {
        Update update;

        for (uint32_t i = first; i < count && i < first + 50; i++) {
            const float front = 6.0f + 1.8f * static_cast<float>(i / row);
            const float side = 1.8f * (static_cast<float>(i % row) - 0.5f * static_cast<float>(row));
            const C3Vector here = OnGround(front, side);
            const C3Vector there = OnGround(front + (IsPlayer(i) ? WAY_OF_A_PLAYER : WAY_OF_A_CREATURE), side);
            // The two of a pair stand side by side and look at each other.
            const float facing = PLACE[3] + (i % 2 ? -1.5708f : 1.5708f);
            s_crowd.push_back({ MakeMember(i, here, facing), here, there });
            update.Create(s_crowd.back().thing);
        }

        update.Send();
    }

    MakeThings(count);
}

static void GiveAuras() {
    std::vector<AuraSlot> auras;

    for (uint32_t i = 0; i < AURAS; i++) {
        // Power Word: Fortitude and the ranks after it: plain buffs any unit may carry.
        static const uint32_t spells[] = { 1243, 1244, 1245, 2791, 10937, 10938, 1126, 5232, 6756, 5234 };
        auras.push_back({ static_cast<uint8_t>(i), spells[i], 0x1F, 80, 1, g_server.player.guid, 3600000 });
    }

    for (const Member& member : s_crowd) {
        SendAuras(member.thing.guid, auras, true);
    }
}

static void StartFights() {
    for (uint32_t i = 0; i + 1 < s_crowd.size(); i += 2) {
        if (IsFighter(i)) {
            SendAttackStart(s_crowd[i].thing.guid, s_crowd[i + 1].thing.guid);
            SendAttackStart(s_crowd[i + 1].thing.guid, s_crowd[i].thing.guid);
        }
    }
}

static void Run(uint32_t i) {
    const Member& member = s_crowd[i];
    const uint32_t tick = (s_tick + i) % TICKS_OF_A_RUN;
    const bool goes = (s_tick + i) / TICKS_OF_A_RUN % 2 == 0;
    const C3Vector& from = goes ? member.here : member.there;
    const C3Vector& to = goes ? member.there : member.here;

    if (IsPlayer(i)) {
        const float facing = PLACE[3] + (goes ? 0.0f : 3.1415927f);

        if (tick == 0) {
            SendPlayerMove(MSG_MOVE_START_FORWARD, member.thing, MOVEMENTFLAG_FORWARD, from.x, from.y, from.z, facing);
        } else if (tick == TICKS_OF_A_PLAYER_RUN) {
            SendPlayerMove(MSG_MOVE_STOP, member.thing, MOVEMENTFLAG_NONE, to.x, to.y, to.z, facing);
        }
    } else if (tick == 0) {
        SendMonsterMove(member.thing, from.x, from.y, from.z, to.x, to.y, to.z, TICKS_OF_A_RUN * TICK_MS - 200, ++s_spline);
    }
}

static void Tick() {
    s_tick++;

    for (uint32_t i = 0; i < s_crowd.size(); i++) {
        const Member& member = s_crowd[i];

        if (IsFighter(i)) {
            const uint32_t other = i ^ 1;

            if ((s_tick + i) % TICKS_OF_A_BLOW == 0 && other < s_crowd.size()) {
                SendSwing(member.thing.guid, s_crowd[other].thing.guid, HIT_INFO_FLAGS::HIT_INFO_FLAG_AFFECTS_VICTIM, 100 + i, VS_WOUND);
            }
        } else {
            Run(i);
        }
    }
}

/** One number of all the values it was given, bit for bit and in their order. */
class Fingerprint {
    public:
    void Add(uint32_t value) {
        this->m_value = (this->m_value ^ value) * 0x100000001B3ull;
    }

    void Add(float value) {
        this->Add(std::bit_cast<uint32_t>(value));
    }

    void Add(const C3Vector& value) {
        this->Add(value.x);
        this->Add(value.y);
        this->Add(value.z);
    }

    unsigned long long Value() const { return this->m_value; }

    private:
    uint64_t m_value = 0xCBF29CE484222325ull;
};

static void TraceCrowd() {
    Fingerprint places;
    Fingerprint plates;
    uint32_t plateCount = 0;

    for (const Member& member : s_crowd) {
        const Unit unit = Unit::Find(WOWGUID{ member.thing.guid });

        if (!unit) {
            continue;
        }

        const CMovement_C& movement = *unit.State().m_movement;
        places.Add(movement.m_position);
        places.Add(movement.GetRawFacing());
        places.Add(movement.m_groundNormal);
        places.Add(movement.m_flags);
        places.Add(movement.m_fallTimeMs);
        places.Add(static_cast<uint32_t>(unit.State().m_steps.m_terrainTypeId));

        if (const CGNamePlateFrame* plate = Units::GetNamePlateFrame(unit)) {
            plateCount++;
            plates.Add(plate->m_rect.minX);
            plates.Add(plate->m_rect.minY);
            plates.Add(plate->m_rect.maxX);
            plates.Add(plate->m_rect.maxY);
            plates.Add(plate->m_layoutDepth);
        }
    }

    Trace("tick %u: places %016llX, %u plates %016llX", s_tick, places.Value(), plateCount, plates.Value());
}

static void Ticks(Script& script, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        script.After(TICK_MS, "they fight and run", [] {
            TraceCrowd();
            Tick();
        });
    }
}

static bool CrowdLoaded() {
    for (const Member& member : s_crowd) {
        if (!ClientModelLoaded(member.thing.guid)) {
            return false;
        }
    }

    return true;
}

static void SceneCrowdLoad(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    StepsEnterWorld(script);
    script.After(3000, "the crowd arrives", [] {
        RunLua("CloseAllWindows() SetCVar('nameplateShowEnemies', 1) SetCVar('cameraDistanceMaxFactor', 2) CameraZoomOut(30)");
        MakeCrowd(static_cast<uint32_t>(strtoul(Option("crowd", "100"), nullptr, 10)));
    });
    script.When("their models are read", CrowdLoaded, 120000);
    // How long the models took is not the same in two runs: from here on the clock is.
    script.After(1000, "the clock is set", [] {
        Check(ClockAlign(200000), "the clock was before 200 s");
    });
    script.After(1000, "auras, and the fights begin", [] {
        GiveAuras();
        StartFights();
    });
    Ticks(script, 50);
    script.After(0, "the frames are counted", [] {
        FramesStart();
    });
    Ticks(script, 100);
    script.After(0, "counted", [] {
        FramesEnd("a frame with a crowd that fights and runs");
    });
    StepsLogout(script);
    StepsQuit(script);
}

static SceneEntry s_crowdLoad("crowd-load", "-crowd <n> units (100), players and creatures, that fight, run, carry auras and plates: the time of a frame, in the log", SceneCrowdLoad);
