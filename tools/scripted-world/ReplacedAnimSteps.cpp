#include "tools/scripted-world/ScriptedWorld.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <vector>
#include "engine/models/M2Model.h"
#include "game/data/Tables.h"
#include "game/data/db2/AnimationReplacementRows.h"
#include "game/data/db2/AnimationReplacements.h"
#include "game/data/dbc/DBClient.h"
#include "game/data/records/SpellRec.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/movement/Movement.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/units/AuraData.h"
#include "game/entities/units/Types.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitAnimation.h"
#include "game/entities/units/UnitAnimationKinds.h"
#include "game/entities/units/UnitKeyBones.h"
#include "game/entities/units/UnitMount.h"
#include "game/entities/units/UnitMoves.h"
#include "game/entities/units/UnitReplacedAnims.h"
#include "game/entities/units/UnitState.h"
#include "game/network/Types.h"
#include "game/spells/PendingSpellCastData.h"
#include "game/spells/SpellEnums.h"
#include "game/spells/Types.h"
#include "game/ui/input/InputControl.h"
#include "game/ui/input/Types.h"
#include "tools/scripted-world/Fields.h"

// The animations an aura has a unit play in place of its own: the last part of spell-visual-rules.

namespace {

/// A set, which may be of no spell, that replaces what is done once.
struct Once {
    uint32_t set = 0;
    uint32_t anim = 0;
    uint32_t played = 0;
};

struct Replaced {
    Thing b;           ///< another player, near
    Thing seen;        ///< it comes into view with the aura
    uint32_t walk = 0; ///< a spell whose set has another way to stand and to walk, and none to run
    uint32_t run = 0;  ///< the same for a run
    Once emote;
    Once cast;
    Once landing;
};

Replaced s_replaced;

CGObject_C* Object(uint64_t guid) {
    return ClntObjMgrObjectPtr(WOWGUID{ guid }, TYPE_OBJECT, __FILE__, __LINE__);
}

Unit UnitOf(const Thing& thing) {
    return Unit::From(Object(thing.guid));
}

/// The animation of the model the lower body plays, and the upper body when it has one of its own.
uint32_t LegsOf(const Thing& thing) {
    Unit unit = UnitOf(thing);
    return unit && unit->m_worldModel ? unit->m_worldModel->GetBoneSequenceAnimId(M2_KEY_BONE_NONE, nullptr) : INVALID_ANIMATION;
}

uint32_t TorsoOf(const Thing& thing) {
    Unit unit = UnitOf(thing);
    const int32_t split = unit ? unit.State().m_animation.m_splitBone : -1;
    const uint32_t torso = split != -1 ? unit->m_worldModel->GetBoneSequenceAnimId(split, nullptr) : INVALID_ANIMATION;
    return torso != INVALID_ANIMATION ? torso : LegsOf(thing);
}

/// The sets the auras of a spell name.
std::vector<uint32_t> SetsOf(uint32_t id) {
    SpellRec spell;
    std::vector<uint32_t> sets;

    if (g_spellDB.GetRecord(static_cast<int32_t>(id), &spell)) {
        for (int32_t effect = 0; effect < NUM_SPELL_EFFECTS; effect++) {
            if (spell.m_effectAura[effect] == SPELL_AURA_ANIM_REPLACEMENT_SET) {
                sets.push_back(static_cast<uint32_t>(spell.m_effectMiscValue[effect]));
            }
        }
    }

    AnimationReplacements::Sort(sets);
    return sets;
}

uint32_t With(uint32_t spell, uint32_t anim) {
    return AnimationReplacements::Of(SetsOf(spell), anim);
}

/// The first spell that replaces each of these by an animation the model has, and not this other one.
uint32_t SpellThatReplaces(CM2Model& model, std::initializer_list<uint32_t> anims, uint32_t butNot = INVALID_ANIMATION) {
    for (int32_t index = 0; index < g_spellDB.GetNumRecords(); index++) {
        SpellRec spell;

        if (!g_spellDB.GetRecordByIndex(index, &spell)) {
            continue;
        }

        const std::vector<uint32_t> sets = SetsOf(static_cast<uint32_t>(spell.m_ID));
        const auto replaces = [&](uint32_t anim) { return AnimationReplacements::Of(sets, anim) != anim; };

        if (!sets.empty() && !replaces(butNot) && std::all_of(anims.begin(), anims.end(), [&](uint32_t anim) { return replaces(anim) && model.HasSequence(AnimationReplacements::Of(sets, anim)); })) {
            return static_cast<uint32_t>(spell.m_ID);
        }
    }

    return 0;
}

/// The first set that replaces one of these by an animation the model has something for.
Once SetThatReplaces(CM2Model& model, std::initializer_list<uint32_t> anims) {
    for (const uint32_t anim : anims) {
        for (const AnimReplacementSetRow& row : g_table<AnimReplacementSetRow>.Rows()) {
            const uint32_t other = AnimationReplacements::Of({ &row.id, 1 }, anim);
            const uint32_t played = other != anim ? model.ResolveSequenceFallback(other) : ANIM_STAND;

            if (played != ANIM_STAND && played != INVALID_ANIMATION && played != anim) {
                return { row.id, anim, played };
            }
        }
    }

    return {};
}

/// The first set that has a landing and a run play the same animation, one the model has something for.
Once SetOfLandingAndRun(CM2Model& model) {
    for (const AnimReplacementSetRow& row : g_table<AnimReplacementSetRow>.Rows()) {
        const uint32_t run = AnimationReplacements::Of({ &row.id, 1 }, ANIM_RUN);
        const uint32_t played = run != ANIM_RUN && run == AnimationReplacements::Of({ &row.id, 1 }, ANIM_JUMP_END) ? model.ResolveSequenceFallback(run) : ANIM_STAND;

        if (played != ANIM_STAND && played != INVALID_ANIMATION) {
            return { row.id, ANIM_JUMP_END, played };
        }
    }

    return {};
}

bool IsLanding(const Thing& thing) {
    return (UnitOf(thing).State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_JUMP_LANDING) != 0;
}

/// All the effects of the spell are on the unit; no spell: the aura ends.
void Has(const Thing& unit, uint32_t spell, bool all = false) {
    const uint8_t flags = AURA_FLAG_EFFECT_0 | AURA_FLAG_EFFECT_1 | AURA_FLAG_EFFECT_2 | AURA_FLAG_CANCELABLE | AURA_FLAG_HAS_DURATION;
    SendAuras(unit.guid, { spell ? AuraSlot{ 0, spell, flags, 80, 1, unit.guid, 60000 } : AuraSlot{ 0, 0, 0, 0, 0, 0, 0 } }, all);
}

void Change(Thing& thing, uint16_t field, uint32_t value) {
    Update().Values(thing.Set(field, value), { field }).Send();
}

/// B goes in this way from where it is; `seconds` it went before, at `speed`. As a server says it: first how it goes.
void Goes(uint32_t moveFlags, float seconds = 0.0f, float speed = 0.0f) {
    Place& place = s_replaced.b.place;
    place.x += std::cos(place.facing) * speed * seconds;
    place.y += std::sin(place.facing) * speed * seconds;
    const uint16_t way = moveFlags & MOVEMENTFLAG_WALKING ? MSG_MOVE_SET_WALK_MODE : MSG_MOVE_SET_RUN_MODE;
    SendPlayerMove(way, s_replaced.b, moveFlags & ~MOVEMENTFLAG_FORWARD, place.x, place.y, place.z, place.facing);
    SendPlayerMove(moveFlags & MOVEMENTFLAG_FORWARD ? MSG_MOVE_START_FORWARD : MSG_MOVE_STOP, s_replaced.b, moveFlags, place.x, place.y, place.z, place.facing);
}

void CheckPlays(const char* who, const Thing& thing, uint32_t anim, const char* when) {
    Check(LegsOf(thing) == anim && TorsoOf(thing) == anim, "%s, %s: animation %u (legs %u, upper body %u)", who, when, anim, LegsOf(thing), TorsoOf(thing));
}

void CheckB(uint32_t anim, const char* when) {
    CheckPlays("B", s_replaced.b, anim, when);
}

/// The sets by themselves: their order, a circle, what the data lacks.
void CheckSets() {
    uint32_t circles = 0;

    for (const AnimReplacementRow& row : g_table<AnimReplacementRow>.Rows()) {
        const std::vector<uint32_t> set = { row.setId };
        const uint32_t first = AnimationReplacements::Of(set, row.sourceId);
        circles += first != row.sourceId && AnimationReplacements::Of(set, first) == row.sourceId ? 1 : 0;
    }

    Check(circles > 0, "the data has animations that take each other's place, and a set is asked once: %u", circles);
    std::vector<uint32_t> sets = { 0, 0xFFFFFFFF };
    AnimationReplacements::Sort(sets);
    Check(sets.empty(), "a set the data lacks is none");
    sets = SetsOf(s_replaced.walk);
    const std::vector<uint32_t> run = SetsOf(s_replaced.run);
    sets.insert(sets.end(), run.begin(), run.end());
    AnimationReplacements::Sort(sets);
    Check(AnimationReplacements::Of(sets, ANIM_WALK) == With(s_replaced.walk, ANIM_WALK) && AnimationReplacements::Of(sets, ANIM_RUN) == With(s_replaced.run, ANIM_RUN), "two sets each replace what is theirs");
}

} // namespace

void StepsReplacedAnims(Script& script, const uint32_t& casts) {
    script.After(500, "a player comes near", [] {
        const Place& at = g_server.player.place;
        s_replaced = Replaced();
        s_replaced.b = MakePlayer(6411, "Replacedb", at.x + std::cos(at.facing) * 11.0f, at.y + std::sin(at.facing) * 11.0f, at.z, at.facing + 1.5708f);
        Update().Create(s_replaced.b).Send();
    });
    script.When("its model is read", [] {
        Unit unit = UnitOf(s_replaced.b);
        return unit && unit->m_worldModel && unit->m_worldModel->IsLoaded(0, 0);
    }, 20000, [] {
        CM2Model& model = *UnitOf(s_replaced.b)->m_worldModel;
        s_replaced.walk = SpellThatReplaces(model, { ANIM_STAND, ANIM_WALK }, ANIM_RUN);
        s_replaced.run = SpellThatReplaces(model, { ANIM_RUN }, ANIM_STAND);
        s_replaced.emote = SetThatReplaces(model, { ANIM_EMOTE_TALK, ANIM_EMOTE_WAVE, ANIM_EMOTE_BOW });
        s_replaced.cast = SetThatReplaces(model, { ANIM_SPELL_CAST_OMNI, ANIM_SPELL_CAST_DIRECTED });
        Trace("spells: another walk %u, another run %u; sets: %u plays %u for the emote %u, %u plays %u for the cast %u", s_replaced.walk, s_replaced.run, s_replaced.emote.set, s_replaced.emote.played, s_replaced.emote.anim,
            s_replaced.cast.set, s_replaced.cast.played, s_replaced.cast.anim);
        Check(s_replaced.walk && s_replaced.run && s_replaced.emote.set && s_replaced.cast.set, "the data has one for each");
        CheckSets();
        Has(s_replaced.b, s_replaced.walk);
    });

    // ---- Another player: it stands, walks, runs, and the aura comes and ends on the way.
    script.After(500, "B walks", [] {
        CheckB(With(s_replaced.walk, ANIM_STAND), "it stands with the aura");
        Goes(MOVEMENTFLAG_FORWARD | MOVEMENTFLAG_WALKING);
    });
    script.After(500, "the aura ends on the way", [] {
        Unit unit = UnitOf(s_replaced.b);
        const uint32_t walk = With(s_replaced.walk, ANIM_WALK);
        CheckB(walk, "it walks with the aura");
        M2SequenceInfo info;
        info.Clear();
        unit->m_worldModel->GetSequenceInfo(walk, 0, info);
        const float speed = unit->m_worldModel->GetBoneSequenceSpeed(M2_KEY_BONE_NONE);
        const float wanted = info.m_moveSpeed != 0.0f ? unit.State().m_movement->GetBaseSpeed(0) / std::fabs(info.m_moveSpeed) : 1.0f;
        Check(std::fabs(speed - wanted) < 0.01f, "it is played at the speed the unit goes: %.3f of %.3f", speed, wanted);
        Check(Units::GetCurrentTorsoAnimId(unit) == ANIM_WALK, "who asks is told that it walks (%u)", Units::GetCurrentTorsoAnimId(unit));
        Has(s_replaced.b, 0);
    });
    script.After(400, "the aura comes again on the way", [] {
        CheckB(ANIM_WALK, "it walks, the aura ended");
        Has(s_replaced.b, s_replaced.walk);
    });
    script.After(400, "B runs", [] {
        CheckB(With(s_replaced.walk, ANIM_WALK), "it walks, the aura came");
        Goes(MOVEMENTFLAG_FORWARD, 1.3f, 2.5f);
    });
    script.After(400, "B stops", [] {
        Check(LegsOf(s_replaced.b) == ANIM_RUN, "B runs its own way, which the set does not name (legs %u, upper body %u)", LegsOf(s_replaced.b), TorsoOf(s_replaced.b));
        s_replaced.b.place.facing += 3.14159f;
        Goes(0);
    });

    // ---- It casts, sits, rides, takes a form, and stands again after each.
    script.After(500, "B casts", [&casts] {
        CheckB(With(s_replaced.walk, ANIM_STAND), "it stopped");
        SendSpellStart(s_replaced.b.guid, 1, casts, 5000, g_server.player.guid);
    });
    script.After(400, "the cast is interrupted", [&casts] {
        const uint32_t torso = TorsoOf(s_replaced.b);
        Check(torso != With(s_replaced.walk, ANIM_STAND) && torso != ANIM_STAND, "B casts with the aura (%u)", torso);
        SendSpellFailure(s_replaced.b.guid, 1, casts, static_cast<uint8_t>(SpellCastResult::SPELL_FAILED_INTERRUPTED));
    });
    script.After(700, "B sits", [] {
        CheckB(With(s_replaced.walk, ANIM_STAND), "after the cast");
        Change(s_replaced.b, F_UNIT_BYTES_1, UNIT_SITTING);
    });
    script.After(2500, "B stands up", [] {
        CheckB(ANIM_SIT_GROUND, "it sits");
        Change(s_replaced.b, F_UNIT_BYTES_1, UNIT_STANDING);
    });
    script.After(2500, "B mounts", [] {
        CheckB(With(s_replaced.walk, ANIM_STAND), "it stood up");
        Change(s_replaced.b, F_UNIT_MOUNTDISPLAYID, CreatureDisplay(200));
    });
    script.When("its mount is there", [] {
        Unit unit = UnitOf(s_replaced.b);
        return Units::Mount(unit).m_model && Units::Mount(unit).m_model->IsLoaded(0, 0);
    }, 10000);
    script.After(1500, "B dismounts", [] {
        const uint32_t mount = Units::Mount(UnitOf(s_replaced.b)).m_model->GetBoneSequenceId(M2_KEY_BONE_NONE);
        Check(mount != With(s_replaced.walk, ANIM_STAND) && LegsOf(s_replaced.b) != With(s_replaced.walk, ANIM_STAND), "the mount stands its own way (%u), its rider rides (%u)", mount, LegsOf(s_replaced.b));
        Change(s_replaced.b, F_UNIT_MOUNTDISPLAYID, 0);
    });
    script.After(700, "B swims", [] {
        CheckB(With(s_replaced.walk, ANIM_STAND), "it dismounted");
        // There is no water here, and the client stops who swims without: it flies, with the same animations.
        const Place& at = s_replaced.b.place;
        const uint32_t flies = MOVEMENTFLAG_CAN_FLY | MOVEMENTFLAG_FLYING;
        SendPlayerMove(MSG_MOVE_HEARTBEAT, s_replaced.b, flies, at.x, at.y, at.z + 1.0f, at.facing);
        SendPlayerMove(MSG_MOVE_START_FORWARD, s_replaced.b, flies | MOVEMENTFLAG_FORWARD, at.x, at.y, at.z + 1.0f, at.facing);
    });
    script.After(400, "B stops", [] {
        CheckB(ANIM_SWIM, "it swims with the aura");
        Goes(0);
    });
    script.After(600, "B takes the form of an animal", [] {
        CheckB(With(s_replaced.walk, ANIM_STAND), "it swam");
        Change(s_replaced.b, F_UNIT_DISPLAYID, CreatureDisplay(5));
    });
    script.After(2500, "B walks in that form", [] {
        Unit unit = UnitOf(s_replaced.b);
        const uint32_t other = With(s_replaced.walk, ANIM_STAND);
        Check(LegsOf(s_replaced.b) == (unit->m_worldModel->HasSequence(other) ? other : ANIM_STAND), "it stands as its form can (%u)", LegsOf(s_replaced.b));
        Goes(MOVEMENTFLAG_FORWARD | MOVEMENTFLAG_WALKING);
    });
    script.After(400, "B has its own form again", [] {
        Unit unit = UnitOf(s_replaced.b);
        const bool walks = unit->m_worldModel->HasSequence(ANIM_WALK) != 0;
        Check(!walks || LegsOf(s_replaced.b) != ANIM_STAND, "it walks as its form can (%u)", LegsOf(s_replaced.b));
        Goes(0);
        Change(s_replaced.b, F_UNIT_DISPLAYID, s_replaced.b.Get(F_UNIT_NATIVEDISPLAYID));
    });
    script.After(2500, "B has another aura", [] {
        CheckB(With(s_replaced.walk, ANIM_STAND), "it has its own form");
        Has(s_replaced.b, s_replaced.run);
    });
    static const auto plays = [](const Once& once) {
        Unit unit = UnitOf(s_replaced.b);
        unit.State().m_animation.m_replacementSets = { once.set };
        Units::PlayBaseAnimation(unit, once.anim, ANIM_PLAY_FLAGS::PLAY_NONE);
    };
    static const auto played = [](const Once& once, uint32_t legs) {
        const uint32_t told = Units::GetCurrentTorsoAnimId(UnitOf(s_replaced.b));
        Check(TorsoOf(s_replaced.b) == once.played && LegsOf(s_replaced.b) == legs, "B plays %u in place of %u over %u (legs %u, upper body %u)", once.played, once.anim, legs, LegsOf(s_replaced.b), TorsoOf(s_replaced.b));
        Check(told == once.anim, "who asks is told that it does %u (%u)", once.anim, told);
    };
    script.After(500, "it does an emote, with a set of its own", [] {
        CheckB(ANIM_STAND, "one aura took the place of the other");
        plays(s_replaced.emote);
    });
    script.After(300, "the set goes in the middle of it", [] {
        played(s_replaced.emote, s_replaced.emote.played);
        Has(s_replaced.b, 0);
    });
    script.When("the emote is over, and B runs", [] { return TorsoOf(s_replaced.b) == ANIM_STAND && LegsOf(s_replaced.b) == ANIM_STAND; }, 8000, [] { Goes(MOVEMENTFLAG_FORWARD); });
    script.After(300, "it does a cast on the run, with a set of its own", [] { plays(s_replaced.cast); });
    script.After(200, "B stops, the set goes", [] {
        played(s_replaced.cast, ANIM_RUN);
        s_replaced.b.place.facing += 3.14159f;
        Goes(0);
        Has(s_replaced.b, 0);
    });
    script.When("the cast is over", [] { return TorsoOf(s_replaced.b) == ANIM_STAND && LegsOf(s_replaced.b) == ANIM_STAND; }, 8000);

    // ---- Someone comes into view with the aura, walks and dies.
    script.After(0, "someone comes into view with the aura", [] {
        const Place& at = g_server.player.place;
        s_replaced.seen = MakePlayer(6412, "Replacedc", at.x + std::cos(at.facing) * 16.0f, at.y + std::sin(at.facing) * 16.0f, at.z, at.facing + 1.5708f);
        Update().Create(s_replaced.seen).Send();
        Has(s_replaced.seen, s_replaced.walk, true);
    });
    script.After(4000, "it dies", [] {
        CheckPlays("who came", s_replaced.seen, With(s_replaced.walk, ANIM_STAND), "it stands");
        s_replaced.seen.Set(F_UNIT_HEALTH, 0);
        Update().Values(s_replaced.seen, { F_UNIT_HEALTH }).Send();
    });
    script.After(700, "its aura ends", [] {
        Check(IsDeadOrDyingAnim(LegsOf(s_replaced.seen)), "who came dies (%u)", LegsOf(s_replaced.seen));
        Has(s_replaced.seen, 0);
    });
    script.After(3000, "it lies there, and goes", [] {
        Check(IsDeadOrDyingAnim(LegsOf(s_replaced.seen)), "who came lies dead (%u)", LegsOf(s_replaced.seen));
        Update().OutOfRange({ s_replaced.seen.guid }).Send();
    });

    // ---- The character of the player: a run, unarmed and armed, a jump, the end.
    static const auto forward = [](bool on) { CGInputControl::GetActive()->ToggleControlBit(INPUT_MOVE_PLAYER_FORWARD_KEY, on, ClockNow(), 0); };
    script.After(100, "the character runs with the aura", [] {
        Has(g_server.player, s_replaced.run);
        forward(true);
    });
    script.After(500, "it jumps", [] {
        CheckPlays("the character", g_server.player, With(s_replaced.run, ANIM_RUN), "it runs with the aura");
        CGInputControl::GetActive()->ToggleControlBit(INPUT_ASCEND_PLAYER_KEY, true, ClockNow(), 0);
        Units::TryJumpOrAscend(UnitOf(g_server.player), ClockNow());
        CGInputControl::GetActive()->ToggleControlBit(INPUT_ASCEND_PLAYER_KEY, false, ClockNow(), 0);
    });
    script.After(400, "in the air", [] { Check(IsAirborneAnim(Units::GetCurrentBaseAnimId(UnitOf(g_server.player))) != 0, "the character jumps (%u)", LegsOf(g_server.player)); });
    script.When("it landed and runs with the aura again; the aura ends", [] { return LegsOf(g_server.player) == With(s_replaced.run, ANIM_RUN); }, 3000, [] { Has(g_server.player, 0); });
    script.After(400, "it stops", [] {
        CheckPlays("the character", g_server.player, ANIM_RUN, "it runs, the aura ended");
        forward(false);
    });
    script.After(500, "B, armed, runs with the aura", [] {
        CheckPlays("the character", g_server.player, ANIM_STAND, "it stopped");
        Change(s_replaced.b, F_UNIT_BYTES_2, 1);
        Has(s_replaced.b, s_replaced.run);
        Goes(MOVEMENTFLAG_FORWARD);
    });
    script.After(500, "the aura ends", [] {
        Check(LegsOf(s_replaced.b) == With(s_replaced.run, ANIM_RUN), "B runs with the aura (legs %u, upper body %u)", LegsOf(s_replaced.b), TorsoOf(s_replaced.b));
        Has(s_replaced.b, 0);
    });
    script.After(400, "B stops", [] {
        Check(LegsOf(s_replaced.b) == ANIM_RUN, "B runs its own way (legs %u, upper body %u)", LegsOf(s_replaced.b), TorsoOf(s_replaced.b));
        Goes(0);
    });

    // ---- One animation for two things done one after the other: the model tells no end of the first.
    script.After(500, "B lands on the spot with a set that has a landing and a run look the same, and runs at once", [] {
        Unit b = UnitOf(s_replaced.b);
        s_replaced.landing = SetOfLandingAndRun(*b->m_worldModel);
        Check(s_replaced.landing.set != 0, "a set has a landing and a run play the same: set %u, animation %u", s_replaced.landing.set, s_replaced.landing.played);
        b.State().m_animation.m_replacementSets = { s_replaced.landing.set };
        Units::PlayBaseAnimation(b, ANIM_JUMP_END, ANIM_PLAY_FLAGS::PLAY_NONE);
        Check(LegsOf(s_replaced.b) == s_replaced.landing.played && IsLanding(s_replaced.b), "B lands (legs %u)", LegsOf(s_replaced.b));
        Goes(MOVEMENTFLAG_FORWARD);
    });
    script.After(200, "it stops", [] {
        Unit b = UnitOf(s_replaced.b);
        const uint32_t doing = Units::SourceOf(b, b->m_worldModel->GetBoneSequenceId(M2_KEY_BONE_NONE));
        Check(LegsOf(s_replaced.b) == s_replaced.landing.played && doing == ANIM_RUN && !IsLanding(s_replaced.b), "B runs, and lands no more (legs %u, it does %u)", LegsOf(s_replaced.b), doing);
        Goes(0);
    });
    script.After(500, "B goes", [] {
        Unit b = UnitOf(s_replaced.b);
        const uint32_t stand = b->m_worldModel->ResolveSequenceFallback(Units::ReplacementOf(b, ANIM_STAND));
        Check(stand != s_replaced.landing.played, "the set has another animation for who stands: %u", stand);
        CheckB(stand, "it stopped after the landing and the run");
        Update().OutOfRange({ s_replaced.b.guid }).Send();
    });
}
