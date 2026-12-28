#include "tools/scripted-world/ScriptedWorld.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>
#include "engine/math/C3Vector.h"
#include "game/data/Tables.h"
#include "game/data/dbc/DBClient.h"
#include "game/data/records/SpellRangeRec.h"
#include "game/data/records/SpellRec.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/movement/Movement.h"
#include "game/entities/players/Player.h"
#include "game/entities/players/PlayerCombat.h"
#include "game/entities/players/PlayerState.h"
#include "game/entities/units/UnitFight.h"
#include "game/extensions/Common.h"
#include "game/network/Types.h"
#include "game/spells/Spell_C.h"
#include "game/ui/framework/GameUI.h"
#include "game/ui/input/InputControl.h"
#include "game/ui/input/Types.h"
#include "tools/scripted-world/ChangedRows.h"
#include "tools/scripted-world/Fields.h"

// Scene "auto-attack": a character who knows Auto Shot fights a creature that is moved around it, by the presses and the
// keys of a player. Written for each moment: what the client asked the server for and the events of the auto repeat, in
// their order, then the state it is in. The first walk was written down with the client as it was before the attack policies:
// without one, and once one was taken away, the client does the very same.
// It lasts four and a half minutes of the clock: play it with -pace 0.

static const float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };

enum : int32_t {
    SPELL_AUTO_SHOT = 75,
    SPELL_SERPENT_STING = 1978,
    SPELL_RAPTOR_STRIKE = 2973,
    SPELL_ATTACK = 6603,
    SPELL_DEATH_GRIP = 49576, // asks for the blows once it went
};

/** What the player does, or the server, and what the client must have done 900 ms later. */
struct AttackMoment {
    const char* text;
    std::function<void()> action;
    const char* expected;
};

static Thing s_enemy, s_other;
static std::string s_done;
static size_t s_eventsRead;
static uint32_t s_spline;
static uint32_t s_alignments;

// ---- What the client does

static void Note(const std::string& word) {
    s_done += (s_done.empty() ? "" : " ") + word;
}

static void NoteEvents() {
    std::string events;

    if (LuaGlobal("AA_EVENTS", events) && events.size() > s_eventsRead) {
        s_done += (s_done.empty() ? "" : " ") + events.substr(s_eventsRead, events.size() - s_eventsRead - 1);
        s_eventsRead = events.size();
    }
}

// The server believes the client: a fight starts and ends when it is asked to, a shot of a spell goes at once, and Auto Shot
// is held as the server holds it.
static void OnSent(uint32_t opcode, const uint8_t* data, uint32_t size) {
    In in(data, size);

    switch (opcode) {
        case CMSG_ATTACK_SWING:
            NoteEvents();
            Note("swing");
            SendAttackStart(g_server.player.guid, in.Get<uint64_t>());
            break;

        case CMSG_ATTACK_STOP:
            NoteEvents();
            Note("stop");
            SendAttackStop(g_server.player.guid, CGGameUI::m_lockedTarget.m_guid, false);
            break;

        case CMSG_CAST_SPELL: {
            const uint8_t count = in.Get<uint8_t>();
            const uint32_t spell = in.Get<uint32_t>();
            NoteEvents();
            Note("cast:" + std::to_string(spell));

            if (spell == SPELL_SERPENT_STING || spell == SPELL_DEATH_GRIP) {
                SendGoAt(g_server.player.guid, count, spell, { CGGameUI::m_lockedTarget.m_guid }, {}, nullptr, ClockNow());
            }

            break;
        }

        case CMSG_CANCEL_CAST:
            in.Get<uint8_t>();
            NoteEvents();
            Note("cancel:" + std::to_string(in.Get<uint32_t>()));
            break;

        case CMSG_CANCEL_MOUNT_AURA:
            NoteEvents();
            Note("dismount");
            break;

        case CMSG_CANCEL_AUTO_REPEAT_SPELL:
            NoteEvents();
            Note("cancel-repeat");
            break;
    }
}

static std::string State() {
    const Player player = ClntObjMgrGetActivePlayerObj();
    const uint32_t flags = player.State().m_combatMode.m_combatModeFlags;
    std::string state = "|";
    state += flags & COMBAT_MODE_FLAGS::COMBAT_MODE_AUTO_COMBAT ? " fights" : "";
    state += flags & COMBAT_MODE_FLAGS::COMBAT_MODE_AUTO_RANGED ? " ranged" : "";
    state += flags & COMBAT_MODE_FLAGS::COMBAT_MODE_EXIT_WHEN_NOT_REPEATING ? " while-repeating" : "";
    state += Spell_C_GetAutoRangedCombatSpell() ? " to-shoot" : "";
    state += Spell_C_GetAutoRepeatingSpell() ? " shoots" : "";
    state += Units::IsInMelee(player) ? " swings" : "";
    return state;
}

static void Play(Script& script, const char* walk, const std::vector<AttackMoment>& moments) {
    for (const AttackMoment& moment : moments) {
        script.After(100, moment.text, [moment] {
            NoteEvents();
            s_done.clear();
            moment.action();
        });
        script.After(900, "and then", [walk, moment] {
            NoteEvents();
            const std::string now = s_done + (s_done.empty() ? "" : " ") + State();
            Trace("%s, %s: %s", walk, moment.text, now.c_str());
            Check(now == moment.expected, "%s, %s: as written down (%s)", walk, moment.text, moment.expected);
        });
    }
}

// ---- What the player and the server do

/// The creature is this far from the character: in front of it, or behind it.
static void Bring(const Thing& creature, float distance, bool behind = false) {
    float x, y, z, fromX, fromY, fromZ;
    ClientPlace(g_server.player.guid, x, y, z);
    ClientPlace(creature.guid, fromX, fromY, fromZ);
    const C3Vector ahead = ClntObjMgrGetActivePlayerObj().State().m_movement->GetDirection();
    const float length = sqrtf(ahead.x * ahead.x + ahead.y * ahead.y) * (behind ? -1.0f : 1.0f);
    SendMonsterMove(creature, fromX, fromY, fromZ, x + ahead.x / length * distance, y + ahead.y / length * distance, z, 10, ++s_spline);
}

static std::function<void()> At(float distance, bool behind = false) {
    return [distance, behind] { Bring(s_enemy, distance, behind); };
}

/// The creature is this far from the character, at this angle from where the character looks, to the left.
static void Put(const Thing& creature, float distance, float angle) {
    float x, y, z, fromX, fromY, fromZ;
    ClientPlace(g_server.player.guid, x, y, z);
    ClientPlace(creature.guid, fromX, fromY, fromZ);
    angle += ClntObjMgrGetActivePlayerObj().State().m_movement->GetFacing();
    SendMonsterMove(creature, fromX, fromY, fromZ, x + cosf(angle) * distance, y + sinf(angle) * distance, z, 10, ++s_spline);
}

static void Ride(uint32_t display) {
    g_server.player.Set(F_UNIT_MOUNTDISPLAYID, display);
    Update().Values(g_server.player, { F_UNIT_MOUNTDISPLAYID }).Send();
}

static std::function<void()> Lua(const char* source) {
    return [source] { RunLua(source); };
}

/// A press on the button of a spell, by its name in the language of the data; `!` never stops one that repeats.
static std::function<void()> Press(int32_t spell, const char* before = "") {
    return [spell, before] { RunLua((std::string(before) + "CastSpellByName((GetSpellInfo(" + std::to_string(spell) + ")))").c_str()); };
}

static std::function<void()> Key(uint32_t bit, bool down) {
    return [bit, down] { CGInputControl::GetActive()->ToggleControlBit(bit, down, ClockNow(), 0); };
}

static std::function<void()> Both(std::function<void()> first, std::function<void()> second) {
    return [first, second] { first(); second(); };
}

static SpellRangeRec& RangeOfShots() {
    return RowToChange<SpellRangeRec>(g_spellDB.GetRecord(SPELL_AUTO_SHOT)->m_rangeIndex);
}

/// A dead zone of three yards past the reach of a blow, or no least distance at all.
static void SetLeastRange(bool some) {
    RangeOfShots().m_rangeMin[0] = some ? 3.0f : 0.0f;
    RangeOfShots().m_flags = some ? SPELL_RANGE_FLAG_RANGED : 0;
}

// Two walks have the same frames: the clock is set to the same place in their pattern. Before five minutes, when a
// character left alone sits down.
static void Align(Script& script) {
    script.After(3000, "the clock is set", [] {
        const uint32_t time = 60000 + 158000 * s_alignments++;
        Check(ClockAlign(time), "the clock was before %u ms", time);
        s_done.clear();
    });
}

static void StockWalk(Script& script, const char* walk) {
    script.After(500, "the creatures stand in front of the character", [] {
        Bring(s_enemy, 20.0f);
        Bring(s_other, 25.0f);
    });
    Align(script);
    Play(script, walk, {
        { "the enemy is chosen", [] { CGGameUI::Target(WOWGUID{ s_enemy.guid }); }, "|" },
        { "Auto Shot at range", Press(SPELL_AUTO_SHOT), "on cast:75 | fights ranged to-shoot shoots" },
        { "the enemy comes", At(3.0f), "swing cancel-repeat off | fights swings" },
        { "into the dead zone", At(6.5f), "| fights swings" },
        { "away", At(20.0f), "stop on cast:75 stop | fights ranged to-shoot shoots" },
        { "into the dead zone, shooting", At(6.5f), "| fights ranged to-shoot shoots" },
        { "it comes again", At(3.0f), "swing cancel-repeat off | fights swings" },
        { "away while the character runs", Both(At(18.0f), Key(INPUT_MOVE_PLAYER_FORWARD_KEY, true)), "stop on | fights ranged to-shoot" },
        { "the character stops", Key(INPUT_MOVE_PLAYER_FORWARD_KEY, false), "cast:75 | fights ranged to-shoot shoots" },
        { "the character runs and shoots", Key(INPUT_MOVE_PLAYER_BACKWARD_KEY, true), "| fights ranged to-shoot shoots" },
        { "and stops", Key(INPUT_MOVE_PLAYER_BACKWARD_KEY, false), "| fights ranged to-shoot shoots" },
        { "it comes before a turn", At(3.0f), "swing cancel-repeat off | fights swings" },
        { "away while the character turns", Both(At(15.0f), Key(INPUT_TURN_PLAYER_LEFT_KEY, true)), "stop on | fights ranged to-shoot" },
        { "it turns back", Both(Key(INPUT_TURN_PLAYER_LEFT_KEY, false), Key(INPUT_TURN_PLAYER_RIGHT_KEY, true)), "| fights ranged to-shoot" },
        { "the turn ends", Key(INPUT_TURN_PLAYER_RIGHT_KEY, false), "cast:75 | fights ranged to-shoot shoots" },
        { "it comes before a side step", At(3.0f), "swing cancel-repeat off | fights swings" },
        { "away while the character steps aside", Both(At(15.0f), Key(INPUT_STRAFE_PLAYER_LEFT_KEY, true)), "stop on | fights ranged to-shoot" },
        { "the side step ends", Key(INPUT_STRAFE_PLAYER_LEFT_KEY, false), "cast:75 | fights ranged to-shoot shoots" },
        { "the server ends the repeat", [] { Out().Packed(g_server.player.guid).Send(SMSG_CANCEL_AUTO_REPEAT); }, "cast:75 | fights ranged to-shoot shoots" },
        { "Auto Shot stopped", Press(SPELL_AUTO_SHOT), "cancel-repeat off |" },
        { "too far", At(45.0f), "|" },
        { "Auto Shot too far", Press(SPELL_AUTO_SHOT), "on | fights ranged to-shoot" },
        { "in range", At(20.0f), "cast:75 | fights ranged to-shoot shoots" },
        { "a stop by a script", Lua("StopAttack()"), "cancel-repeat off |" },
        { "behind", At(15.0f, true), "|" },
        { "Auto Shot behind", Press(SPELL_AUTO_SHOT), "on | fights ranged to-shoot" },
        { "in front", At(20.0f), "swing off stop on cast:75 stop | fights ranged to-shoot shoots" },
        { "a stop before the dead zone", Lua("StopAttack()"), "cancel-repeat off |" },
        { "to the dead zone", At(6.5f), "|" },
        { "Auto Shot in the dead zone", Press(SPELL_AUTO_SHOT), "on error | fights ranged to-shoot" },
        { "and once more", Press(SPELL_AUTO_SHOT), "off |" },
        { "to contact", At(3.0f), "|" },
        { "Attack at contact", Press(SPELL_ATTACK), "swing | fights swings" },
        { "Auto Shot at contact, swinging", Press(SPELL_AUTO_SHOT), "stop |" },
        { "Auto Shot at contact", Press(SPELL_AUTO_SHOT), "swing | fights swings" },
        { "Attack at contact, swinging", Press(SPELL_ATTACK), "stop |" },
        { "to range", At(20.0f), "|" },
        { "Attack at range", Press(SPELL_ATTACK), "on cast:75 | fights ranged to-shoot shoots" },
        { "a script asks to attack", Lua("AttackTarget()"), "cancel-repeat off |" },
        { "a script starts an attack", Lua("StartAttack()"), "on cast:75 | fights ranged to-shoot shoots" },
        { "the casting is stopped", Lua("SpellStopCasting()"), "cancel-repeat off |" },
        { "a right click at range", Lua("InteractUnit('target')"), "on cast:75 | fights ranged to-shoot shoots" },
        { "it comes after a right click", At(3.0f), "swing cancel-repeat off | fights swings" },
        { "a right click at contact", Lua("InteractUnit('target')"), "| fights swings" },
        { "a blow at contact", Press(SPELL_RAPTOR_STRIKE), "cast:2973 | fights swings" },
        { "away with a blow waiting", At(20.0f), "stop cancel:2973 on cast:75 stop | fights ranged to-shoot shoots" },
        { "another enemy", [] { CGGameUI::Target(WOWGUID{ s_other.guid }); }, "cancel-repeat off on cast:75 | fights ranged to-shoot shoots" },
        { "the first again", [] { CGGameUI::Target(WOWGUID{ s_enemy.guid }); }, "cancel-repeat off on cast:75 | fights ranged to-shoot shoots" },
        { "the attack is stopped", Lua("StopAttack()"), "cancel-repeat off |" },
        { "a shot of a spell", Press(SPELL_SERPENT_STING), "cast:1978 on cast:75 | fights ranged to-shoot shoots" },
        { "the server ends the fight", [] { Out().Send(SMSG_CANCEL_COMBAT); }, "cancel-repeat off |" },
        { "a script that is not trusted", Lua("forceinsecure() AttackTarget()"), "|" },
        { "the character runs", Key(INPUT_MOVE_PLAYER_BACKWARD_KEY, true), "|" },
        { "Auto Shot on the run", Press(SPELL_AUTO_SHOT), "on | fights ranged to-shoot" },
        { "Auto Shot on the run, stopped", Press(SPELL_AUTO_SHOT), "off |" },
        { "Auto Shot on the run, never off", Lua("CastSpellByName('!' .. (GetSpellInfo(75)))"), "cast:75 on | fights ranged shoots" },
        { "it stops running", Key(INPUT_MOVE_PLAYER_BACKWARD_KEY, false), "| fights ranged shoots" },
        { "no switch by the distance", Lua("SetCVar('autoRangedCombat', 0)"), "| fights ranged shoots" },
        { "it comes to no switch", At(3.0f), "| fights ranged shoots" },
        { "away from no switch", At(20.0f), "| fights ranged shoots" },
        { "Attack from afar", Press(SPELL_ATTACK), "| shoots" },
        { "Attack from afar again", Press(SPELL_ATTACK), "swing cancel-repeat off | swings" },
        { "Auto Shot without the switch", Press(SPELL_AUTO_SHOT), "cast:75 on stop | shoots" },
        { "Auto Shot off", Press(SPELL_AUTO_SHOT), "cancel-repeat off |" },
        { "the switch comes back", Lua("SetCVar('autoRangedCombat', 1) ClearTarget()"), "|" },
        { "Auto Shot without a target", Press(SPELL_AUTO_SHOT), "|" },
    });
}

static const ext_spells_api& s_api = ExtensionTables::g_spells;

static std::function<void()> Policy(uint32_t flags) {
    return [flags] { Check(s_api.set_attack_policy(flags) == 1 && ExtensionTables::g_attackPolicy == flags, "the policy %u is taken", flags); };
}

static void KeptWalk(Script& script) {
    script.After(500, "nothing has a least range from here on", [] { SetLeastRange(false); });
    Play(script, "kept", {
        { "the policy", Policy(EXT_ATTACK_KEEP_ASKED), "|" },
        { "the enemy is chosen", [] { CGGameUI::Target(WOWGUID{ s_enemy.guid }); }, "|" },
        { "to range", At(20.0f), "|" },
        { "Auto Shot at range", Press(SPELL_AUTO_SHOT), "on cast:75 | fights ranged to-shoot shoots" },
        { "the enemy comes", At(3.0f), "| fights ranged to-shoot shoots" },
        { "the server ends the repeat", [] { Out().Packed(g_server.player.guid).Send(SMSG_CANCEL_AUTO_REPEAT); }, "cast:75 | fights ranged to-shoot shoots" },
        { "Auto Shot stopped", Press(SPELL_AUTO_SHOT), "cancel-repeat off |" },
        { "nothing starts it again", [] {}, "|" },
        { "Auto Shot at contact", Press(SPELL_AUTO_SHOT), "on cast:75 | fights ranged to-shoot shoots" },
        { "Attack, shooting at contact", Press(SPELL_ATTACK), "swing cancel-repeat off | fights swings" },
        { "away, swinging", At(20.0f), "| fights swings" },
        { "a shot of a spell, swinging", Press(SPELL_SERPENT_STING), "cast:1978 stop on cast:75 stop | fights ranged to-shoot shoots" },
        { "it comes to be struck", At(3.0f), "| fights ranged to-shoot shoots" },
        { "a blow, shooting", Press(SPELL_RAPTOR_STRIKE), "cast:2973 swing cancel-repeat off | fights swings" },
        { "Auto Shot, swinging", Press(SPELL_AUTO_SHOT), "stop cancel:2973 on cast:75 stop | fights ranged to-shoot shoots" },
        { "Attack once", Press(SPELL_ATTACK), "swing cancel-repeat off | fights swings" },
        { "Auto Shot never off, swinging", Lua("CastSpellByName('!' .. (GetSpellInfo(75)))"), "cast:75 on stop | fights ranged shoots" },
        { "Attack once more", Press(SPELL_ATTACK), "swing cancel-repeat off | fights swings" },
        { "Attack twice", Press(SPELL_ATTACK), "stop |" },
        { "Auto Shot never off, at contact", Lua("CastSpellByName('!' .. (GetSpellInfo(75)))"), "cast:75 on | fights ranged shoots" },
        // The first stop ends the fight, as at range without a policy: the shots began before it. The second ends the cast this
        // server never answers, the third the shots.
        { "the casting is stopped", Lua("SpellStopCasting()"), "| shoots" },
        { "the cast is stopped", Lua("SpellStopCasting()"), "| shoots" },
        { "the shots are stopped", Lua("SpellStopCasting()"), "cancel-repeat off |" },
        { "Auto Shot before a spell", Press(SPELL_AUTO_SHOT), "on cast:75 | fights ranged to-shoot shoots" },
        { "a spell that ends in blows", Press(SPELL_DEATH_GRIP), "cast:49576 swing cancel-repeat off | fights swings" },
        { "a stop after the spell", Lua("StopAttack()"), "stop |" },
        { "a script starts an attack at contact", Lua("StartAttack()"), "swing | fights swings" },
        { "away from it", At(20.0f), "| fights swings" },
        { "a right click at range", Lua("InteractUnit('target')"), "stop on cast:75 stop | fights ranged to-shoot shoots" },
        { "it comes after a right click", At(3.0f), "| fights ranged to-shoot shoots" },
        { "a right click at contact", Lua("InteractUnit('target')"), "swing cancel-repeat off | fights swings" },
        { "a press of a script that is not trusted", [] { RunLua("forceinsecure() CastSpellByName((GetSpellInfo(75)))"); }, "| fights swings" },
        { "the attack is stopped", Lua("StopAttack()"), "stop |" },
        { "a start by a script that is not trusted", Lua("forceinsecure() AttackTarget()"), "|" },
        { "to range again", At(20.0f), "|" },
        { "Attack from afar", Press(SPELL_ATTACK), "swing | fights swings" },
        { "Attack from afar again", Press(SPELL_ATTACK), "stop |" },
        { "a script starts an attack at range", Lua("StartAttack()"), "on cast:75 | fights ranged to-shoot shoots" },
        { "it comes to contact", At(3.0f), "| fights ranged to-shoot shoots" },
        { "the other one too", [] { Bring(s_other, 3.5f); }, "| fights ranged to-shoot shoots" },
        { "and is there", [] {}, "| fights ranged to-shoot shoots" },
        { "another enemy", [] { CGGameUI::Target(WOWGUID{ s_other.guid }); }, "cancel-repeat off swing | fights swings" },
        { "the server ends the fight", [] { Out().Send(SMSG_CANCEL_COMBAT); }, "stop |" },
        { "a script asks to attack", Lua("AttackTarget()"), "swing | fights swings" },
        { "a stop before a least range", Lua("StopAttack()"), "stop |" },
        { "Auto Shot under its least range", [] { SetLeastRange(true); Press(SPELL_AUTO_SHOT)(); }, "on error | fights ranged to-shoot" },
        { "past it", [] { Bring(s_other, 20.0f); }, "cast:75 | fights ranged to-shoot shoots" },
        { "a stop before a run", Lua("StopAttack()"), "cancel-repeat off |" },
        { "the character runs", Key(INPUT_MOVE_PLAYER_BACKWARD_KEY, true), "|" },
        { "Auto Shot on the run", Press(SPELL_AUTO_SHOT), "on | fights ranged to-shoot" },
        { "it stops running", Key(INPUT_MOVE_PLAYER_BACKWARD_KEY, false), "cast:75 | fights ranged to-shoot shoots" },
        { "a stop", Lua("StopAttack()"), "cancel-repeat off |" },
    });
    Play(script, "on the move", {
        { "the policy", Policy(EXT_ATTACK_SHOOT_MOVING), "|" },
        { "the character steps aside", [] { Put(s_other, 15.0f, 0.0f); Key(INPUT_STRAFE_PLAYER_LEFT_KEY, true)(); }, "|" },
        { "Auto Shot, stepping aside", Press(SPELL_AUTO_SHOT), "on cast:75 | fights ranged to-shoot shoots" },
        { "a stop, stepping aside", Lua("StopAttack()"), "cancel-repeat off |" },
        { "it steps to the side of the enemy, now behind", [] { Put(s_other, 15.0f, -2.4f); Key(INPUT_STRAFE_PLAYER_LEFT_KEY, false)(); Key(INPUT_STRAFE_PLAYER_RIGHT_KEY, true)(); }, "|" },
        { "Auto Shot, stepping to it, facing away", Press(SPELL_AUTO_SHOT), "on | fights ranged to-shoot" },
        { "a stop, stepping to it", Lua("StopAttack()"), "off |" },
        { "the steps end", [] { Key(INPUT_STRAFE_PLAYER_RIGHT_KEY, false)(); Put(s_other, 45.0f, 0.0f); }, "|" },
        { "the enemy is far", [] {}, "|" },
        { "Auto Shot before a ride", Press(SPELL_AUTO_SHOT), "on | fights ranged to-shoot" },
        { "a horse", [] { Ride(2404); }, "| fights ranged to-shoot" },
        { "a ride to the enemy", [] { Key(INPUT_MOVE_PLAYER_FORWARD_KEY, true)(); Put(s_other, 25.0f, 0.0f); }, "| fights ranged to-shoot" },
        { "in range, riding", [] {}, "| fights ranged to-shoot" },
        { "the ride ends", Key(INPUT_MOVE_PLAYER_FORWARD_KEY, false), "dismount cast:75 | fights ranged to-shoot shoots" },
        { "a stop on foot", [] { Ride(0); RunLua("StopAttack()"); }, "cancel-repeat off |" },
        { "the character runs", Key(INPUT_MOVE_PLAYER_BACKWARD_KEY, true), "|" },
        { "Auto Shot on the run", Press(SPELL_AUTO_SHOT), "on cast:75 | fights ranged to-shoot shoots" },
        { "it stops running", Key(INPUT_MOVE_PLAYER_BACKWARD_KEY, false), "| fights ranged to-shoot shoots" },
        { "the enemy comes", [] { Bring(s_other, 3.0f); }, "swing cancel-repeat off | fights swings" },
        { "away while the character turns", [] { Bring(s_other, 15.0f); Key(INPUT_TURN_PLAYER_LEFT_KEY, true)(); }, "stop on cast:75 stop | fights ranged to-shoot shoots" },
        { "the turn ends, facing away", Key(INPUT_TURN_PLAYER_LEFT_KEY, false), "| fights ranged to-shoot shoots" },
        { "Auto Shot stopped", Press(SPELL_AUTO_SHOT), "cancel-repeat off |" },
        { "it runs, facing away", Key(INPUT_MOVE_PLAYER_BACKWARD_KEY, true), "|" },
        { "Auto Shot, facing away", Press(SPELL_AUTO_SHOT), "on | fights ranged to-shoot" },
        { "a stop, facing away", Lua("StopAttack()"), "off |" },
        { "both policies", [] { Policy(EXT_ATTACK_KEEP_ASKED | EXT_ATTACK_SHOOT_MOVING)(); SetLeastRange(false); Bring(s_other, 2.0f); }, "|" },
        { "Auto Shot at contact on the run", [] { Bring(s_other, 2.0f); Press(SPELL_AUTO_SHOT)(); }, "on cast:75 | fights ranged to-shoot shoots" },
        { "it stands still", Key(INPUT_MOVE_PLAYER_BACKWARD_KEY, false), "| fights ranged to-shoot shoots" },
        { "at contact", [] { Bring(s_other, 2.0f); }, "| fights ranged to-shoot shoots" },
        { "the extension goes", [] { ExtensionTables::SpellsForget(); Check(!ExtensionTables::g_attackPolicy, "no policy is left"); }, "swing cancel-repeat off | fights swings" },
        { "nobody is chosen", [] { SetLeastRange(true); RunLua("ClearTarget()"); }, "stop |" },
    });
}

static void SceneAutoAttack(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);

    for (auto& [entry, item] : g_server.items) {
        if (item.name == "Scripted Bow") {
            item.itemClass = ITEM_CLASS::ITEM_CLASS_WEAPON;
            item.subClass = ITEM_SUBCLASS_WEAPON::ITEM_SUBCLASS_WEAPON_BOW;
            item.rangedModRange = 100.0f;
        }
    }

    StepsEnterWorld(script);
    script.After(1000, "two creatures come, and the character learns to shoot", [] {
        s_enemy = MakeUnit(900041, 6100, "Patient Boar", PLACE[0] + 16.5f, PLACE[1] + 11.3f, PLACE[2], 0.0f);
        s_other = MakeUnit(900041, 6101, "Second Boar", PLACE[0] + 16.0f, PLACE[1] + 12.0f, PLACE[2], 0.0f);
        s_enemy.Set(F_UNIT_FACTIONTEMPLATE, 14);
        s_other.Set(F_UNIT_FACTIONTEMPLATE, 14);
        Update().Create(s_enemy).Create(s_other).Send();
        Update().Values(g_server.player.guid, { { F_UNIT_POWER1, 90000 }, { F_UNIT_MAXPOWER1, 90000 } }).Send();

        for (const uint32_t spell : { SPELL_AUTO_SHOT, SPELL_SERPENT_STING, SPELL_RAPTOR_STRIKE, SPELL_ATTACK, SPELL_DEATH_GRIP }) {
            Out().U32(spell).U16(0).Send(SMSG_LEARNED_SPELL);
        }

        g_server.onSent = OnSent;
        SetLeastRange(true);
        RunLua("AA_EVENTS = '' local words = { START_AUTOREPEAT_SPELL = 'on', STOP_AUTOREPEAT_SPELL = 'off', UI_ERROR_MESSAGE = 'error' } local frame = CreateFrame('Frame') "
               "for event in pairs(words) do frame:RegisterEvent(event) end frame:SetScript('OnEvent', function(self, event) AA_EVENTS = AA_EVENTS .. words[event] .. ' ' end)");
    });

    StockWalk(script, "stock");
    KeptWalk(script);
    StockWalk(script, "stock again");
    StepsLogout(script);
    StepsQuit(script);
}

static SceneEntry s_autoAttack("auto-attack", "auto attack and Auto Shot by the distance, by what the player asked for, and on the move", SceneAutoAttack);
