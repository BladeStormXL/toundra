#include "tools/scripted-world/ScriptedWorld.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#include <map>
#include "engine/core/files/SFile2-Core.h"
#include "engine/console/ConsoleVar.h"
#include "engine/graphics/SurfaceEffects.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/particles/ParticleSystem2.h"
#include "engine/graphics/particles/RibbonEmitter.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/crandom.h"
#include "engine/platform/TimeManager.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "engine/models/M2Shared.h"
#include "engine/models/ModelDraws.h"
#include "engine/models/data/ModelData.h"
#include "engine/storm/storm.h"
#include "game/data/Tables.h"
#include "game/data/db2/AnimationRows.h"
#include "game/data/db2/CameraEffectRows.h"
#include "game/data/db2/CreatureLooks.h"
#include "game/data/db2/CreatureRows.h"
#include "game/data/db2/ItemLooks.h"
#include "game/data/db2/MaterialEffectRows.h"
#include "game/data/db2/MissileRows.h"
#include "game/data/db2/SoundDelayRows.h"
#include "game/data/db2/SpellVisualRows.h"
#include "game/data/db2/WeaponTrailRows.h"
#include "game/data/records/SpellMissileMotionRec.h"
#include "game/data/records/SpellRec.h"
#include "game/ecs/Ecs.h"
#include "game/entities/effects/Effect_C.h"
#include "game/entities/effects/Missile_C.h"
#include "game/entities/effects/MissileMotions.h"
#include "game/entities/effects/NewerTrails.h"
#include "game/entities/effects/NewerVisualsBox.h"
#include "game/entities/effects/WTOBJECT.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/movement/Movement.h"
#include "game/entities/objects/DynamicObject.h"
#include "game/entities/objects/ObjectFade.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/objects/Types.h"
#include "game/entities/units/AuraData.h"
#include "game/entities/units/Types.h"
#include <cstdint>
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitAnimation.h"
#include "game/entities/units/UnitAnimationKinds.h"
#include "game/entities/units/UnitCombat_C.h"
#include "game/entities/units/UnitEffects.h"
#include "game/entities/units/UnitKeyBones.h"
#include "game/entities/units/UnitMoves.h"
#include "game/entities/units/UnitState.h"
#include "game/network/Types.h"
#include "game/spells/Types.h"
#include "game/sound/SoundInterface2.h"
#include "game/ui/framework/GameUI.h"
#include "game/ui/framework/WorldFrame.h"
#include "game/world/camera/Camera.h"
#include "game/world/camera/CameraEffects.h"
#include "game/world/map/CMap.h"
#include "game/ui/input/InputControl.h"
#include "game/ui/input/Types.h"
#include "game/spells/AnimKits.h"
#include "game/spells/KitSounds.h"
#include "game/spells/KitVariation.h"
#include "game/spells/Lightning.h"
#include "game/spells/NewerChains.h"
#include "game/spells/MaterialEffects.h"
#include "game/spells/NewerProcedures.h"
#include "game/spells/NewerVisuals.h"
#include "game/spells/PendingSpellCastData.h"
#include "game/spells/Positioners.h"
#include "game/spells/SpellEnums.h"
#include "game/spells/Spell_C.h"
#include "game/world/World.h"
#include "game/world/time/FrameTime.h"
#include "tools/scripted-world/Fields.h"

/**
 * The scenes of the newer visuals of spells.
 *
 * "spell-visuals"       every newer visual of -part n/m, through each of its moments, on two people.
 * "spell-visual-show"   the spells of -spells, each by a caster on a target, held at the moment of -moment for a picture.
 * "spell-visual-cases"  what must leave nothing behind: a cast cut short, a death, an aura with a mount, a missile
 *                       whose target or whose caster goes, people who go in the middle of a cast or of a channel.
 * "spell-visual-rules"  on whom a row shows and how often: impacts, places, auras, two casters, areas; when a cast is seen;
 *                       the animations: of a kit of animations, the one that opens another, the one of an aura over the
 *                       legs and on the whole body, once, in a pose; when what held one ends; the character of the player,
 *                       which the client moves; a creature whose model lacks it;
 *                       a swing under a pose, the end of an aura that has an animation of its own, a hit under a pose, an animation whose file
 *                       comes late or after what asked for it;
 *                       a missile that is the weapon of its caster, on the path of its motion, with its looped sound: to its
 *                       end, without its target, without its caster, and of a caster who holds nothing;
 *                       a missile held in the cast, one that follows the ground, the sound of each of several, several on
 *                       a path of the newer table; the tint,
 *                       the opacity, the flash and the trail of a weapon a kit asks for, and their end;
 *                       the shakes of the camera: how far it goes, when it is back, from afar, weakened, of a spell; those
 *                       for the camera of the caster alone, of the player and of another;
 *                       what a kit leaves to chance: when it plays, where and how large its models are.
 */

static float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };
static ArgumentEntry s_spells("spells");
static ArgumentEntry s_moment("moment");
static ArgumentEntry s_frames("frames");
static ArgumentEntry s_ownPart("part");
static ArgumentEntry s_ownHold("hold");
static ArgumentEntry s_at("at");
static ArgumentEntry s_lead("lead");
static ArgumentEntry s_turned("turned");
static ArgumentEntry s_near("near");
static ArgumentEntry s_across("across");
static ArgumentEntry s_again("again");
static ArgumentEntry s_spot("spot");
static ArgumentEntry s_alpha("alpha");
static ArgumentEntry s_lift("lift");
static ArgumentEntry s_still("still");
using Event = SpellVisualEventRow::Event;

static const uint8_t BUFF = AURA_FLAG_EFFECT_0 | AURA_FLAG_CANCELABLE | AURA_FLAG_HAS_DURATION;
/// The same with every effect of the spell.
static const uint8_t WHOLE_BUFF = BUFF | AURA_FLAG_EFFECT_1 | AURA_FLAG_EFFECT_2;

static CGObject_C* Object(uint64_t guid) {
    return ClntObjMgrObjectPtr(WOWGUID{ guid }, TYPE_OBJECT, __FILE__, __LINE__);
}

static uint32_t Lasting(uint64_t guid) {
    CGObject_C* object = Object(guid);
    return object ? NewerVisuals::EffectsOn(object, true) : 0;
}

static uint32_t Effects(uint64_t guid) {
    CGObject_C* object = Object(guid);
    return object ? NewerVisuals::EffectsOn(object, false) : 0;
}

static void TraceCounts(const char* when) {
    std::string text = NewerVisuals::Describe();
    size_t at = 0;
    Trace("counts %s:", when);

    while (at < text.size()) {
        const size_t end = text.find('\n', at);
        Trace("    %s", text.substr(at, end - at).c_str());
        at = end == std::string::npos ? text.size() : end + 1;
    }
}

// PendingSpellCast::OnSpellGo: the item the spell comes from (the caster when none), the caster, the count of the cast,
// the spell, the flags, the time of the server, who was hit, who was missed, the target.
static void SendGo(uint64_t caster, uint8_t castCount, uint32_t spell, const std::vector<uint64_t>& hits) {
    Out out;
    out.Packed(caster).Packed(caster).U8(castCount).U32(spell).U32(PendingSpellCastData::CAST_NONE).U32(ClockNow());
    out.U8(static_cast<uint8_t>(hits.size()));

    for (uint64_t hit : hits) {
        out.U64(hit);
    }

    out.U8(0);
    out.U32(static_cast<uint32_t>(SPELL_TARGET_TYPE::TARGET_FLAG_UNIT)).Packed(hits.empty() ? 0 : hits[0]);
    out.Send(SMSG_SPELL_GO);
}

static std::vector<int32_t> List(const char* list) {
    std::vector<int32_t> numbers;

    for (const char* at = list; *at;) {
        char* end = nullptr;
        numbers.push_back(static_cast<int32_t>(strtol(at, &end, 10)));

        if (end == at) {
            numbers.pop_back();
            break;
        }

        at = *end == ',' ? end + 1 : end;
    }

    return numbers;
}

/// The first spell of the client that names each newer visual, and how many spells name one.
static std::map<uint32_t, uint32_t> SpellsOfVisuals(uint32_t* spells) {
    std::map<uint32_t, uint32_t> first;
    *spells = 0;

    for (const SpellRec& spell : g_table<SpellRec>.Rows()) {
        if (const SpellVisualRow* visual = NewerVisuals::Of(&spell)) {
            ++*spells;
            first.emplace(visual->id, static_cast<uint32_t>(spell.m_ID));
        }
    }

    return first;
}

static bool HasEvent(const SpellVisualRow& visual, uint32_t start, int32_t target = 0) {
    for (const SpellVisualEventRow& row : g_table<SpellVisualEventRow>.Rows()) {
        if (row.visualId == visual.id && row.startEvent == start && (!target || row.targetType == target)) {
            return true;
        }
    }

    return false;
}

/// Whether a missile of the visual is what its caster holds in its main hand; without `row`, also what it wears there.
static bool ThrowsWeapon(const SpellVisualRow& visual, const SpellVisualMissileRow** row = nullptr) {
    for (const SpellVisualMissileRow& missile : g_table<SpellVisualMissileRow>.Rows()) {
        const SpellVisualEffectNameRow* name = visual.missileSetId && missile.setId == visual.missileSetId ? g_table<SpellVisualEffectNameRow>.Find(missile.effectNameId) : nullptr;

        if (name && (name->type == SpellVisualEffectNameRow::TYPE_MAIN_HAND || (!row && name->type == SpellVisualEffectNameRow::TYPE_MAIN_HAND_WORN))) {
            if (row) {
                *row = &missile;
            }

            return true;
        }
    }

    return false;
}

/// Whether a kit of the visual draws the trail of a weapon.
static bool HasTrail(const SpellVisualRow& visual) {
    for (const SpellVisualEventRow& row : g_table<SpellVisualEventRow>.Rows()) {
        if (row.visualId != visual.id) {
            continue;
        }

        for (const SpellVisualKitEffectRow& effect : g_table<SpellVisualKitEffectRow>.Rows()) {
            const bool ofVisual = effect.kitId == static_cast<uint32_t>(row.kitId) && effect.effectType == SpellVisualKitEffectRow::TYPE_PROCEDURE;
            const SpellProceduralEffectRow* procedure = ofVisual ? g_table<SpellProceduralEffectRow>.Find(effect.effect) : nullptr;

            if (procedure && (procedure->type == 8 || procedure->type == 27)) {
                return true;
            }
        }
    }

    return false;
}

/// The field of what a player holds in its main hand, the same as the character of the player when it `holds` something.
static const uint16_t MAIN_HAND = static_cast<uint16_t>(F_PLAYER_VISIBLE_ITEM_1 + 2 * 15);
static const uint16_t OFF_HAND = static_cast<uint16_t>(MAIN_HAND + 2);

static void SetMainHand(Thing& unit, bool holds) {
    unit.Set(MAIN_HAND, holds ? g_server.player.Get(MAIN_HAND) : 0);
}

// ---- Scene "spell-visuals"

static Thing s_caster;
static Thing s_target;

namespace {

struct Walk {
    std::vector<const SpellVisualRow*> visuals;
    std::map<uint32_t, uint32_t> spellOf;
    size_t at = 0;
    uint32_t frame = 0;
    uint32_t perVisual = 28;
    uint32_t leftBehind = 0;
};

Walk s_walk;

NewerVisuals::Moment MomentOf(const SpellVisualRow* visual, uint32_t spell, uint32_t event, uint64_t caster, uint64_t target) {
    NewerVisuals::Moment moment;
    moment.visual = visual;
    moment.spellId = spell;
    moment.event = event;
    moment.caster = WOWGUID{ caster };
    moment.target = WOWGUID{ target };
    return moment;
}

void Both(const NewerVisuals::Moment& moment) {
    NewerVisuals::End(moment);
    NewerVisuals::Start(moment);
}

} // namespace

// One frame of the walk through the visuals of the part. True when all were played.
static bool WalkFrame() {
    Walk& walk = s_walk;

    if (walk.at >= walk.visuals.size()) {
        return true;
    }

    const SpellVisualRow* visual = walk.visuals[walk.at];
    const auto known = walk.spellOf.find(visual->id);
    // A visual no spell names is played for a number no spell has.
    const uint32_t spell = known != walk.spellOf.end() ? known->second : 3000000 + visual->id;
    const uint32_t step = walk.perVisual / 14;
    const bool fails = walk.at % 5 == 4;
    NewerVisuals::Moment moment = MomentOf(visual, spell, 0, s_caster.guid, s_target.guid);
    const auto at = [&](uint32_t event) {
        moment.event = event;
        return moment;
    };

    if (walk.frame == 0) {
        NewerVisuals::Start(at(Event::EVENT_PRECAST_START));
    } else if (walk.frame == 3 * step && fails) {
        // One visual in five: the cast fails, and the spell goes no further.
        moment.failed = true;
        NewerVisuals::End(at(Event::EVENT_PRECAST_END));
        walk.frame = 13 * step - 1;
    } else if (walk.frame == 3 * step) {
        Both(at(Event::EVENT_PRECAST_END));
        Both(at(Event::EVENT_CAST));
        moment.hasPlace = true;
        moment.place = { s_target.place.x, s_target.place.y, s_target.place.z };
        NewerVisuals::Start(at(Event::EVENT_TRAVEL_START));
    } else if (walk.frame == 6 * step) {
        moment.hasPlace = true;
        moment.place = { s_target.place.x, s_target.place.y, s_target.place.z };
        Both(at(Event::EVENT_TRAVEL_END));
        moment.hasPlace = false;
        Both(at(Event::EVENT_IMPACT));
    } else if (walk.frame == 7 * step) {
        NewerVisuals::Start(at(Event::EVENT_AURA_START));
        NewerVisuals::Start(at(Event::EVENT_CHANNEL_START));
        moment.hasPlace = true;
        moment.place = { s_target.place.x, s_target.place.y, s_target.place.z };
        NewerVisuals::Start(at(Event::EVENT_AREA_START));
    } else if (walk.frame == 12 * step) {
        Both(at(Event::EVENT_AURA_END));
        Both(at(Event::EVENT_CHANNEL_END));
        Both(at(Event::EVENT_AREA_END));
    } else if (walk.frame == 13 * step) {
        const uint32_t left = Lasting(s_caster.guid) + Lasting(s_target.guid);

        if (left && NewerVisuals::Waiting()) {
            // An end the rows put off is still to come: the walk waits for it here.
            return false;
        }

        if (left) {
            walk.leftBehind++;
            Check(false, "visual %u (spell %u): %u effects that do not end by themselves are left after its last moment", visual->id, spell, left);
        }
    }

    if (++walk.frame >= walk.perVisual) {
        walk.frame = 0;
        walk.at++;
    }

    return walk.at >= walk.visuals.size();
}

static void SceneSpellVisuals(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    StepsEnterWorld(script);
    script.After(500, "two people stand in front of the character", [] {
        const float ahead[2] = { std::cos(PLACE[3]), std::sin(PLACE[3]) };
        s_caster = MakePlayer(6200, "Visualcaster", PLACE[0] + ahead[0] * 8.0f + ahead[1] * 4.0f, PLACE[1] + ahead[1] * 8.0f - ahead[0] * 4.0f, PLACE[2], PLACE[3] + 1.5708f);
        s_target = MakePlayer(6201, "Visualtarget", PLACE[0] + ahead[0] * 8.0f - ahead[1] * 4.0f, PLACE[1] + ahead[1] * 8.0f + ahead[0] * 4.0f, PLACE[2], PLACE[3] - 1.5708f);
        Update().Create(s_caster).Create(s_target).Send();
    });
    script.When("they are there", [] { return HasObject(s_caster.guid) && HasObject(s_target.guid); }, 20000, [] {
        uint32_t part = 1, parts = 1, spells = 0;
        sscanf(Option("part", "1/1"), "%u/%u", &part, &parts);
        Check(part >= 1 && parts >= 1 && part <= parts, "-part %s names a part", Option("part", "1/1"));
        const std::span<const SpellVisualRow> all = g_table<SpellVisualRow>.Rows();
        s_walk = Walk();
        s_walk.spellOf = SpellsOfVisuals(&spells);
        // -frames <n>: how many frames a visual has for all its moments.
        s_walk.perVisual = std::max(14u, static_cast<uint32_t>(atoi(Option("frames", "28"))));

        for (size_t index = all.size() * (part - 1) / parts; index < all.size() * part / parts; index++) {
            s_walk.visuals.push_back(&all[index]);
        }

        uint32_t kits = 0, replaced = 0, withoutFile = 0, filesLeftOut = 0;
        SI2::NewerSoundKitCounts(&kits, &replaced, &withoutFile, &filesLeftOut);
        Trace("newer tables: %u visuals, %u events, %u kits, %u effects of kits, %u models on kits, %u models, %u missiles, %u animations, %u procedures", static_cast<uint32_t>(all.size()),
            static_cast<uint32_t>(g_table<SpellVisualEventRow>.Rows().size()), static_cast<uint32_t>(g_table<SpellVisualKitRow>.Rows().size()), static_cast<uint32_t>(g_table<SpellVisualKitEffectRow>.Rows().size()),
            static_cast<uint32_t>(g_table<SpellVisualKitModelAttachRow>.Rows().size()), static_cast<uint32_t>(g_table<SpellVisualEffectNameRow>.Rows().size()), static_cast<uint32_t>(g_table<SpellVisualMissileRow>.Rows().size()),
            static_cast<uint32_t>(g_table<SpellVisualAnimRow>.Rows().size()), static_cast<uint32_t>(g_table<SpellProceduralEffectRow>.Rows().size()));
        Trace("newer sounds: %u, %u of an id the 3.3.5 file has too, %u without any file, %u files beyond the tenth of a sound", kits, replaced, withoutFile, filesLeftOut);
        Trace("%u spells of the client name a newer visual; %u newer visuals are named by a spell", spells, static_cast<uint32_t>(s_walk.spellOf.size()));
        Trace("part %u of %u: %u visuals, %u frames each", part, parts, static_cast<uint32_t>(s_walk.visuals.size()), s_walk.perVisual);
        Check(!all.empty(), "the data has newer visuals");
    });
    script.When("every visual of the part went through its moments", WalkFrame, 900000, [] {
        Trace("%u visuals played, %u left an effect that does not end by itself", static_cast<uint32_t>(s_walk.at), s_walk.leftBehind);
        TraceCounts("after the last visual");
    });
    script.After(12000, "twelve seconds later, what plays once is over", [] {
        Trace("effects of newer visuals still on the two people: %u and %u; %u objects with something waiting", Effects(s_caster.guid), Effects(s_target.guid), NewerVisuals::Waiting());
        Check(Lasting(s_caster.guid) + Lasting(s_target.guid) == 0, "no effect that does not end by itself is on them");

        for (uint64_t guid : { s_caster.guid, s_target.guid }) {
            WOWGUID of;
            of.m_guid = guid;
            CGObject_C* object = ClntObjMgrObjectPtr(of, TYPE_OBJECT, __FILE__, __LINE__);

            for (const CEffect* effect = object ? object->m_effectList : nullptr; effect; effect = effect->m_next) {
                if (effect->m_newerEvent || effect->m_newerName) {
                    Trace("    still there: spell %u, flags 0x%X, model row %u, event row %u (start %d, end %d)", effect->m_spellId, static_cast<uint32_t>(effect->m_flags), effect->m_newerName ? effect->m_newerName->id : 0,
                        effect->m_newerEvent ? effect->m_newerEvent->id : 0, effect->m_newerEvent ? static_cast<int32_t>(effect->m_newerEvent->startEvent) : 0, effect->m_newerEvent ? static_cast<int32_t>(effect->m_newerEvent->endEvent) : 0);

                    if (CM2Model* model = effect->m_model) {
                        M2BoneSequenceInfo info = {};
                        const bool loaded = model->IsLoaded(0, 0);

                        if (loaded) {
                            model->GetBoneSequenceInfo(M2_KEY_BONE_NONE, info);
                        }

                        Trace("        model: loaded %d, in the map %d, sequence %u at %u of %u..%u, finished %u, complete %u, start time %u", loaded ? 1 : 0, effect->m_mapEntity ? 1 : 0, info.m_sequenceId, info.m_time, info.m_startTime, info.m_endTime,
                            info.m_finished, info.m_complete, effect->m_startTime);
                    } else {
                        Trace("        no model");
                    }
                }
            }
        }
        Update().OutOfRange({ s_caster.guid, s_target.guid }).Send();
    });
    script.After(500, "the two people are gone", [] {
        Check(!HasObject(s_caster.guid) && !HasObject(s_target.guid), "they are out of range");
        Check(NewerVisuals::Waiting() == 0 && Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS) == 0, "nothing waits: %u objects, %u boxes", NewerVisuals::Waiting(), Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS));
        Check(InWorld(), "still in the world");
    });
    StepsLogout(script);
    StepsQuit(script);
}

static SceneEntry s_spellVisuals("spell-visuals", "every newer visual of spell of -part n/m goes through each of its moments on two people, and nothing that lasts is left", SceneSpellVisuals);

// ---- Scene "spell-visual-show"

namespace {

struct Lane {
    uint32_t spell = 0;
    Thing caster;
    Thing target;
    uint8_t casts = 0;
    bool went = false;
};

std::vector<Lane> s_lanes;
float s_laneLength = 6.0f;
uint32_t s_pictureMs = 0;
bool s_pictureOfFlight = false;

// For a picture taken at a known time of the real clock (-at, in seconds since the program began): each spell goes
// so that its missile is half way then, or so that it arrived a quarter of a second before.
bool GoForThePicture() {
    const uint32_t now = ClockSinceStartMs();
    bool all = true;

    for (Lane& lane : s_lanes) {
        if (lane.went) {
            continue;
        }

        const SpellRec* spell = g_table<SpellRec>.Find(static_cast<int32_t>(lane.spell));
        const uint32_t flight = spell && spell->m_speed > 0.0f ? static_cast<uint32_t>(s_laneLength / spell->m_speed * 1000.0f) : 0;
        const uint32_t before = s_pictureOfFlight ? flight / 2 : flight + 250;

        if (now + before >= s_pictureMs) {
            SendGo(lane.caster.guid, ++lane.casts, lane.spell, { lane.target.guid });
            lane.went = true;
            Trace("%s: spell %u goes %u ms after the start of the program, its flight lasts %u ms", lane.caster.name.c_str(), lane.spell, now, flight);
        } else {
            all = false;
        }
    }

    return all;
}

void MakeLanes(const std::vector<int32_t>& spells, float width) {
    const float ahead[2] = { std::cos(PLACE[3]), std::sin(PLACE[3]) };
    s_lanes.clear();

    for (size_t index = 0; index < spells.size(); index++) {
        Lane lane;
        lane.spell = static_cast<uint32_t>(spells[index]);
        // The ground is open ahead and to the left of the character: each lane goes away from it, the caster near
        // and its target behind, the lanes side by side to the left.
        const float left = 1.5f + 2.6f * static_cast<float>(index);
        const float close = static_cast<float>(atof(Option("near", "10")));
        const float further = close + width;
        const float from[2] = { PLACE[0] + ahead[0] * close - ahead[1] * left, PLACE[1] + ahead[1] * close + ahead[0] * left };
        const float to[2] = { PLACE[0] + ahead[0] * further - ahead[1] * left, PLACE[1] + ahead[1] * further + ahead[0] * left };
        char name[32];
        snprintf(name, sizeof(name), index < 26 ? "Caster%c" : "Caster%cx", static_cast<char>('a' + index % 26));
        lane.caster = MakePlayer(6302 + static_cast<uint32_t>(index) * 2, name, from[0], from[1], PLACE[2] + static_cast<float>(atof(Option("lift", "0"))), PLACE[3] + static_cast<float>(atof(Option("turned", "0"))));
        snprintf(name, sizeof(name), index < 26 ? "Target%c" : "Target%cx", static_cast<char>('a' + index % 26));
        lane.target = MakePlayer(6303 + static_cast<uint32_t>(index) * 2, name, to[0], to[1], PLACE[2], PLACE[3] + 3.14159f);

        // Who throws its weapon holds one.
        const SpellRec* spell = g_table<SpellRec>.Find(static_cast<int32_t>(lane.spell));

        if (const SpellVisualRow* visual = spell ? NewerVisuals::Of(spell) : nullptr; visual && ThrowsWeapon(*visual)) {
            SetMainHand(lane.caster, true);
        }

        // Who strikes has a weapon drawn in each hand.
        if (const SpellVisualRow* visual = spell ? NewerVisuals::Of(spell) : nullptr; visual && HasTrail(*visual)) {
            SetMainHand(lane.caster, true);
            lane.caster.Set(OFF_HAND, g_server.player.Get(MAIN_HAND)).Set(F_UNIT_BYTES_2, 1);
        }

        // What is put on a surface goes over what is held.
        if (const std::string_view moment = Option("moment", "cast"); moment == "surface" || moment == "plain") {
            SetMainHand(lane.caster, true);
        }

        s_lanes.push_back(lane);
    }
}

} // namespace

Thing MakeArea(uint64_t guid, uint32_t spell, uint64_t caster, const float* place, uint32_t castTime) {
    Thing area;
    area.guid = guid;
    area.typeId = ID_DYNAMICOBJECT;
    area.place.x = place[0];
    area.place.y = place[1];
    area.place.z = place[2];
    area.SetGuid(F_GUID, guid).Set(F_TYPE, TYPE_OBJECT | TYPE_DYNAMICOBJECT).Set(F_ENTRY, spell).SetFloat(F_SCALE, 1.0f);
    area.SetGuid(F_DYNAMICOBJECT + CGDynamicObjectData::DYNAMICOBJECT_CASTER, caster).Set(F_DYNAMICOBJECT + CGDynamicObjectData::DYNAMICOBJECT_BYTES, 1);
    area.Set(F_DYNAMICOBJECT + CGDynamicObjectData::DYNAMICOBJECT_SPELLID, spell).SetFloat(F_DYNAMICOBJECT + CGDynamicObjectData::DYNAMICOBJECT_RADIUS, 8.0f);
    area.Set(F_DYNAMICOBJECT + CGDynamicObjectData::DYNAMICOBJECT_CASTTIME, castTime);
    return area;
}

uint32_t OfAreas(bool shown) {
    uint32_t count = 0;

    for (const CEffect* effect = CEffect::FirstOrphan(); effect; effect = effect->m_next) {
        if (effect->m_newerName || effect->m_newerEvent || effect->m_newerCaster) {
            count += !shown || (effect->m_mapEntity && effect->m_model && effect->m_model->IsLoaded(0, 0)) ? 1 : 0;
        }
    }

    return count;
}

namespace {

/// How the target of a lane goes, on the way it is on.
struct Travel {
    C3Vector last;
    uint32_t lastTime = 0;
    float least = 1000.0f;
    float most = 0.0f;
    std::map<uint32_t, uint32_t> legs;  ///< how many frames each animation of the lower body had
    std::map<uint32_t, uint32_t> torso;
};

/// A way of ten and a half yards at the speed of a run, to the left and away, over ground that is open.
constexpr uint32_t RUN_MS = 1500;
/// The same way at a walk.
constexpr uint32_t WALK_MS = 4200;
uint32_t s_wayMs = RUN_MS;
constexpr float RUN_AHEAD = 6.3f;
constexpr float RUN_LEFT = 8.4f;
std::vector<Travel> s_travels;
uint32_t s_runStart = 0;

/// For a run, each target goes across the view, one behind the other, and the casters stand further.
void PutAcross() {
    const float ahead[2] = { std::cos(PLACE[3]), std::sin(PLACE[3]) };

    for (size_t index = 0; index < s_lanes.size(); index++) {
        const auto put = [&](Place& place, float distance, float left) {
            place.x = PLACE[0] + ahead[0] * distance - ahead[1] * left;
            place.y = PLACE[1] + ahead[1] * distance + ahead[0] * left;
        };
        put(s_lanes[index].caster.place, 24.0f, 3.0f * static_cast<float>(index));
        put(s_lanes[index].target.place, 6.0f + 3.5f * static_cast<float>(index), 0.5f);
    }
}

/// Each caster to the left of the character and its target before it, near, so that what goes between them is seen from its side.
void PutAside() {
    const float ahead[2] = { std::cos(PLACE[3]), std::sin(PLACE[3]) };

    for (size_t index = 0; index < s_lanes.size(); index++) {
        const auto put = [&](Place& place, float left, float turn) {
            const float distance = 5.0f + 3.0f * static_cast<float>(index);
            place.x = PLACE[0] + ahead[0] * distance - ahead[1] * left;
            place.y = PLACE[1] + ahead[1] * distance + ahead[0] * left;
            place.facing = PLACE[3] + turn;
        };
        put(s_lanes[index].caster.place, 7.0f, -1.5708f);
        put(s_lanes[index].target.place, 1.2f, 1.5708f);
    }
}

/// One way across the view, every frame of it. True at its end, when it says how even it was and what the legs did.
bool RunLanes(uint32_t round) {
    const uint32_t now = ClockNow();

    if (!s_runStart) {
        const float side = round % 2 ? -1.0f : 1.0f;
        const float step[2] = { (std::cos(PLACE[3]) * RUN_AHEAD - std::sin(PLACE[3]) * RUN_LEFT) * side, (std::sin(PLACE[3]) * RUN_AHEAD + std::cos(PLACE[3]) * RUN_LEFT) * side };
        s_runStart = now;
        s_travels.assign(s_lanes.size(), Travel());

        for (size_t index = 0; index < s_lanes.size(); index++) {
            Thing& unit = s_lanes[index].target;
            const float to[2] = { unit.place.x + step[0], unit.place.y + step[1] };
            SendMonsterMove(unit, unit.place.x, unit.place.y, unit.place.z, to[0], to[1], unit.place.z, s_wayMs, 100 + round * 10 + static_cast<uint32_t>(index));
            unit.place.x = to[0];
            unit.place.y = to[1];
        }

        return false;
    }

    const uint32_t since = now - s_runStart;

    for (size_t index = 0; index < s_lanes.size(); index++) {
        Unit unit = Unit::From(Object(s_lanes[index].target.guid));
        Travel& travel = s_travels[index];

        if (!unit || !unit->m_worldModel || since < 200 || since > s_wayMs - 200) {
            continue;
        }

        travel.legs[unit->m_worldModel->GetBoneSequenceId(M2_KEY_BONE_NONE)]++;
        travel.torso[Units::GetCurrentTorsoAnimId(unit)]++;
        const C3Vector at = unit->GetPosition();

        if (travel.lastTime && now - travel.lastTime < 100) {
            continue;
        }

        if (travel.lastTime) {
            const float speed = std::hypot(at.x - travel.last.x, at.y - travel.last.y) * 1000.0f / static_cast<float>(now - travel.lastTime);
            travel.least = std::min(travel.least, speed);
            travel.most = std::max(travel.most, speed);
        }

        travel.last = at;
        travel.lastTime = now;
    }

    if (since < s_wayMs) {
        return false;
    }

    s_runStart = 0;

    for (size_t index = 0; index < s_lanes.size(); index++) {
        const auto list = [](const std::map<uint32_t, uint32_t>& played) {
            std::string text;

            for (const auto& [anim, frames] : played) {
                text += (text.empty() ? "" : ", ") + std::to_string(anim) + " for " + std::to_string(frames);
            }

            return text;
        };
        const Travel& travel = s_travels[index];
        Trace("way %u, spell %u: between %.2f and %.2f yards a second over each tenth of one; frames of the legs: %s; of the upper body: %s", round, s_lanes[index].spell, travel.least, travel.most, list(travel.legs).c_str(),
            list(travel.torso).c_str());
        const float even = std::hypot(RUN_AHEAD, RUN_LEFT) * 1000.0f / static_cast<float>(s_wayMs);
        Check(travel.least > even * 0.9f && travel.most < even * 1.1f, "spell %u: its target goes evenly", s_lanes[index].spell);
    }

    return true;
}

void SendLanes() {
    Update update;

    for (const Lane& lane : s_lanes) {
        update.Create(lane.caster).Create(lane.target);
    }

    update.Send();
}

bool LanesThere() {
    return std::all_of(s_lanes.begin(), s_lanes.end(), [](const Lane& lane) { return HasObject(lane.caster.guid) && HasObject(lane.target.guid); });
}

void DescribeLanes() {
    for (const Lane& lane : s_lanes) {
        const SpellRec* spell = g_table<SpellRec>.Find(static_cast<int32_t>(lane.spell));
        const SpellVisualRow* visual = spell ? NewerVisuals::Of(spell) : nullptr;
        const bool replaces = spell && std::find(std::begin(spell->m_effectAura), std::end(spell->m_effectAura), SPELL_AURA_ANIM_REPLACEMENT_SET) != std::end(spell->m_effectAura);
        Check(visual || replaces, "spell %u names a newer visual, or animations in place of others", lane.spell);

        if (visual) {
            Trace("%s casts %u on %s: visual %u, speed %g, missile set %u; kits at the start of the cast %d, the cast %d, the flight %d, the impact %d, the aura %d, the channel %d", lane.caster.name.c_str(), lane.spell,
                lane.target.name.c_str(), visual->id, spell->m_speed, visual->missileSetId, HasEvent(*visual, Event::EVENT_PRECAST_START), HasEvent(*visual, Event::EVENT_CAST), HasEvent(*visual, Event::EVENT_TRAVEL_START),
                HasEvent(*visual, Event::EVENT_IMPACT), HasEvent(*visual, Event::EVENT_AURA_START), HasEvent(*visual, Event::EVENT_CHANNEL_START));
        }
    }
}

void TraceLanes(const char* when) {
    for (const Lane& lane : s_lanes) {
        Trace("%s: %s holds %u effects of newer visuals (%u that last), %s %u (%u)", when, lane.caster.name.c_str(), Effects(lane.caster.guid), Lasting(lane.caster.guid), lane.target.name.c_str(), Effects(lane.target.guid),
            Lasting(lane.target.guid));

        if (CGObject_C* caster = Object(lane.caster.guid); caster && caster->m_worldModel) {
            Trace("%s: %s plays animation %u, its model is %s", when, lane.caster.name.c_str(), caster->m_worldModel->GetBoneSequenceAnimId(M2_KEY_BONE_NONE, nullptr), caster->m_worldModel->m_shared->m_fileName);
        }
    }

    Trace("%s: %u objects with something waiting", when, NewerVisuals::Waiting());
}

/// Starts on the caster of each lane what the kits of its spell do to a surface, whatever starts them. @return how many
uint32_t StartSurfaces() {
    uint32_t count = 0;

    for (const Lane& lane : s_lanes) {
        const SpellRec* spell = g_table<SpellRec>.Find(static_cast<int32_t>(lane.spell));
        const SpellVisualRow* visual = spell ? NewerVisuals::Of(spell) : nullptr;
        const CGObject_C* caster = Object(lane.caster.guid);

        for (const SpellVisualEventRow& event : g_table<SpellVisualEventRow>.Rows()) {
            if (!visual || !caster || event.visualId != visual->id) {
                continue;
            }

            for (const SpellVisualKitEffectRow& effect : g_table<SpellVisualKitEffectRow>.Rows()) {
                if (effect.kitId == static_cast<uint32_t>(event.kitId) && MaterialEffects::Plays(effect.effectType)) {
                    MaterialEffects::Origin origin;
                    origin.event = &event;
                    origin.spellId = lane.spell;
                    origin.caster = WOWGUID{ lane.caster.guid };
                    origin.isEnded = true;
                    count += MaterialEffects::Start(caster, effect.effectType, effect.effect, origin) == MaterialEffects::Answer::Started;
                }
            }
        }
    }

    return count;
}

void EndSurfaces() {
    for (const Lane& lane : s_lanes) {
        if (const CGObject_C* caster = Object(lane.caster.guid)) {
            MaterialEffects::End(caster, [](const MaterialEffects::Origin&, bool) { return true; });
        }
    }
}

std::string SurfaceDraws() {
    constexpr const char* NAMES[] = { "glow", "look", "layer", "band", "cut batch", "cut depth" };
    const SurfaceEffects::Draws draws = SurfaceEffects::LastDraws();
    std::string text;

    for (size_t i = 0; i < draws.size(); i++) {
        text += std::string(i ? ", " : "") + NAMES[i] + " " + std::to_string(draws[i]);
    }

    return text;
}

/// How strong what a spell put on a caster is in this frame.
std::string SurfaceValues() {
    const CGObject_C* caster = s_lanes.empty() ? nullptr : Object(s_lanes.front().caster.guid);
    const SurfaceEffects* shown = caster ? MaterialEffects::On(caster) : nullptr;
    char text[160];
    snprintf(text, sizeof(text), "glow %.3f, look %.3f and %.3f, cover %.3f with an edge of %.3f", shown && shown->values.glow ? shown->values.glow->strength : 0.0f, shown && shown->values.look ? shown->values.look->middleStrength : 0.0f,
        shown && shown->values.look ? shown->values.look->edgeStrength : 0.0f, shown && shown->values.cover ? shown->values.cover->share : 0.0f, shown && shown->values.cover ? shown->values.cover->edgeStrength : 0.0f);
    return text;
}

/// The casters of all lanes in eight columns ahead of the character.
void PutInRows() {
    const float ahead[2] = { std::cos(PLACE[3]), std::sin(PLACE[3]) };

    for (size_t index = 0; index < s_lanes.size(); index++) {
        const float distance = 7.0f + 2.0f * static_cast<float>(index / 8);
        const float left = 5.6f - 1.6f * static_cast<float>(index % 8);
        s_lanes[index].caster.place.x = PLACE[0] + ahead[0] * distance - ahead[1] * left;
        s_lanes[index].caster.place.y = PLACE[1] + ahead[1] * distance + ahead[0] * left;
    }
}

/// The frames since Start, and how long one took by the clock of the machine, whatever that of the scene says.
struct FrameClock {
    std::chrono::steady_clock::time_point since;
    int32_t frame = 0;

    void Start() {
        this->since = std::chrono::steady_clock::now();
        this->frame = g_theGxDevicePtr->m_frameCount;
    }

    float Milliseconds() const { return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - this->since).count() / static_cast<float>(std::max(g_theGxDevicePtr->m_frameCount - this->frame, 1)); }
};

FrameClock s_frameClock;
float s_frameMs[2] = {};

/// The area of each lane, on the open ground to the left of its caster.
void MakeAreas() {
    for (size_t index = 0; index < s_lanes.size(); index++) {
        const Lane& lane = s_lanes[index];
        const float ahead[2] = { std::cos(PLACE[3]), std::sin(PLACE[3]) };
        C3Vector place(lane.caster.place.x - ahead[0] - ahead[1] * 3.5f, lane.caster.place.y - ahead[1] + ahead[0] * 3.5f, lane.caster.place.z);
        float ground = 0.0f;

        // What lies under the ground would be hidden by it.
        if (CMap::QueryHeight(C3Vector(place.x, place.y, place.z + 3.0f), 200.0f, &ground)) {
            place.z = ground;
        }

        Update().Create(MakeArea(0xF100000000000100ull + index, lane.spell, lane.caster.guid, &place.x, ClockNow())).Send();
    }
}

void DestroyAreas() {
    for (size_t index = 0; index < s_lanes.size(); index++) {
        SendDestroy(0xF100000000000100ull + index, false);
    }
}

/// Where the models of the areas stand, what they play and what they give off. @return how many are neither in their hold nor, without one,
/// in their opening
uint32_t TraceAreas(const char* when) {
    uint32_t others = 0;

    for (const CEffect* effect = CEffect::FirstOrphan(); effect; effect = effect->m_next) {
        CM2Model* const model = effect->m_model;

        if (!effect->m_newerName || !model || !model->IsLoaded(0, 0)) {
            continue;
        }

        const C44Matrix& place = model->m_worldTransform;
        const C3Vector above(place.d0, place.d1, place.d2 + 3.0f);
        float ground = 0.0f;
        const bool found = CMap::QueryHeight(above, 200.0f, &ground);
        M2BoneSequenceInfo info;
        model->GetBoneSequenceInfo(M2_KEY_BONE_NONE, info);
        const ModelDraws& draws = model->m_shared->GetDraws();
        std::string parts;

        for (size_t i = 0; i < draws.emitters.size(); i++) {
            parts += " " + std::to_string(model->m_particleEmitters[i] ? model->m_particleEmitters[i]->GetDrawnParticles() : 0);
        }

        parts += ", ribbons";

        for (size_t i = 0; i < draws.ribbons.size(); i++) {
            parts += " " + std::to_string(model->m_ribbonEmitters[i]->IsDead() ? 0 : model->m_ribbonEmitters[i]->GetNumPrimitives());
        }

        const uint32_t wanted = model->HasSequence(ANIM_EFFECT_HOLD) ? ANIM_EFFECT_HOLD : ANIM_EFFECT_STAND;
        others += info.m_sequenceId != wanted ? 1 : 0;
        Trace("%s: %s at %.2f %.2f %.2f, %.2f over the ground%s, scale %.2f, alpha %.2f, culled %u, sequence %u at %u ms (its hold %u, its end %u), particles%s", when, model->m_shared->m_fileNameWithoutPath, place.d0, place.d1, place.d2, place.d2 - ground,
            found ? "" : " (no ground found)", std::sqrt(place.a0 * place.a0 + place.a1 * place.a1 + place.a2 * place.a2), model->m_effectiveAlpha, (model->m_runtimeFlags & M2_FLAGS::M2_CULLED) != 0, info.m_sequenceId, info.m_time, model->HasSequence(ANIM_EFFECT_HOLD) != 0,
            model->HasSequence(ANIM_EFFECT_DECAY) != 0, parts.c_str());
    }

    return others;
}

} // namespace

static void SceneSpellVisualShow(Script& script) {
    // -spot <x>,<y>,<z>,<facing>: elsewhere on the same map.
    sscanf(Option("spot", ""), "%f,%f,%f,%f", &PLACE[0], &PLACE[1], &PLACE[2], &PLACE[3]);
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    StepsEnterWorld(script);
    script.After(500, "a caster and a target for each spell of -spells, in lanes across the view", [] {
        std::vector<int32_t> spells = List(Option("spells", ""));
        Check(!spells.empty(), "-spells names spells");

        if (!strcmp(Option("moment", "cast"), "crowd")) {
            for (size_t i = 0; !spells.empty() && spells.size() < 40; i++) {
                spells.push_back(spells[i]);
            }
        }

        // -moment missile: the targets stand far, so that a missile is in the air for long.
        s_laneLength = !strcmp(Option("moment", "cast"), "missile") ? 18.0f : 6.0f;
        MakeLanes(spells, s_laneLength);

        if (!strcmp(Option("moment", "cast"), "run") || !strcmp(Option("moment", "cast"), "walk")) {
            PutAcross();
        } else if (!strcmp(Option("moment", "cast"), "crowd")) {
            PutInRows();
        } else if (atoi(Option("across", "0")) > 0) {
            PutAside();
        }

        SendLanes();
    });
    script.When("they are there", LanesThere, 20000, [] {
        DescribeLanes();

        // -alpha <0 to 1>: how much of the casters is seen. -lift <yards>: they stand this much above the place, as over water.
        if (const float alpha = static_cast<float>(atof(Option("alpha", "1"))); alpha < 1.0f) {
            for (const Lane& lane : s_lanes) {
                Object(lane.caster.guid)->DoFade(alpha, 0);
            }
        }

        // Who does not fly comes down again.
        if (atof(Option("lift", "0")) > 0.0) {
            for (const Lane& lane : s_lanes) {
                const Place& place = lane.caster.place;
                SendPlayerMove(MSG_MOVE_HEARTBEAT, lane.caster, MOVEMENTFLAG_CAN_FLY | MOVEMENTFLAG_FLYING, place.x, place.y, place.z, place.facing);
            }
        }
    });

    // -moment: what is held for the picture. "cast": a cast of a minute. "missile" and "impact": the spell goes every
    // 1.2 s, by a caster turned by -turned radians, -near yards ahead. "state": the aura of the spell on the target. "self": the same on the caster, who stands nearer. "run": the
    // aura on a target that runs from one side of the view to the other, "walk": that walks. "area": its area on the ground, opened -lead ms
    // (500) before the time of -at if there is one. "channel": a channel of a minute, begun as long
    // before that time. Each for -hold ms.
    // "surface": what the spell does to the surface of a unit, on the caster, begun -lead ms before the time of -at and
    // then again every -again ms (0: never); with -still the clock stands from that many ms after the start until the picture was taken. "plain": the same picture without it. "crowd": the same on 40 casters, close together, on and off in turn, with the time of a frame of each: with -pace 0.
    // -across 1: the two stand across the view and near, for what goes from one to the other.
    const std::string moment = Option("moment", "cast");
    const uint32_t hold = static_cast<uint32_t>(atoi(Option("hold", "30000")));

    if (moment == "cast") {
        script.After(1500, "each caster starts a cast of a minute", [] {
            for (Lane& lane : s_lanes) {
                SendSpellStart(lane.caster.guid, ++lane.casts, lane.spell, 60000, lane.target.guid);
            }
        });
        script.After(hold, "the casts are held", [] {
            TraceLanes("in the cast");

            for (Lane& lane : s_lanes) {
                SendSpellFailure(lane.caster.guid, lane.casts, lane.spell, static_cast<uint8_t>(SpellCastResult::SPELL_FAILED_INTERRUPTED));
            }
        });
    } else if ((moment == "missile" || moment == "impact") && atoi(Option("at", "0")) > 0) {
        s_pictureMs = static_cast<uint32_t>(atoi(Option("at", "0"))) * 1000;
        s_pictureOfFlight = moment == "missile";
        script.When("each spell went for the picture", GoForThePicture, 120000);
        script.After(2000, "two seconds after the picture", [] {
            TraceLanes("after the picture");
        });
    } else if (moment == "missile" || moment == "impact") {
        for (uint32_t round = 0; round < hold / 1200; round++) {
            script.After(round ? 1200 : 1500, "each spell goes", [round] {
                for (Lane& lane : s_lanes) {
                    SendGo(lane.caster.guid, ++lane.casts, lane.spell, { lane.target.guid });
                }

                if (round == 3) {
                    TraceLanes("after the spell went four times");
                }
            });
        }
    } else if (moment == "state") {
        script.After(1500, "each target has the aura of the spell", [] {
            for (Lane& lane : s_lanes) {
                SendAuras(lane.target.guid, { { 0, lane.spell, BUFF, 80, 1, lane.caster.guid, 120000 } }, false);
            }
        });
        script.After(hold, "the auras are held, then taken away", [] {
            TraceLanes("under the aura");

            for (Lane& lane : s_lanes) {
                SendAuras(lane.target.guid, { { 0, 0, 0, 0, 0, 0, 0 } }, false);
            }
        });
    } else if (moment == "self") {
        script.After(1500, "each caster has the aura of its spell", [] {
            for (Lane& lane : s_lanes) {
                SendAuras(lane.caster.guid, { { 0, lane.spell, WHOLE_BUFF, 80, 1, lane.caster.guid, 120000 } }, false);
            }
        });
        script.After(hold, "the auras are held, then taken away", [] {
            TraceLanes("under the aura");

            for (Lane& lane : s_lanes) {
                SendAuras(lane.caster.guid, { { 0, 0, 0, 0, 0, 0, 0 } }, false);
            }
        });
    } else if (moment == "run" || moment == "walk") {
        s_wayMs = moment == "run" ? RUN_MS : WALK_MS;
        script.After(1500, "each target has the aura of the spell, and goes", [] {
            for (Lane& lane : s_lanes) {
                SendAuras(lane.target.guid, { { 0, lane.spell, WHOLE_BUFF, 80, 1, lane.caster.guid, 120000 } }, false);
            }
        });

        for (uint32_t round = 0; round < hold / s_wayMs; round++) {
            script.When("each target goes to the other side", [round] { return RunLanes(round); }, s_wayMs + 2000);
        }

        script.After(500, "the auras end", [] {
            for (Lane& lane : s_lanes) {
                SendAuras(lane.target.guid, { { 0, 0, 0, 0, 0, 0, 0 } }, false);
            }
        });
    } else if (moment == "plain") {
        script.After(hold, "it is held", [] { Trace("draws: %s", SurfaceDraws().c_str()); });
    } else if (moment == "surface") {
        const uint32_t start = static_cast<uint32_t>(atoi(Option("at", "0"))) * 1000 - static_cast<uint32_t>(atoi(Option("lead", "500")));
        script.When("it is time for the picture", [start] { return ClockSinceStartMs() >= start; }, 120000, [] { Check(StartSurfaces() > 0, "it starts on the casters"); });

        if (const uint32_t still = static_cast<uint32_t>(atoi(Option("still", "0")))) {
            script.After(still, "the clock stands", [] { ClockHold(true); });
            script.When("the picture is taken", [] { return ClockSinceStartMs() >= static_cast<uint32_t>(atoi(Option("at", "0"))) * 1000 + 1500; }, 1000, [] {
                Trace("shown: %s; draws: %s", SurfaceValues().c_str(), SurfaceDraws().c_str());
                ClockHold(false);
            });
        } else if (const uint32_t again = static_cast<uint32_t>(atoi(Option("again", "0")))) {
            for (uint32_t time = 0; time < hold / again; time++) {
                script.After(again, "again", [] { StartSurfaces(); });
            }
        } else {
            script.After(300, "it shows", [] { Trace("draws: %s", SurfaceDraws().c_str()); });
            script.After(hold, "it is held", [] { Trace("draws: %s", SurfaceDraws().c_str()); });
        }

        script.After(0, "it ends", EndSurfaces);
    } else if (moment == "crowd") {
        // Once before, for its programs to be there.
        script.After(1500, "it starts on all", [] { StartSurfaces(); });
        script.After(5000, "it ends", EndSurfaces);

        for (uint32_t round = 0; round < 6; round++) {
            script.After(3000, "without", [] { s_frameClock.Start(); });
            script.After(hold, "it starts on all", [] {
                s_frameMs[0] += s_frameClock.Milliseconds();
                Check(SurfaceEffects::LastDraws() == SurfaceEffects::Draws(), "nothing is drawn for it");
                StartSurfaces();
            });
            script.After(3000, "with", [] { s_frameClock.Start(); });
            script.After(hold, "it ends", [] {
                s_frameMs[1] += s_frameClock.Milliseconds();
                Trace("draws: %s", SurfaceDraws().c_str());
                EndSurfaces();
            });
        }

        script.After(0, "the times", [] { Trace("a frame of %zu units: %.3f ms without, %.3f ms with", s_lanes.size(), s_frameMs[0] / 6.0f, s_frameMs[1] / 6.0f); });
    } else if (moment == "area") {
        const uint32_t picture = static_cast<uint32_t>(atoi(Option("at", "0"))) * 1000;

        // For a picture of the opening: it is seen once before, so that its files are there.
        if (picture) {
            script.After(1500, "the areas are there for a while", MakeAreas);
            script.After(3000, "they are taken away", DestroyAreas);
            const uint32_t lead = static_cast<uint32_t>(atoi(Option("lead", "500")));
            script.When("it is time for the picture", [picture, lead] { return ClockSinceStartMs() + lead >= picture; }, 120000);
        }

        script.After(picture ? 0 : 1500, "the area of each spell lies on the open ground, to the left of its caster", MakeAreas);

        for (uint32_t time = 0; time < 4; time++) {
            script.After(300, "the areas open", [] { TraceAreas("in the opening"); });
        }

        script.After(hold, "the areas are held, then taken away", [] {
            const uint32_t others = TraceAreas("held");
            Check(!others, "every area is in its hold, or opens again when it has none: %u are not", others);
            Check(OfAreas(true) > 0, "models of the areas are in the map: %u", OfAreas(true));

            DestroyAreas();
        });
        script.After(100, "the areas end", [] { TraceAreas("in the end"); });
        script.When("nothing of them is left", [] { return OfAreas(false) == 0; }, 8000);
    } else {
        const uint32_t picture = static_cast<uint32_t>(atoi(Option("at", "0"))) * 1000;

        if (picture) {
            const uint32_t lead = static_cast<uint32_t>(atoi(Option("lead", "500")));
            script.When("it is time for the picture", [picture, lead] { return ClockSinceStartMs() + lead >= picture; }, 120000);
        }

        script.After(picture ? 0 : 1500, "each caster channels the spell for a minute", [] {
            for (Lane& lane : s_lanes) {
                SetChannelFields(lane.caster, lane.spell, lane.target.guid);
                SendChannelStart(lane.caster.guid, lane.spell, 60000);
            }
        });
        script.After(hold, "the channels are held, then end", [] {
            TraceLanes("in the channel");

            for (Lane& lane : s_lanes) {
                SendChannelUpdate(lane.caster.guid, 0);
                SetChannelFields(lane.caster, 0, 0);
            }
        });
    }

    script.After(3000, "three seconds after the end", [] {
        TraceLanes("after the end");

        for (const Lane& lane : s_lanes) {
            Check(Lasting(lane.caster.guid) + Lasting(lane.target.guid) == 0, "spell %u: nothing that lasts is left on its caster or its target", lane.spell);
        }

        TraceCounts("of the scene");
        Check(InWorld(), "still in the world");
    });
    StepsLogout(script);
    StepsQuit(script);
}

static SceneEntry s_spellVisualShow("spell-visual-show", "the spells of -spells, each by a caster on a target, held at the moment of -moment (cast, missile, impact, state, self, run, area, channel, surface, plain) for a picture, or measured (crowd)", SceneSpellVisualShow);

// ---- Scene "spell-visual-cases"

namespace {

struct Cases {
    uint32_t precast = 0;       // a spell whose visual holds something on the caster while it casts
    uint32_t precastTarget = 0; // the same, on the target
    uint32_t aura = 0;          // a spell whose visual holds something on who has its aura
    uint32_t missile = 0;       // a spell with speed whose visual has missiles
    uint32_t channel = 0;       // a spell whose visual holds something in a channel
    Thing a, b, c, d;
    uint8_t casts = 0;
    std::vector<uint64_t> held; // what the program holds of its heap, before the rounds and after each 50 of them
};

Cases s_cases;

/// The bytes of the blocks in use in the heap of the process, 0 when it does not say.
uint64_t HeldOfHeap() {
    HEAP_SUMMARY summary = {};
    summary.cb = sizeof(summary);
    return HeapSummary(GetProcessHeap(), 0, &summary) ? summary.cbAllocated : 0;
}

bool Holds(const SpellVisualRow& visual, uint32_t start, uint32_t end, int32_t target) {
    for (const SpellVisualEventRow& row : g_table<SpellVisualEventRow>.Rows()) {
        if (row.visualId != visual.id || row.startEvent != start || row.endEvent != end || row.targetType != target) {
            continue;
        }

        // Something that can be seen: a model of the kit.
        for (const SpellVisualKitEffectRow& effect : g_table<SpellVisualKitEffectRow>.Rows()) {
            if (effect.kitId == static_cast<uint32_t>(row.kitId) && effect.effectType == SpellVisualKitEffectRow::TYPE_MODEL_ATTACH) {
                const SpellVisualKitModelAttachRow* attach = g_table<SpellVisualKitModelAttachRow>.Find(effect.effect);

                if (attach && !(attach->startDelay > 0.0f)) {
                    return true;
                }
            }
        }
    }

    return false;
}

void FindCases() {
    Cases& cases = s_cases;

    for (const SpellRec& spell : g_table<SpellRec>.Rows()) {
        const SpellVisualRow* visual = NewerVisuals::Of(&spell);

        if (!visual) {
            continue;
        }

        const uint32_t id = static_cast<uint32_t>(spell.m_ID);

        if (!cases.precast && Holds(*visual, Event::EVENT_PRECAST_START, Event::EVENT_PRECAST_END, SpellVisualEventRow::TARGET_CASTER)) {
            cases.precast = id;
        }

        if (!cases.precastTarget && Holds(*visual, Event::EVENT_PRECAST_START, Event::EVENT_PRECAST_END, SpellVisualEventRow::TARGET_TARGET)) {
            cases.precastTarget = id;
        }

        if (!cases.aura && Holds(*visual, Event::EVENT_AURA_START, Event::EVENT_AURA_END, SpellVisualEventRow::TARGET_TARGET)) {
            cases.aura = id;
        }

        if (!cases.missile && spell.m_speed > 0.0f && spell.m_speed < 40.0f && visual->missileSetId && HasEvent(*visual, Event::EVENT_IMPACT)) {
            cases.missile = id;
        }

        if (!cases.channel && Holds(*visual, Event::EVENT_CHANNEL_START, Event::EVENT_CHANNEL_END, SpellVisualEventRow::TARGET_TARGET)) {
            cases.channel = id;
        }
    }

    Trace("spells of the cases: held on the caster in a cast %u, on the target in a cast %u, under an aura %u, with a missile %u, in a channel %u", cases.precast, cases.precastTarget, cases.aura, cases.missile, cases.channel);
    Check(cases.precast && cases.precastTarget && cases.aura && cases.missile && cases.channel, "the data has a spell for each case");
}

void MakeFour() {
    const float ahead[2] = { std::cos(PLACE[3]), std::sin(PLACE[3]) };
    const auto at = [&](float distance, float side, float* x, float* y) {
        *x = PLACE[0] + ahead[0] * distance - ahead[1] * side;
        *y = PLACE[1] + ahead[1] * distance + ahead[0] * side;
    };
    float x, y;
    at(8.0f, -5.0f, &x, &y);
    s_cases.a = MakePlayer(6400, "Casea", x, y, PLACE[2], PLACE[3] + 1.5708f);
    at(8.0f, 5.0f, &x, &y);
    s_cases.b = MakePlayer(6401, "Caseb", x, y, PLACE[2], PLACE[3] - 1.5708f);
    at(14.0f, -5.0f, &x, &y);
    s_cases.c = MakePlayer(6402, "Casec", x, y, PLACE[2], PLACE[3] + 1.5708f);
    at(34.0f, 25.0f, &x, &y);
    s_cases.d = MakePlayer(6403, "Cased", x, y, PLACE[2], PLACE[3] - 1.5708f);
}

void Clean(const char* what) {
    const Cases& cases = s_cases;
    uint32_t left = 0;

    for (const Thing* thing : { &cases.a, &cases.b, &cases.c, &cases.d }) {
        left += Lasting(thing->guid);
    }

    Check(left == 0, "%s: nothing that lasts is left on anyone (%u)", what, left);
}

void Dies(Thing& unit) {
    unit.Set(F_UNIT_HEALTH, 0).Set(F_UNIT_DYNAMIC_FLAGS, UNIT_DYNFLAG_DEAD);
    Update().Values(unit, { F_UNIT_HEALTH, F_UNIT_DYNAMIC_FLAGS }).Send();
}

} // namespace

static void SceneSpellVisualCases(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    StepsEnterWorld(script);
    script.After(500, "four people", [] {
        s_cases = Cases();
        MakeFour();
        Update().Create(s_cases.a).Create(s_cases.b).Create(s_cases.c).Create(s_cases.d).Send();
    });
    script.When("they are there", [] { return HasObject(s_cases.a.guid) && HasObject(s_cases.b.guid) && HasObject(s_cases.c.guid) && HasObject(s_cases.d.guid); }, 20000, FindCases);

    // ---- A cast cut short.
    script.After(1500, "A starts a cast of 5 s on B", [] {
        SendSpellStart(s_cases.a.guid, ++s_cases.casts, s_cases.precast, 5000, s_cases.b.guid);
    });
    script.After(1000, "the cast shows on A, and is interrupted", [] {
        Check(Lasting(s_cases.a.guid) > 0, "the cast holds something on A (%u)", Lasting(s_cases.a.guid));
        SendSpellFailure(s_cases.a.guid, s_cases.casts, s_cases.precast, static_cast<uint8_t>(SpellCastResult::SPELL_FAILED_INTERRUPTED));
    });
    script.After(400, "after the interruption", [] { Clean("a cast interrupted"); });

    // ---- A cast that holds something on its target, and the caster goes.
    script.After(300, "C starts a cast of 5 s on B, with a visual that shows on the target", [] {
        SendSpellStart(s_cases.c.guid, ++s_cases.casts, s_cases.precastTarget, 5000, s_cases.b.guid);
    });
    script.After(1000, "the cast shows on B, and C goes out of range", [] {
        Check(Lasting(s_cases.b.guid) > 0, "the cast of C holds something on B (%u)", Lasting(s_cases.b.guid));
        Update().OutOfRange({ s_cases.c.guid }).Send();
    });
    script.After(400, "C is gone", [] {
        Check(!HasObject(s_cases.c.guid), "C is out of range");
        Clean("the caster gone in its cast");
    });
    script.After(300, "C comes back", [] { Update().Create(s_cases.c).Send(); });
    script.When("C is there", [] { return HasObject(s_cases.c.guid); }, 20000);

    // ---- The caster dies in its cast.
    script.After(500, "A starts a cast of 5 s on B", [] {
        SendSpellStart(s_cases.a.guid, ++s_cases.casts, s_cases.precast, 5000, s_cases.b.guid);
    });
    script.After(1000, "A dies, and the server says its cast failed", [] {
        Check(Lasting(s_cases.a.guid) > 0, "the cast holds something on A (%u)", Lasting(s_cases.a.guid));
        Dies(s_cases.a);
        SendSpellFailure(s_cases.a.guid, s_cases.casts, s_cases.precast, static_cast<uint8_t>(SpellCastResult::SPELL_FAILED_INTERRUPTED));
    });
    script.After(400, "A is dead", [] {
        Check(ClientDead(s_cases.a.guid), "A is dead");
        Clean("the caster dead in its cast");
        s_cases.a.Set(F_UNIT_HEALTH, 12000).Set(F_UNIT_DYNAMIC_FLAGS, 0);
        Update().Values(s_cases.a, { F_UNIT_HEALTH, F_UNIT_DYNAMIC_FLAGS }).Send();
    });

    // ---- An aura, a mount under it, the aura removed; then an aura and its bearer goes.
    script.After(500, "B has an aura of A", [] {
        SendAuras(s_cases.b.guid, { { 0, s_cases.aura, BUFF, 80, 1, s_cases.a.guid, 60000 } }, false);
    });
    script.After(1000, "the aura shows on B, and B mounts", [] {
        Check(Lasting(s_cases.b.guid) > 0, "the aura holds something on B (%u)", Lasting(s_cases.b.guid));
        s_cases.b.Set(F_UNIT_MOUNTDISPLAYID, CreatureDisplay(3));
        Update().Values(s_cases.b, { F_UNIT_MOUNTDISPLAYID }).Send();
    });
    script.After(2000, "B is mounted with its aura, and steps down", [] {
        Trace("mounted: B holds %u effects of newer visuals that last", Lasting(s_cases.b.guid));
        s_cases.b.Set(F_UNIT_MOUNTDISPLAYID, 0);
        Update().Values(s_cases.b, { F_UNIT_MOUNTDISPLAYID }).Send();
    });
    script.After(1500, "the aura is taken away", [] {
        Trace("on foot again: B holds %u effects of newer visuals that last", Lasting(s_cases.b.guid));
        SendAuras(s_cases.b.guid, { { 0, 0, 0, 0, 0, 0, 0 } }, false);
    });
    script.After(400, "after the aura", [] { Clean("an aura removed"); });
    script.After(300, "B has the aura again, and the one who gave it goes out of range", [] {
        SendAuras(s_cases.b.guid, { { 0, s_cases.aura, BUFF, 80, 1, s_cases.a.guid, 60000 } }, false);
        Update().OutOfRange({ s_cases.a.guid }).Send();
    });
    script.After(1000, "the aura stays on B without A", [] {
        Check(!HasObject(s_cases.a.guid), "A is out of range");
        Check(Lasting(s_cases.b.guid) > 0, "the aura still holds something on B (%u)", Lasting(s_cases.b.guid));
        SendAuras(s_cases.b.guid, { { 0, 0, 0, 0, 0, 0, 0 } }, false);
    });
    script.After(400, "after the aura", [] {
        Clean("an aura removed without the one who gave it");
        Update().Create(s_cases.a).Send();
    });
    script.When("A is there", [] { return HasObject(s_cases.a.guid); }, 20000);

    // ---- A channel that holds something on the one who channels; it ends, then again and that one goes.
    script.After(500, "A channels on B", [] {
        SetChannelFields(s_cases.a, s_cases.channel, s_cases.b.guid);
        SendChannelStart(s_cases.a.guid, s_cases.channel, 20000);
    });
    script.After(1000, "the channel shows on A, and ends", [] {
        Check(Lasting(s_cases.a.guid) > 0 && Lasting(s_cases.b.guid) == 0, "the channel holds something on A (%u), nothing on B (%u)", Lasting(s_cases.a.guid), Lasting(s_cases.b.guid));
        SendChannelUpdate(s_cases.a.guid, 0);
        SetChannelFields(s_cases.a, 0, 0);
    });
    script.After(400, "after the channel", [] {
        Clean("a channel ended");
        Check(NewerVisuals::Waiting() == 0, "nothing waits (%u)", NewerVisuals::Waiting());
    });
    script.After(300, "A channels on B again, and A goes out of range", [] {
        SetChannelFields(s_cases.a, s_cases.channel, s_cases.b.guid);
        SendChannelStart(s_cases.a.guid, s_cases.channel, 20000);
    });
    script.After(1000, "A goes in its channel", [] {
        Check(Lasting(s_cases.a.guid) > 0 && Lasting(s_cases.b.guid) == 0, "the channel holds something on A (%u), nothing on B (%u)", Lasting(s_cases.a.guid), Lasting(s_cases.b.guid));
        s_cases.a.SetGuid(F_UNIT_CHANNEL_OBJECT, 0).Set(F_UNIT_CHANNEL_SPELL, 0);
        Update().OutOfRange({ s_cases.a.guid }).Send();
    });
    script.After(400, "A is gone", [] {
        Clean("the caster gone in its channel");
        Check(NewerVisuals::Waiting() == 0 && Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS) == 0, "nothing waits: %u objects, %u boxes", NewerVisuals::Waiting(), Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS));
        Update().Create(s_cases.a).Send();
    });
    script.When("A is there", [] { return HasObject(s_cases.a.guid); }, 20000);

    // ---- A missile: its target goes while it flies; then its caster.
    script.After(500, "the spell of A goes at D, who stands far", [] {
        SendGo(s_cases.a.guid, ++s_cases.casts, s_cases.missile, { s_cases.d.guid });
    });
    script.After(300, "a missile flies, and D goes out of range", [] {
        Check(NewerVisuals::Waiting() == 1 && Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS) == 1, "A has a missile in flight: %u objects, %u boxes", NewerVisuals::Waiting(), Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS));
        Trace("in flight: A holds %u effects of newer visuals", Effects(s_cases.a.guid));
        Update().OutOfRange({ s_cases.d.guid }).Send();
    });
    script.After(6000, "the missile came where D stood", [] {
        Check(NewerVisuals::Waiting() == 0 && Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS) == 0, "nothing flies: %u objects, %u boxes", NewerVisuals::Waiting(), Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS));
        Clean("a missile whose target went");
        Update().Create(s_cases.d).Send();
    });
    script.When("D is there", [] { return HasObject(s_cases.d.guid); }, 20000);
    script.After(500, "the spell of A goes at D again", [] {
        SendGo(s_cases.a.guid, ++s_cases.casts, s_cases.missile, { s_cases.d.guid });
    });
    script.After(300, "a missile flies, and A goes out of range", [] {
        Check(Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS) == 1, "A has a missile in flight: %u boxes", Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS));
        Update().OutOfRange({ s_cases.a.guid }).Send();
    });
    script.After(400, "A is gone with its missile", [] {
        Check(!HasObject(s_cases.a.guid), "A is out of range");
        Check(NewerVisuals::Waiting() == 0 && Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS) == 0, "nothing flies: %u objects, %u boxes", NewerVisuals::Waiting(), Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS));
        Clean("a missile whose caster went");
        Update().Create(s_cases.a).Send();
    });
    script.When("A is there", [] { return HasObject(s_cases.a.guid); }, 20000);

    // ---- The same things many times: what the program holds does not grow with them. It is counted in the blocks of its heap that are in
    // use: the memory of the process grows by whole blocks of 16 MB, and by 40 MB at once when the graphics driver takes them, at a time
    // of its own. What comes at once shows in one or two of the six parts of the rounds, what is left behind by each round in all of them:
    // the middle part tells. The first rounds are not counted, what the start left goes in them.
    static constexpr uint32_t UNCOUNTED_ROUNDS = 100;
    static constexpr uint32_t ROUNDS_OF_PART = 50;
    // The middle part measures 683 to 792 bytes a round from one run to another. This is above it by less than the size of one effect:
    // one a round leaves behind is seen.
    static constexpr int64_t MOST_LEFT = 1200;
    script.After(3000, "the rounds start", [] {});

    for (uint32_t round = 0; round < UNCOUNTED_ROUNDS + 300; round++) {
        script.After(50, "a cast starts on B, B has an aura, the spell with a missile goes at B", [round] {
            if (round >= UNCOUNTED_ROUNDS && round % ROUNDS_OF_PART == 0) {
                s_cases.held.push_back(HeldOfHeap());
                Trace("at round %u the heap holds %llu KB, the process %llu KB", round, static_cast<unsigned long long>(s_cases.held.back() / 1024), static_cast<unsigned long long>(MemoryNow() / 1024));
            }

            SendSpellStart(s_cases.a.guid, ++s_cases.casts, s_cases.precast, 5000, s_cases.b.guid);
            SendAuras(s_cases.b.guid, { { 0, s_cases.aura, BUFF, 80, 1, s_cases.a.guid, 60000 } }, false);
            SendGo(s_cases.c.guid, 1, s_cases.missile, { s_cases.b.guid });
        });
        script.After(50, "the cast fails, the aura goes", [] {
            SendSpellFailure(s_cases.a.guid, s_cases.casts, s_cases.precast, static_cast<uint8_t>(SpellCastResult::SPELL_FAILED_INTERRUPTED));
            SendAuras(s_cases.b.guid, { { 0, 0, 0, 0, 0, 0, 0 } }, false);
        });
    }

    script.After(8000, "eight seconds after the last round", [] {
        s_cases.held.push_back(HeldOfHeap());
        std::vector<int64_t> grown;

        for (size_t part = 1; part < s_cases.held.size(); part++) {
            grown.push_back(static_cast<int64_t>(s_cases.held[part]) - static_cast<int64_t>(s_cases.held[part - 1]));
        }

        std::ranges::sort(grown);
        const int64_t each = grown[grown.size() / 2] / ROUNDS_OF_PART;
        Check(s_cases.held.front() && each < MOST_LEFT, "a round leaves less than %lld bytes behind: %lld in the middle of %zu parts, %lld to %lld", static_cast<long long>(MOST_LEFT), static_cast<long long>(each), grown.size(),
            static_cast<long long>(grown.front() / ROUNDS_OF_PART), static_cast<long long>(grown.back() / ROUNDS_OF_PART));
        Clean("300 rounds");
        Check(NewerVisuals::Waiting() == 0 && Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS) == 0, "nothing waits: %u objects, %u boxes", NewerVisuals::Waiting(), Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS));
        Trace("effects of newer visuals still playing: %u on A, %u on B, %u on C, %u on D", Effects(s_cases.a.guid), Effects(s_cases.b.guid), Effects(s_cases.c.guid), Effects(s_cases.d.guid));
        TraceCounts("of the scene");
        Update().OutOfRange({ s_cases.a.guid, s_cases.b.guid, s_cases.c.guid, s_cases.d.guid }).Send();
    });
    script.After(500, "everyone is gone", [] {
        Check(NewerVisuals::Waiting() == 0 && Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS) == 0, "nothing waits: %u objects, %u boxes", NewerVisuals::Waiting(), Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS));
        Check(InWorld(), "still in the world");
    });
    StepsLogout(script);
    StepsQuit(script);
}

static SceneEntry s_spellVisualCases("spell-visual-cases", "newer visuals of spells when a cast is cut short, a caster dies or goes, an aura meets a mount, a missile loses its target or its caster: nothing left behind", SceneSpellVisualCases);

// ---- Scene "spell-visual-rules"

namespace {

struct Rules {
    uint32_t impact = 0;       // no speed, an impact row for the caster and one for the target
    uint32_t impactCaster = 0; // no speed, no other impact row than one for the caster
    uint32_t impactPlace = 0;  // no speed, an impact row at a place, with a model
    uint32_t cast = 0;         // a cast time, and an animation held while it lasts
    uint32_t castAnim = 0;
    uint32_t auraCaster = 0;   // an aura row for the caster alone
    uint32_t auraBoth = 0;     // an aura row for the caster and one for the target
    uint32_t area = 0;         // an area with a looped sound and a model
    uint32_t thrownArea = 0;   // an area of a spell with speed
    Thing ground;
    Thing late;
    float place[3] = {};
    uint32_t before = 0;
    uint32_t held = 0;
    uint32_t casts = 0;

    // Animations the people of the scene have.
    struct Asks {
        uint32_t spell = 0;
        uint32_t opening = 0;
        uint32_t held = 0;
    };

    Asks kit;            // a cast time, and a kit of animations
    Asks opened;         // a cast time, and an animation that opens another
    Asks openedChannel;  // the same for a channel
    Asks auras[2];       // an animation held while an aura lasts, a different one each, over the legs
    Asks whole;          // the same, of the whole body
    Asks chain;          // a channel whose kit of animations has one that opens another
    Asks fall;           // an aura whose kit has the body fall, then lie
    Asks rise;           // an aura whose kit has the body rise: its fall, backwards
    bool fell = false;
    Asks stays;          // a channel whose animation does not loop
    Asks notCaster;      // an aura with a row for who has it and is not its caster, and a long loop
    Asks both;           // a channel and an aura of one spell, the aura with a long loop
    Asks upper;          // an aura whose kit moves the upper body and whose animation does not say so
    Asks once;           // an aura whose kit is over at the end of its animation
    Asks pose;           // an aura whose kit ends still
    uint32_t poseTime = 0;
    uint32_t other = 0;  // what was played beside the one held
    uint32_t until = 0;
    std::vector<Thing> creatures;
    Thing creature;      // it has another animation in place of the one of `whole`
    Thing lacking;       // it has nothing in place of the one of `lacked`
    Asks lacked;
    Asks blow;           // an aura whose kit holds the upper body still in a blow
    uint32_t blowTime = 0;
    Asks special;        // a channel whose kit holds the body still in a blow with a weapon
    Asks strike;         // a cast whose blow starts in its middle
    uint32_t strikeTime = 0;
    Asks lackedCast;     // a cast time, and an animation a player has nothing in place of
    std::vector<Asks> ended; // the auras that hold an animation, `opening`, and whose end has one, `held`
    Asks end;            // the one of them a creature has both of
    std::vector<Asks> named; // the auras that hold an animation
    std::vector<Asks> marked; // the casts whose first animation leaves a mark on the unit until its end

    // An animation of a unit, and the file its model has it in.
    struct Filed {
        Asks asks;
        Thing* thing = nullptr;
        uint16_t file = 0; // the place of the animation in its model
    };

    Filed comes;         // of an aura that ends before the file is read
    Filed cut;           // of a cast that ends before it, and that leaves a mark
    Filed over;          // of an aura over the legs of who runs
};

Rules s_rules;

uint32_t RowsOf(const SpellVisualRow& visual, uint32_t start, int32_t target) {
    uint32_t count = 0;

    for (const SpellVisualEventRow& row : g_table<SpellVisualEventRow>.Rows()) {
        count += row.visualId == visual.id && row.startEvent == start && (!target || row.targetType == target) ? 1 : 0;
    }

    return count;
}

bool HasEffectOfType(const SpellVisualRow& visual, uint32_t start, uint32_t type, bool loopedSound, int32_t target = 0) {
    for (const SpellVisualEventRow& row : g_table<SpellVisualEventRow>.Rows()) {
        if (row.visualId != visual.id || row.startEvent != start || (target && row.targetType != target)) {
            continue;
        }

        for (const SpellVisualKitEffectRow& effect : g_table<SpellVisualKitEffectRow>.Rows()) {
            if (effect.kitId == static_cast<uint32_t>(row.kitId) && effect.effectType == type && (!loopedSound || SI2::IsSoundKitLooping(static_cast<int32_t>(effect.effect)))) {
                return true;
            }
        }
    }

    return false;
}

} // namespace

void NewerAreaSpells(uint32_t& lasting, uint32_t& thrown) {
    lasting = 0;
    thrown = 0;

    for (const SpellRec& spell : g_table<SpellRec>.Rows()) {
        const SpellVisualRow* visual = NewerVisuals::Of(&spell);

        if (!visual || !HasEffectOfType(*visual, Event::EVENT_AREA_START, SpellVisualKitEffectRow::TYPE_MODEL_ATTACH, false)) {
            continue;
        }

        if (!lasting && HasEffectOfType(*visual, Event::EVENT_AREA_START, SpellVisualKitEffectRow::TYPE_SOUND, true)) {
            lasting = static_cast<uint32_t>(spell.m_ID);
        }

        if (!thrown && spell.m_speed > 5.0f) {
            thrown = static_cast<uint32_t>(spell.m_ID);
        }
    }
}

namespace {

void FindRules() {
    Rules& rules = s_rules;
    rules = Rules();

    for (const SpellRec& spell : g_table<SpellRec>.Rows()) {
        const SpellVisualRow* visual = NewerVisuals::Of(&spell);

        if (!visual) {
            continue;
        }

        const uint32_t id = static_cast<uint32_t>(spell.m_ID);
        const uint32_t onCaster = RowsOf(*visual, Event::EVENT_IMPACT, SpellVisualEventRow::TARGET_CASTER);
        const uint32_t onTarget = RowsOf(*visual, Event::EVENT_IMPACT, SpellVisualEventRow::TARGET_TARGET);
        const uint32_t atPlace = RowsOf(*visual, Event::EVENT_IMPACT, SpellVisualEventRow::TARGET_AREA);
        const uint32_t impacts = RowsOf(*visual, Event::EVENT_IMPACT, 0);
        const bool none = spell.m_speed == 0.0f;

        if (!rules.impact && none && onCaster == 1 && onTarget == 1 && impacts == 2 && HasEffectOfType(*visual, Event::EVENT_IMPACT, SpellVisualKitEffectRow::TYPE_MODEL_ATTACH, false)) {
            rules.impact = id;
        }

        if (!rules.impactCaster && none && onCaster == 1 && impacts == 1) {
            rules.impactCaster = id;
        }

        if (!rules.impactPlace && none && atPlace == 1 && impacts == 1 && HasEffectOfType(*visual, Event::EVENT_IMPACT, SpellVisualKitEffectRow::TYPE_MODEL_ATTACH, false)) {
            rules.impactPlace = id;
        }

        if (AskedAnim anim; !rules.cast && SpellRec::GetCastTime(&spell, 0, 0, 1) > 0 && NewerVisuals::CastingAnim(&spell, true, &anim)) {
            rules.cast = id;
            rules.castAnim = anim.id;
        }

        const uint32_t auras = RowsOf(*visual, Event::EVENT_AURA_START, 0);

        if (RowsOf(*visual, Event::EVENT_AURA_START, SpellVisualEventRow::TARGET_CASTER) == 1 && HasEffectOfType(*visual, Event::EVENT_AURA_START, SpellVisualKitEffectRow::TYPE_MODEL_ATTACH, false, SpellVisualEventRow::TARGET_CASTER)) {
            if (!rules.auraCaster && auras == 1) {
                rules.auraCaster = id;
            } else if (!rules.auraBoth && auras == 2 && RowsOf(*visual, Event::EVENT_AURA_START, SpellVisualEventRow::TARGET_TARGET) == 1) {
                rules.auraBoth = id;
            }
        }
    }

    NewerAreaSpells(rules.area, rules.thrownArea);
    Trace("spells of the rules: impact %u, impact on the caster alone %u, impact at a place %u, cast with animation %u of %u, aura on the caster %u, aura on both %u, area %u, thrown area %u", rules.impact, rules.impactCaster, rules.impactPlace,
        rules.castAnim, rules.cast, rules.auraCaster, rules.auraBoth, rules.area, rules.thrownArea);
    Check(rules.impact && rules.impactCaster && rules.impactPlace && rules.cast && rules.auraCaster && rules.auraBoth && rules.area, "the data has a spell for each rule but the thrown area, which it may lack");
}

/// How many models and sounds the rows of this moment started and still hold on the object, of one kind of target or of any.
uint32_t Held(uint64_t guid, uint32_t start, int32_t target) {
    CGObject_C* object = Object(guid);
    uint32_t count = 0;

    for (const CEffect* effect = object ? object->m_effectList : nullptr; effect; effect = effect->m_next) {
        if (effect->m_newerEvent && effect->m_newerEvent->startEvent == start && (!target || effect->m_newerEvent->targetType == target) && !(effect->m_flags & CEffect::EFFECT_FLAGS::EFFECT_DESTROY_PENDING)) {
            count++;
        }
    }

    return count;
}

uint32_t Torso(uint64_t guid) {
    Unit unit = Unit::From(Object(guid));
    return unit ? Units::GetCurrentTorsoAnimId(unit) : 0;
}

/// What the lower body plays.
uint32_t Legs(uint64_t guid) {
    Unit unit = Unit::From(Object(guid));
    return unit && unit->m_worldModel ? unit->m_worldModel->GetBoneSequenceId(M2_KEY_BONE_NONE) : 0;
}

/// The animations the first row that starts at this moment names, read from the tables; `kit`: by a kit of animations.
Rules::Asks AsksAt(uint32_t spell, const SpellVisualRow& visual, uint32_t start, bool kit) {
    CGObject_C* object = Object(s_cases.a.guid);
    CM2Model* model = object ? object->m_worldModel : nullptr;
    const auto has = [&](int32_t anim) { return anim > 0 && model && model->HasSequence(static_cast<uint32_t>(anim)) && !IsDeadOrDyingAnim(static_cast<uint32_t>(anim)); };

    for (const SpellVisualEventRow& row : g_table<SpellVisualEventRow>.Rows()) {
        if (row.visualId != visual.id || row.startEvent != start) {
            continue;
        }

        for (const SpellVisualKitEffectRow& effect : g_table<SpellVisualKitEffectRow>.Rows()) {
            const SpellVisualAnimRow* anim = effect.kitId == static_cast<uint32_t>(row.kitId) && effect.effectType == SpellVisualKitEffectRow::TYPE_ANIMATION ? g_table<SpellVisualAnimRow>.Find(effect.effect) : nullptr;

            if (!anim) {
                continue;
            }

            if (row.startMinOffsetMs || row.startMaxOffsetMs || (row.targetType == SpellVisualEventRow::TARGET_CASTER && start == Event::EVENT_AURA_START)) {
                return {};
            }

            if (!kit) {
                return has(anim->loopAnimId) ? Rules::Asks{ spell, has(anim->initialAnimId) ? static_cast<uint32_t>(anim->initialAnimId) : 0, static_cast<uint32_t>(anim->loopAnimId) } : Rules::Asks();
            }

            for (const AnimKitSegmentRow& segment : g_table<AnimKitSegmentRow>.Rows()) {
                if (anim->initialAnimId <= 0 && anim->loopAnimId <= 0 && segment.kitId == anim->animKitId && segment.orderIndex == 0) {
                    return has(segment.animId) ? Rules::Asks{ spell, 0, static_cast<uint32_t>(segment.animId) } : Rules::Asks();
                }
            }

            return {};
        }
    }

    return {};
}

/// The first two animations of a kit where the second starts at the end of the first; `backwards`: the only one of a kit,
/// played backwards. All of the body that falls or lies, or none.
Rules::Asks SegmentsAt(uint32_t spell, const SpellVisualRow& visual, uint32_t start, bool lying, bool backwards) {
    CGObject_C* object = Object(s_cases.a.guid);
    CM2Model* model = object ? object->m_worldModel : nullptr;
    const auto has = [&](int32_t anim) { return anim > 0 && model && model->HasSequence(static_cast<uint32_t>(anim)) && (IsDeadOrDyingAnim(static_cast<uint32_t>(anim)) != 0) == lying; };

    for (const SpellVisualEventRow& row : g_table<SpellVisualEventRow>.Rows()) {
        for (const SpellVisualKitEffectRow& effect : g_table<SpellVisualKitEffectRow>.Rows()) {
            const bool here = row.visualId == visual.id && row.startEvent == start && effect.kitId == static_cast<uint32_t>(row.kitId) && effect.effectType == SpellVisualKitEffectRow::TYPE_ANIMATION;
            const SpellVisualAnimRow* anim = here ? g_table<SpellVisualAnimRow>.Find(effect.effect) : nullptr;

            if (!anim || anim->initialAnimId > 0 || anim->loopAnimId > 0) {
                continue;
            }

            const AnimKitSegmentRow* parts[2] = {};
            uint32_t count = 0;

            for (const AnimKitSegmentRow& segment : g_table<AnimKitSegmentRow>.Rows()) {
                if (segment.kitId == anim->animKitId) {
                    count++;

                    if (segment.orderIndex < 2) {
                        parts[segment.orderIndex] = &segment;
                    }
                }
            }

            if (backwards && count == 1 && parts[0] && parts[0]->speed < 0.0f && has(parts[0]->animId)) {
                return { spell, static_cast<uint32_t>(parts[0]->animId), 0 };
            }

            if (!backwards && count == 2 && parts[0] && parts[1] && has(parts[0]->animId) && has(parts[1]->animId) && parts[0]->animId != parts[1]->animId && !parts[0]->endCondition && parts[1]->startCondition == 2 && !parts[1]->startConditionParam) {
                return { spell, static_cast<uint32_t>(parts[0]->animId), static_cast<uint32_t>(parts[1]->animId) };
            }
        }
    }

    return {};
}

float SpeedOf(uint64_t guid) {
    Unit unit = Unit::From(Object(guid));
    return unit && unit->m_worldModel ? unit->m_worldModel->GetBoneSequenceSpeed(M2_KEY_BONE_NONE) : 0.0f;
}

void FindAnimations() {
    Rules& rules = s_rules;

    for (const SpellRec& spell : g_table<SpellRec>.Rows()) {
        const SpellVisualRow* visual = NewerVisuals::Of(&spell);

        if (!visual) {
            continue;
        }

        const uint32_t id = static_cast<uint32_t>(spell.m_ID);
        const bool lasts = SpellRec::GetCastTime(&spell, 0, 0, 1) > 0;

        if (!rules.kit.spell && lasts) {
            rules.kit = AsksAt(id, *visual, Event::EVENT_PRECAST_START, true);
        }

        for (Rules::Asks* opened : { &rules.opened, &rules.openedChannel }) {
            if (!opened->spell && (lasts || opened == &rules.openedChannel)) {
                const Rules::Asks asks = AsksAt(id, *visual, opened == &rules.opened ? Event::EVENT_PRECAST_START : Event::EVENT_CHANNEL_START, false);

                if (asks.opening && asks.opening != asks.held) {
                    *opened = asks;
                }
            }
        }

        if (!rules.auras[1].spell) {
            const Rules::Asks asks = AsksAt(id, *visual, Event::EVENT_AURA_START, false);

            if (asks.held && IsUpperBodyAnim(asks.held) && asks.held != rules.auras[0].held) {
                rules.auras[rules.auras[0].spell ? 1 : 0] = asks;
            }
        }
    }

    for (const SpellRec& spell : g_table<SpellRec>.Rows()) {
        const SpellVisualRow* visual = NewerVisuals::Of(&spell);

        if (!visual) {
            continue;
        }

        const uint32_t id = static_cast<uint32_t>(spell.m_ID);

        if (!rules.whole.spell) {
            const Rules::Asks asks = AsksAt(id, *visual, Event::EVENT_AURA_START, false);
            rules.whole = asks.held && !IsUpperBodyAnim(asks.held) && !IsLocomotionAnimId(asks.held) ? asks : Rules::Asks();
        }

        if (!rules.chain.spell) {
            rules.chain = SegmentsAt(id, *visual, Event::EVENT_CHANNEL_START, false, false);
        }

        if (!rules.fall.spell) {
            rules.fall = SegmentsAt(id, *visual, Event::EVENT_AURA_START, true, false);
        }

        if (!rules.rise.spell) {
            rules.rise = SegmentsAt(id, *visual, Event::EVENT_AURA_START, true, true);
        }
    }

    for (const Rules::Asks* asks : { &rules.kit, &rules.opened, &rules.openedChannel, &rules.auras[0], &rules.auras[1], &rules.whole, &rules.chain, &rules.fall, &rules.rise }) {
        Trace("spell %u: opening %u, held %u", asks->spell, asks->opening, asks->held);
        Check(asks->spell != 0, "the data has a spell for each of the animations");
    }
}

/// The segments of the kit of animations of the first row that starts at this moment, in their order; none when the row waits.
std::vector<const AnimKitSegmentRow*> PartsAt(const SpellVisualRow& visual, uint32_t start, int32_t target) {
    std::vector<const AnimKitSegmentRow*> parts;

    for (const SpellVisualEventRow& row : g_table<SpellVisualEventRow>.Rows()) {
        if (row.visualId != visual.id || row.startEvent != start || row.targetType != target || row.startMinOffsetMs || row.startMaxOffsetMs) {
            continue;
        }

        for (const SpellVisualKitEffectRow& effect : g_table<SpellVisualKitEffectRow>.Rows()) {
            const SpellVisualAnimRow* anim = effect.kitId == static_cast<uint32_t>(row.kitId) && effect.effectType == SpellVisualKitEffectRow::TYPE_ANIMATION ? g_table<SpellVisualAnimRow>.Find(effect.effect) : nullptr;

            if (!anim || anim->initialAnimId > 0 || anim->loopAnimId > 0) {
                continue;
            }

            for (const AnimKitSegmentRow& segment : g_table<AnimKitSegmentRow>.Rows()) {
                if (segment.kitId == anim->animKitId) {
                    parts.push_back(&segment);
                }
            }

            std::sort(parts.begin(), parts.end(), [](const AnimKitSegmentRow* a, const AnimKitSegmentRow* b) { return a->orderIndex < b->orderIndex; });
            return parts;
        }
    }

    return parts;
}

/// Whether a segment moves the full body and no part of it apart, or a part alone; false for both when its bones are not known.
bool Moves(const AnimKitSegmentRow& segment, bool full) {
    uint32_t sets[2] = {};

    for (const AnimKitBonesRow& row : g_table<AnimKitBonesRow>.Rows()) {
        if (row.configId == segment.configId) {
            sets[row.boneSet == AnimKitBonesRow::FULL_BODY ? 1 : 0]++;
        }
    }

    return sets[full ? 1 : 0] && !sets[full ? 0 : 1];
}

/// The length of an animation of the model of A, 0 when it has none; and whether it plays on when it is over.
uint32_t LengthOf(int32_t anim, bool* loops = nullptr) {
    CGObject_C* object = Object(s_cases.a.guid);
    CM2Model* model = object ? object->m_worldModel : nullptr;

    if (anim <= 0 || !model || !model->HasSequence(static_cast<uint32_t>(anim))) {
        return 0;
    }

    M2SequenceInfo info = {};
    model->GetSequenceInfo(static_cast<uint32_t>(anim), 0, info);

    if (loops) {
        *loops = !(info.m_flags & ModelSequence::F_NOT_LOOPING);
    }

    return info.m_duration;
}

void FindKits() {
    Rules& rules = s_rules;

    for (const SpellRec& spell : g_table<SpellRec>.Rows()) {
        const SpellVisualRow* visual = NewerVisuals::Of(&spell);

        if (!visual) {
            continue;
        }

        const uint32_t id = static_cast<uint32_t>(spell.m_ID);
        const auto one = [&](const std::vector<const AnimKitSegmentRow*>& parts, Rules::Asks& asks, auto&& fits) {
            if (!asks.spell && parts.size() == 1 && parts[0]->speed == 1.0f && LengthOf(parts[0]->animId) && !IsDeadOrDyingAnim(static_cast<uint32_t>(parts[0]->animId)) && !IsLocomotionAnimId(static_cast<uint32_t>(parts[0]->animId)) &&
                fits(*parts[0])) {
                asks = { id, 0, static_cast<uint32_t>(parts[0]->animId) };
            }
        };
        const auto over = [](const AnimKitSegmentRow& part) { return part.endCondition == AnimKitSegmentRow::END_WITH_ANIMATION && part.loopToSegment == AnimKitSegmentRow::NO_SEGMENT; };
        const auto whole = [&](const AnimKitSegmentRow& part) { return !over(part) && Moves(part, true) && !IsUpperBodyAnim(static_cast<uint32_t>(part.animId)) && LengthOf(part.animId) > 1200; };
        const std::vector<const AnimKitSegmentRow*> ofAura = PartsAt(*visual, Event::EVENT_AURA_START, SpellVisualEventRow::TARGET_TARGET);
        const bool channels = HasEvent(*visual, Event::EVENT_CHANNEL_START);

        one(PartsAt(*visual, Event::EVENT_CHANNEL_START, SpellVisualEventRow::TARGET_TARGET), rules.stays, [&](const AnimKitSegmentRow& part) {
            bool loops = true;
            LengthOf(part.animId, &loops);
            return !over(part) && !loops;
        });
        one(ofAura, rules.upper, [&](const AnimKitSegmentRow& part) { return !over(part) && Moves(part, false) && !IsUpperBodyAnim(static_cast<uint32_t>(part.animId)); });
        one(ofAura, rules.once, over);

        if (ofAura.empty() && !channels) {
            one(PartsAt(*visual, Event::EVENT_AURA_START, SpellVisualEventRow::TARGET_TARGET_NOT_CASTER), rules.notCaster, whole);
        }

        if (!rules.both.spell && channels) {
            const Rules::Asks asks = AsksAt(id, *visual, Event::EVENT_AURA_START, false);
            rules.both = asks.held && !IsUpperBodyAnim(asks.held) && LengthOf(static_cast<int32_t>(asks.held)) > 1200 ? asks : Rules::Asks();
        }

        if (!rules.pose.spell && ofAura.size() > 1 && ofAura[1]->speed == 0.0f && ofAura[1]->startCondition == AnimKitSegmentRow::START_AFTER_SEGMENT && LengthOf(ofAura[0]->animId) && LengthOf(ofAura[1]->animId)) {
            rules.pose = { id, static_cast<uint32_t>(ofAura[0]->animId), static_cast<uint32_t>(ofAura[1]->animId) };
            rules.poseTime = ofAura[1]->startTime;
        }
    }

    for (const Rules::Asks* asks : { &rules.stays, &rules.notCaster, &rules.both, &rules.upper, &rules.once, &rules.pose }) {
        Trace("spell %u: opening %u, held %u of %u ms", asks->spell, asks->opening, asks->held, LengthOf(static_cast<int32_t>(asks->held)));
        Check(asks->spell != 0, "the data has a spell for each of the kits");
    }
}

/// An aura whose kit holds an animation this model has nothing in place of.
Rules::Asks LackedBy(CM2Model& model) {
    for (const SpellRec& spell : g_table<SpellRec>.Rows()) {
        const SpellVisualRow* visual = NewerVisuals::Of(&spell);

        if (!visual) {
            continue;
        }

        const std::vector<const AnimKitSegmentRow*> parts = PartsAt(*visual, Event::EVENT_AURA_START, SpellVisualEventRow::TARGET_TARGET);

        if (parts.size() == 1 && parts[0]->animId > 0 && Moves(*parts[0], true) && model.ResolveSequenceFallback(static_cast<uint32_t>(parts[0]->animId)) == ANIM_STAND) {
            return { static_cast<uint32_t>(spell.m_ID), 0, static_cast<uint32_t>(parts[0]->animId) };
        }
    }

    return {};
}

/// The animation of the model the lower body plays, whatever was asked of it.
uint32_t PlayedBy(const Thing& thing) {
    CGObject_C* object = Object(thing.guid);
    return object && object->m_worldModel ? object->m_worldModel->GetBoneSequenceAnimId(M2_KEY_BONE_NONE, nullptr) : INVALID_ANIMATION;
}

uint32_t KitsStarted() {
    return NewerVisuals::Counted().events;
}

const SpellVisualRow& VisualOf(uint32_t id) {
    return *NewerVisuals::Of(g_table<SpellRec>.Find(static_cast<int32_t>(id)));
}

} // namespace

// The same packet as SendGo, with who was missed and the place the spell was cast at.
void SendGoAt(uint64_t caster, uint8_t castCount, uint32_t spell, const std::vector<uint64_t>& hits, const std::vector<uint64_t>& misses, const float* place, uint32_t serverTime) {
    Out out;
    out.Packed(caster).Packed(caster).U8(castCount).U32(spell).U32(PendingSpellCastData::CAST_NONE).U32(serverTime);
    out.U8(static_cast<uint8_t>(hits.size()));

    for (uint64_t hit : hits) {
        out.U64(hit);
    }

    out.U8(static_cast<uint8_t>(misses.size()));

    for (uint64_t miss : misses) {
        out.U64(miss).U8(MISS_RESIST);
    }

    const uint64_t target = !hits.empty() ? hits[0] : !misses.empty() ? misses[0] : 0;
    out.U32(static_cast<uint32_t>(SPELL_TARGET_TYPE::TARGET_FLAG_UNIT) | (place ? static_cast<uint32_t>(SPELL_TARGET_TYPE::TARGET_FLAG_DEST_LOCATION) : 0)).Packed(target);

    if (place) {
        out.Packed(0).F32(place[0]).F32(place[1]).F32(place[2]).U8(0);
    }

    out.Send(SMSG_SPELL_GO);
}

/// B runs from where it stands, or stops where its run of this many seconds brought it.
static void Run(bool runs, float seconds) {
    Place& place = s_cases.b.place;
    place.x += std::cos(place.facing) * 7.0f * seconds;
    place.y += std::sin(place.facing) * 7.0f * seconds;
    SendPlayerMove(runs ? MSG_MOVE_START_FORWARD : MSG_MOVE_STOP, s_cases.b, runs ? MOVEMENTFLAG_FORWARD : 0, place.x, place.y, place.z, place.facing);
}

static void CheckWhole(const char* when) {
    const uint32_t held = s_rules.whole.held;
    Check(Legs(s_cases.b.guid) == held && Torso(s_cases.b.guid) == held, "%s: the whole body of B holds animation %u (legs %u, upper body %u)", when, held, Legs(s_cases.b.guid), Torso(s_cases.b.guid));
}

static void CheckFree(const char* when, bool runs) {
    const uint32_t legs = Legs(s_cases.b.guid);
    const uint32_t torso = Torso(s_cases.b.guid);
    Check((IsLocomotionAnimId(legs) != 0) == runs && legs != s_rules.whole.held && torso == legs, "%s: B %s (legs %u, upper body %u)", when, runs ? "runs" : "stands", legs, torso);
}

/// An aura that holds the whole body, on who stands, runs, swings, casts and stops, and its end on who stands and on who runs.
static void StepsWholeBody(Script& script) {
    const auto aura = [](bool has) { SendAuras(s_cases.b.guid, { has ? AuraSlot{ 0, s_rules.whole.spell, BUFF, 80, 1, s_cases.a.guid, 60000 } : AuraSlot{ 0, 0, 0, 0, 0, 0, 0 } }, false); };
    script.After(500, "B has an aura that holds the whole body", [aura] {
        s_cases.b.place.facing += 3.14159f;
        aura(true);
    });
    script.After(500, "B starts to run", [] {
        CheckWhole("standing");
        Run(true, 0.0f);
    });
    script.After(500, "B swings", [] {
        CheckWhole("running");
        SendAttackStart(s_cases.b.guid, s_cases.a.guid);
        SendSwing(s_cases.b.guid, s_cases.a.guid, HIT_INFO_FLAGS::HIT_INFO_FLAG_AFFECTS_VICTIM, 10, VS_WOUND);
    });
    script.After(200, "B stops", [] {
        CheckWhole("in a swing on the run");
        Run(false, 0.7f);
    });
    script.After(500, "B swings again", [] {
        CheckWhole("stopped");
        SendSwing(s_cases.b.guid, s_cases.a.guid, HIT_INFO_FLAGS::HIT_INFO_FLAG_AFFECTS_VICTIM, 10, VS_WOUND);
    });
    script.After(200, "B casts", [] {
        CheckWhole("in a swing");
        SendAttackStop(s_cases.b.guid, s_cases.a.guid, false);
        SendSpellStart(s_cases.b.guid, ++s_cases.casts, s_rules.cast, 5000, s_cases.a.guid);
    });
    script.After(300, "the cast is interrupted", [] {
        CheckWhole("in a cast");
        SendSpellFailure(s_cases.b.guid, s_cases.casts, s_rules.cast, static_cast<uint8_t>(SpellCastResult::SPELL_FAILED_INTERRUPTED));
    });
    script.After(500, "the aura ends", [aura] {
        CheckWhole("after the cast");
        aura(false);
    });
    script.After(500, "B runs, and has the aura again", [aura] {
        CheckFree("the aura ended", false);
        Run(true, 0.0f);
        aura(true);
    });
    script.After(500, "the aura ends on the run", [aura] {
        CheckWhole("running");
        aura(false);
    });
    script.After(400, "B stops", [] {
        CheckFree("the aura ended on the run", true);
        Run(false, 0.9f);
    });
    script.After(500, "B stands", [] { CheckFree("stopped without the aura", false); });
}

/// A kit of animations where one opens the next, for a channel and for an aura, and one played backwards.
static void StepsSegments(Script& script) {
    script.After(500, "A channels with a kit of animations of two", [] {
        SetChannelFields(s_cases.a, s_rules.chain.spell, s_cases.b.guid);
        SendChannelStart(s_cases.a.guid, s_rules.chain.spell, 20000);
    });
    script.After(100, "100 ms later", [] { Check(Torso(s_cases.a.guid) == s_rules.chain.opening, "A plays animation %u, the first of the kit (%u)", s_rules.chain.opening, Torso(s_cases.a.guid)); });
    script.When("the last follows", [] { return Torso(s_cases.a.guid) == s_rules.chain.held; }, 6000);
    script.After(1500, "A stops, C has an aura under which it falls", [] {
        Check(Torso(s_cases.a.guid) == s_rules.chain.held, "A holds animation %u, the last of the kit (%u)", s_rules.chain.held, Torso(s_cases.a.guid));
        SendChannelUpdate(s_cases.a.guid, 0);
        SetChannelFields(s_cases.a, 0, 0);
        SendAuras(s_cases.c.guid, { { 0, s_rules.fall.spell, BUFF, 80, 1, s_cases.a.guid, 60000 } }, false);
    });
    script.After(200, "C falls", [] { Check(Torso(s_cases.c.guid) == s_rules.fall.opening, "C falls with animation %u (%u)", s_rules.fall.opening, Torso(s_cases.c.guid)); });
    script.When("C lies", [] { return Torso(s_cases.c.guid) == s_rules.fall.held; }, 6000);
    script.After(1300, "1.3 s later", [] { Check(Torso(s_cases.c.guid) == s_rules.fall.held, "C still lies (%u)", Torso(s_cases.c.guid)); });
    script.After(1500, "C goes out of sight", [] {
        Check(Torso(s_cases.c.guid) == s_rules.fall.held, "C did not fall again (%u)", Torso(s_cases.c.guid));
        Update().OutOfRange({ s_cases.c.guid }).Send();
    });
    script.After(500, "C comes back with the aura", [] {
        Update().Create(s_cases.c).Send();
        SendAuras(s_cases.c.guid, { { 0, s_rules.fall.spell, BUFF, 80, 1, s_cases.a.guid, 60000 } }, true);
    });
    script.When("C lies", [] {
        s_rules.fell = s_rules.fell || Torso(s_cases.c.guid) == s_rules.fall.opening;
        return HasObject(s_cases.c.guid) && Torso(s_cases.c.guid) == s_rules.fall.held;
    }, 8000, [] {
        Check(!s_rules.fell, "C did not fall in sight");
        SendAuras(s_cases.c.guid, { { 0, 0, 0, 0, 0, 0, 0 } }, false);
    });
    script.After(700, "C has an aura under which it rises", [] {
        Check(Torso(s_cases.c.guid) == ANIM_STAND, "C stands without the aura (%u)", Torso(s_cases.c.guid));
        SendAuras(s_cases.c.guid, { { 0, s_rules.rise.spell, BUFF, 80, 1, s_cases.a.guid, 60000 } }, false);
    });
    script.After(200, "C rises", [] { Check(Torso(s_cases.c.guid) == s_rules.rise.opening && SpeedOf(s_cases.c.guid) < 0.0f, "C plays animation %u backwards (%u, speed %g)", s_rules.rise.opening, Torso(s_cases.c.guid), SpeedOf(s_cases.c.guid)); });
    script.When("C stands", [] { return Torso(s_cases.c.guid) == ANIM_STAND; }, 6000);
    script.After(1500, "C still stands", [] {
        Check(Torso(s_cases.c.guid) == ANIM_STAND && SpeedOf(s_cases.c.guid) > 0.0f, "C stands with the aura (%u, speed %g)", Torso(s_cases.c.guid), SpeedOf(s_cases.c.guid));
        SendAuras(s_cases.c.guid, { { 0, 0, 0, 0, 0, 0, 0 } }, false);
    });
}

/// The animations a visual asks for: a kit of animations, the one that opens another, the one of an aura.
static void StepsAnimations(Script& script) {
    script.After(500, "A starts a cast of 5 s whose animation is a kit of animations", [] {
        FindAnimations();
        SendSpellStart(s_cases.a.guid, ++s_cases.casts, s_rules.kit.spell, 5000, s_cases.b.guid);
    });
    script.After(200, "200 ms later", [] {
        Check(Torso(s_cases.a.guid) == s_rules.kit.held, "A plays animation %u, the first of the kit (%u)", s_rules.kit.held, Torso(s_cases.a.guid));
        SendSpellFailure(s_cases.a.guid, s_cases.casts, s_rules.kit.spell, static_cast<uint8_t>(SpellCastResult::SPELL_FAILED_INTERRUPTED));
    });

    // ---- One that opens another: once, then the other for as long as the cast or the channel lasts.
    script.After(1000, "A starts a cast of 9 s with an animation that opens another", [] {
        SendSpellStart(s_cases.a.guid, ++s_cases.casts, s_rules.opened.spell, 9000, s_cases.b.guid);
    });
    script.After(100, "100 ms later", [] { Check(Torso(s_cases.a.guid) == s_rules.opened.opening, "A plays animation %u, which opens the other (%u)", s_rules.opened.opening, Torso(s_cases.a.guid)); });
    script.When("the other follows", [] { return Torso(s_cases.a.guid) == s_rules.opened.held; }, 5000);
    script.After(2500, "2.5 s later", [] {
        Check(Torso(s_cases.a.guid) == s_rules.opened.held, "A holds animation %u (%u)", s_rules.opened.held, Torso(s_cases.a.guid));
        SendSpellFailure(s_cases.a.guid, s_cases.casts, s_rules.opened.spell, static_cast<uint8_t>(SpellCastResult::SPELL_FAILED_INTERRUPTED));
    });
    script.After(1000, "after the interruption, A channels with an animation that opens another", [] {
        Check(Torso(s_cases.a.guid) != s_rules.opened.held, "A no longer holds animation %u (%u)", s_rules.opened.held, Torso(s_cases.a.guid));
        SetChannelFields(s_cases.a, s_rules.openedChannel.spell, s_cases.b.guid);
        SendChannelStart(s_cases.a.guid, s_rules.openedChannel.spell, 20000);
    });
    script.After(100, "100 ms later", [] { Check(Torso(s_cases.a.guid) == s_rules.openedChannel.opening, "A plays animation %u, which opens the other (%u)", s_rules.openedChannel.opening, Torso(s_cases.a.guid)); });
    script.When("the other follows", [] { return Torso(s_cases.a.guid) == s_rules.openedChannel.held; }, 5000);
    script.After(1000, "A stops", [] {
        Check(Torso(s_cases.a.guid) == s_rules.openedChannel.held, "A holds animation %u (%u)", s_rules.openedChannel.held, Torso(s_cases.a.guid));
        SendChannelUpdate(s_cases.a.guid, 0);
        SetChannelFields(s_cases.a, 0, 0);
    });
    script.After(1500, "the channel is over, B has an aura with an animation", [] {
        Check(Torso(s_cases.a.guid) != s_rules.openedChannel.held, "A no longer holds animation %u (%u)", s_rules.openedChannel.held, Torso(s_cases.a.guid));
        SendAuras(s_cases.b.guid, { { 0, s_rules.auras[0].spell, BUFF, 80, 1, s_cases.a.guid, 60000 } }, false);
    });

    // ---- The one of an aura: for as long as it lasts, under a cast, under a swing, over the legs that run.
    script.After(3000, "3 s later, a second aura", [] {
        Check(Torso(s_cases.b.guid) == s_rules.auras[0].held && Legs(s_cases.b.guid) == s_rules.auras[0].held, "B holds animation %u of the aura (%u, %u)", s_rules.auras[0].held, Torso(s_cases.b.guid), Legs(s_cases.b.guid));
        SendAuras(s_cases.b.guid, { { 1, s_rules.auras[1].spell, BUFF, 80, 1, s_cases.a.guid, 60000 } }, false);
    });
    script.After(500, "the second ends", [] {
        Check(Torso(s_cases.b.guid) == s_rules.auras[1].held, "B holds animation %u of the last aura (%u)", s_rules.auras[1].held, Torso(s_cases.b.guid));
        SendAuras(s_cases.b.guid, { { 1, 0, 0, 0, 0, 0, 0 } }, false);
    });
    script.After(500, "B casts", [] {
        Check(Torso(s_cases.b.guid) == s_rules.auras[0].held, "B holds animation %u again (%u)", s_rules.auras[0].held, Torso(s_cases.b.guid));
        SendSpellStart(s_cases.b.guid, ++s_cases.casts, s_rules.cast, 5000, s_cases.a.guid);
    });
    script.After(300, "the cast is interrupted", [] {
        Check(Torso(s_cases.b.guid) == s_rules.castAnim, "B plays animation %u of the cast (%u)", s_rules.castAnim, Torso(s_cases.b.guid));
        SendSpellFailure(s_cases.b.guid, s_cases.casts, s_rules.cast, static_cast<uint8_t>(SpellCastResult::SPELL_FAILED_INTERRUPTED));
    });
    script.When("the aura has B again", [] { return Torso(s_cases.b.guid) == s_rules.auras[0].held; }, 2000, [] {
        SendAttackStart(s_cases.b.guid, s_cases.a.guid);
        SendSwing(s_cases.b.guid, s_cases.a.guid, HIT_INFO_FLAGS::HIT_INFO_FLAG_AFFECTS_VICTIM, 10, VS_WOUND);
    });
    script.After(200, "B swings", [] { Check(IsMeleeAttackAnim(Torso(s_cases.b.guid)), "the swing shows (%u)", Torso(s_cases.b.guid)); });
    script.When("the aura has B again, in the fight", [] { return Torso(s_cases.b.guid) == s_rules.auras[0].held; }, 4000, [] {
        SendAttackStop(s_cases.b.guid, s_cases.a.guid, false);
        const Place& place = s_cases.b.place;
        SendPlayerMove(MSG_MOVE_START_FORWARD, s_cases.b, MOVEMENTFLAG_FORWARD, place.x, place.y, place.z, place.facing);
    });
    script.After(500, "B runs", [] {
        Check(IsLocomotionAnimId(Legs(s_cases.b.guid)) && Torso(s_cases.b.guid) == s_rules.auras[0].held, "the legs run (%u) and the upper body holds animation %u (%u)", Legs(s_cases.b.guid), s_rules.auras[0].held, Torso(s_cases.b.guid));
        Place& place = s_cases.b.place;
        place.x += std::cos(place.facing) * 3.5f;
        place.y += std::sin(place.facing) * 3.5f;
        SendPlayerMove(MSG_MOVE_STOP, s_cases.b, 0, place.x, place.y, place.z, place.facing);
    });
    script.After(1500, "B stopped, and dies", [] {
        Check(Torso(s_cases.b.guid) == s_rules.auras[0].held && Legs(s_cases.b.guid) == s_rules.auras[0].held, "B holds animation %u whole again (%u, %u)", s_rules.auras[0].held, Torso(s_cases.b.guid), Legs(s_cases.b.guid));
        Dies(s_cases.b);
    });
    script.After(500, "B is dead", [] {
        Check(IsDeadOrDyingAnim(Torso(s_cases.b.guid)), "B lies (%u)", Torso(s_cases.b.guid));
        s_cases.b.Set(F_UNIT_HEALTH, 12000).Set(F_UNIT_DYNAMIC_FLAGS, 0);
        Update().Values(s_cases.b, { F_UNIT_HEALTH, F_UNIT_DYNAMIC_FLAGS }).Send();
        SendAuras(s_cases.b.guid, { { 0, 0, 0, 0, 0, 0, 0 } }, false);
    });
    script.After(500, "B lives again without the aura, C has it and goes out of sight", [] {
        Check(Torso(s_cases.b.guid) != s_rules.auras[0].held && !IsDeadOrDyingAnim(Torso(s_cases.b.guid)), "B no longer holds animation %u (%u)", s_rules.auras[0].held, Torso(s_cases.b.guid));
        Update().OutOfRange({ s_cases.c.guid }).Send();
    });
    script.After(500, "C comes with the aura", [] {
        Update().Create(s_cases.c).Send();
        SendAuras(s_cases.c.guid, { { 0, s_rules.auras[0].spell, BUFF, 80, 1, s_cases.a.guid, 60000 } }, false);
    });
    script.When("C holds the animation of the aura", [] { return HasObject(s_cases.c.guid) && Torso(s_cases.c.guid) == s_rules.auras[0].held; }, 8000, [] {
        SendAuras(s_cases.c.guid, { { 0, 0, 0, 0, 0, 0, 0 } }, false);
    });
    script.After(500, "the aura of C ended", [] { Check(Torso(s_cases.c.guid) != s_rules.auras[0].held, "C no longer holds animation %u (%u)", s_rules.auras[0].held, Torso(s_cases.c.guid)); });
}

static AuraSlot Has(uint32_t spell) {
    return { 0, spell, BUFF, 80, 1, s_cases.a.guid, 60000 };
}

static const AuraSlot NO_AURA = { 0, 0, 0, 0, 0, 0, 0 };

static void Channels(Thing& unit, uint32_t spell, uint64_t target) {
    if (spell) {
        SetChannelFields(unit, spell, target);
        SendChannelStart(unit.guid, spell, 20000);
    } else {
        SendChannelUpdate(unit.guid, 0);
        SetChannelFields(unit, 0, 0);
    }
}

/// Every frame of this time: `other` gets the last animation played beside this one, once this one was seen.
static void Watch(Script& script, const char* text, const Thing& unit, const uint32_t& anim, uint32_t ms) {
    script.After(0, text, [] { s_rules.until = s_rules.other = 0; });
    script.When(text, [&unit, &anim, ms] {
        const uint32_t now = ClockNow();
        const uint32_t played = Torso(unit.guid);

        if (!s_rules.until && played == anim) {
            s_rules.until = now + ms;
        } else if (s_rules.until && played != anim) {
            s_rules.other = played;
        }

        return s_rules.until && static_cast<int32_t>(now - s_rules.until) >= 0;
    }, ms + 6000);
}

/// What holds an animation ends: who stands stands at once, whatever is left of the animation.
static void StepsEnds(Script& script) {
    static const auto stands = [](const Thing& unit, const char* after) { Check(Torso(unit.guid) == ANIM_STAND && Legs(unit.guid) == ANIM_STAND, "it stands after %s (legs %u, upper body %u)", after, Legs(unit.guid), Torso(unit.guid)); };
    static const uint32_t STAND = ANIM_STAND;
    script.After(500, "A channels with an animation that does not loop", [] {
        FindKits();
        Channels(s_cases.a, s_rules.stays.spell, s_cases.b.guid);
    });
    Watch(script, "the animation is over, and a second more", s_cases.a, s_rules.stays.held, 4000);
    script.After(0, "the channel ends", [] {
        Check(Torso(s_cases.a.guid) == s_rules.stays.held, "A is still in animation %u (%u)", s_rules.stays.held, Torso(s_cases.a.guid));
        Channels(s_cases.a, 0, 0);
    });
    script.After(150, "150 ms later, A channels on its knees", [] {
        stands(s_cases.a, "the channel");
        Channels(s_cases.a, s_rules.chain.spell, s_cases.b.guid);
    });
    Watch(script, "three loops of the kneeling", s_cases.a, s_rules.chain.held, 5200);
    script.After(0, "the channel ends", [] {
        Check(s_rules.other == 0 && Torso(s_cases.a.guid) == s_rules.chain.held, "A stayed in animation %u of %u ms (%u, %u between)", s_rules.chain.held, LengthOf(static_cast<int32_t>(s_rules.chain.held)), Torso(s_cases.a.guid), s_rules.other);
        Channels(s_cases.a, 0, 0);
    });
    script.After(150, "150 ms later, B has an aura whose animation is long", [] {
        stands(s_cases.a, "the channel");
        SendAuras(s_cases.b.guid, { Has(s_rules.whole.spell) }, false);
    });
    script.After(700, "the aura ends", [] {
        Check(Torso(s_cases.b.guid) == s_rules.whole.held, "B holds animation %u (%u)", s_rules.whole.held, Torso(s_cases.b.guid));
        SendAuras(s_cases.b.guid, { NO_AURA }, false);
    });
    script.After(150, "150 ms later, B has an aura for who is not its caster", [] {
        stands(s_cases.b, "the aura");
        SendAuras(s_cases.b.guid, { Has(s_rules.notCaster.spell) }, true);
    });
    script.After(700, "all the auras of B are said again, and it is not among them", [] {
        Check(Torso(s_cases.b.guid) == s_rules.notCaster.held, "B holds animation %u (%u)", s_rules.notCaster.held, Torso(s_cases.b.guid));
        SendAuras(s_cases.b.guid, {}, true);
    });
    script.After(150, "150 ms later, B channels a spell of which it has the aura", [] {
        stands(s_cases.b, "the aura for who is not its caster");
        SendAuras(s_cases.b.guid, { Has(s_rules.both.spell) }, false);
        Channels(s_cases.b, s_rules.both.spell, s_cases.b.guid);
    });
    script.After(700, "the channel ends, and the aura with it", [] {
        Check(Torso(s_cases.b.guid) == s_rules.both.held, "B holds animation %u (%u)", s_rules.both.held, Torso(s_cases.b.guid));
        Channels(s_cases.b, 0, 0);
        SendAuras(s_cases.b.guid, { NO_AURA }, false);
    });
    script.After(150, "150 ms later, C has an aura whose animation is played once", [] {
        stands(s_cases.b, "the channel and the aura");
        SendAuras(s_cases.c.guid, { Has(s_rules.once.spell) }, false);
    });
    script.After(150, "it plays", [] { Check(Torso(s_cases.c.guid) == s_rules.once.held, "C plays animation %u (%u)", s_rules.once.held, Torso(s_cases.c.guid)); });
    Watch(script, "C stands under the aura", s_cases.c, STAND, 4000);
    script.After(0, "the aura ends", [] {
        Check(s_rules.other == 0, "C did not play it again (%u)", s_rules.other);
        SendAuras(s_cases.c.guid, { NO_AURA }, false);
    });
}

/// The bones of a kit and its pose, over the legs that run.
static void StepsBones(Script& script) {
    static const auto poseHeld = [](const char* when) {
        Unit unit = Unit::From(Object(s_cases.c.guid));
        M2BoneSequenceInfo info = {};

        if (unit && unit->m_worldModel) {
            unit->m_worldModel->GetBoneSequenceInfo(M2_KEY_BONE_NONE, info);
        }

        Trace("%s: animation %u at speed %g, time %u, started %u", when, info.m_sequenceId, info.m_speed, info.m_time, info.m_startTime);
        Check(info.m_sequenceId == s_rules.pose.held && std::fabs(info.m_speed) < 0.01f && info.m_time >= s_rules.poseTime && info.m_time < s_rules.poseTime + 20, "%s: C is still at %u ms of animation %u (%u at %u ms, speed %g)", when, s_rules.poseTime,
            s_rules.pose.held, info.m_sequenceId, info.m_time, info.m_speed);
    };
    script.After(500, "B runs with an aura whose kit moves the upper body", [] {
        SendAuras(s_cases.b.guid, { Has(s_rules.upper.spell) }, false);
        Run(true, 0.0f);
    });
    script.After(500, "B stops", [] {
        Check(IsLocomotionAnimId(Legs(s_cases.b.guid)) && Torso(s_cases.b.guid) == s_rules.upper.held, "the legs of B run and its upper body holds animation %u (%u, %u)", s_rules.upper.held, Legs(s_cases.b.guid), Torso(s_cases.b.guid));
        Run(false, 0.5f);
    });
    script.After(700, "B stands, C has an aura that ends in a pose", [] {
        Check(Torso(s_cases.b.guid) == s_rules.upper.held && Legs(s_cases.b.guid) == s_rules.upper.held, "B holds animation %u whole (%u, %u)", s_rules.upper.held, Legs(s_cases.b.guid), Torso(s_cases.b.guid));
        SendAuras(s_cases.b.guid, { NO_AURA }, false);
        SendAuras(s_cases.c.guid, { Has(s_rules.pose.spell) }, false);
    });
    script.When("C is in the pose", [] { return Torso(s_cases.c.guid) == s_rules.pose.held && std::fabs(SpeedOf(s_cases.c.guid)) < 0.01f; }, 9000, [] { poseHeld("at once"); });
    script.After(2500, "2.5 s later", [] {
        poseHeld("2.5 s later");
        SendAuras(s_cases.c.guid, { NO_AURA }, false);
    });
    script.After(300, "the aura ended", [] { Check(Torso(s_cases.c.guid) == ANIM_STAND && SpeedOf(s_cases.c.guid) == 1.0f, "C stands (%u at speed %g)", Torso(s_cases.c.guid), SpeedOf(s_cases.c.guid)); });
}

/// The character of the player, which the client itself moves, and a creature whose model lacks the animation.
static void StepsOwn(Script& script) {
    static const auto forward = [](bool on) {
        Check(CGGameUI::CanPerformAction(UI_ACTION::UI_ACTION_MOVEMENT), "the character may move");
        CGInputControl::GetActive()->ToggleControlBit(INPUT_MOVE_PLAYER_FORWARD_KEY, on, ClockNow(), 0);
    };
    static const auto at = [](uint64_t guid) {
        CGObject_C* object = Object(guid);
        return object ? object->GetPosition() : C3Vector();
    };
    static C3Vector s_from;
    script.After(500, "the character of the player has an aura that holds the whole body, and runs", [] {
        SendAuras(g_server.player.guid, { Has(s_rules.whole.spell) }, false);
        s_from = at(g_server.player.guid);
        forward(true);
    });
    script.After(500, "it stops", [] {
        const C3Vector now = at(g_server.player.guid);
        const float way = std::hypot(now.x - s_from.x, now.y - s_from.y);
        Check(way > 1.5f && Legs(g_server.player.guid) == s_rules.whole.held && Torso(g_server.player.guid) == s_rules.whole.held, "it went %.1f yards in animation %u (legs %u, upper body %u)", way, s_rules.whole.held,
            Legs(g_server.player.guid), Torso(g_server.player.guid));
        forward(false);
    });
    script.After(400, "it jumps", [] {
        Unit self = Unit::From(Object(g_server.player.guid));
        Check(Legs(g_server.player.guid) == s_rules.whole.held, "it still holds animation %u (%u)", s_rules.whole.held, Legs(g_server.player.guid));
        s_from = self->GetPosition();
        CGInputControl::GetActive()->ToggleControlBit(INPUT_ASCEND_PLAYER_KEY, true, ClockNow(), 0);
        Units::TryJumpOrAscend(self, ClockNow());
        CGInputControl::GetActive()->ToggleControlBit(INPUT_ASCEND_PLAYER_KEY, false, ClockNow(), 0);
    });
    script.After(300, "in the air", [] {
        const float up = at(g_server.player.guid).z - s_from.z;
        Check(up > 0.5f && Legs(g_server.player.guid) == s_rules.whole.held, "it is %.1f yards up in animation %u (%u)", up, s_rules.whole.held, Legs(g_server.player.guid));
    });
    script.After(1200, "on the ground again, the aura ends", [] {
        Unit self = Unit::From(Object(g_server.player.guid));
        // The take-off of who flies, which the aura leaves no animation, and so no end.
        self.State().m_movement->m_flags |= MOVEMENTFLAG_FLYING;
        Units::MoveEventHappened(self, CMSG_MOVE_SET_FLY);
        Check(!(self.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_JUMP_START), "nothing waits for the end of a take-off that does not play");
        self.State().m_movement->m_flags &= ~MOVEMENTFLAG_FLYING;
        Units::MoveEventHappened(self, CMSG_MOVE_SET_FLY);
        SendAuras(g_server.player.guid, { NO_AURA }, false);
    });
    script.After(150, "it stands, and creatures come", [] {
        Check(Legs(g_server.player.guid) == ANIM_STAND && Torso(g_server.player.guid) == ANIM_STAND, "it stands (legs %u, upper body %u)", Legs(g_server.player.guid), Torso(g_server.player.guid));
        Update update;

        for (uint32_t nth = 0; nth < 12; nth++) {
            const float ahead = 12.0f + 2.0f * static_cast<float>(nth);
            Thing unit = MakeUnit(6480 + nth, 6480 + nth, "Lacks", PLACE[0] + std::cos(PLACE[3]) * ahead, PLACE[1] + std::sin(PLACE[3]) * ahead, PLACE[2], PLACE[3] + 1.5708f);
            unit.Set(F_UNIT_DISPLAYID, CreatureDisplay(nth * 7));
            update.Create(unit);
            s_rules.creatures.push_back(unit);
        }

        update.Send();
    });
    script.When("one of them has another in place of an animation, and one has none", [] {
        for (const Thing& unit : s_rules.creatures) {
            Unit creature = Unit::From(Object(unit.guid));
            CM2Model* model = creature ? creature->m_worldModel : nullptr;

            if (!model || !model->IsLoaded(0, 0) || !model->HasSequence(ANIM_RUN)) {
                continue;
            }

            if (!s_rules.creature.guid && !model->HasSequence(s_rules.whole.held) && model->ResolveSequenceFallback(s_rules.whole.held) != ANIM_STAND && Units::ModelHasAnim(creature, s_rules.whole.held)) {
                s_rules.creature = unit;
            } else if (!s_rules.lacking.guid && s_rules.creature.guid != unit.guid) {
                s_rules.lacked = LackedBy(*model);
                s_rules.lacking = s_rules.lacked.spell ? unit : Thing();
            }
        }

        return s_rules.creature.guid && s_rules.lacking.guid;
    }, 20000, [] {
        uint32_t spline = 77;

        for (const auto& [unit, spell] : { std::pair(&s_rules.creature, s_rules.whole.spell), std::pair(&s_rules.lacking, s_rules.lacked.spell) }) {
            const Place& place = unit->place;
            SendAuras(unit->guid, { Has(spell) }, false);
            SendMonsterMove(*unit, place.x, place.y, place.z, place.x + std::cos(place.facing) * 14.0f, place.y + std::sin(place.facing) * 14.0f, place.z, 2000, spline++);
        }
    });
    script.After(700, "they run", [] {
        Check(PlayedBy(s_rules.creature) != ANIM_STAND && !IsLocomotionAnimId(PlayedBy(s_rules.creature)), "the creature of display %u goes in animation %u, which it has in place of %u", s_rules.creature.Get(F_UNIT_DISPLAYID),
            PlayedBy(s_rules.creature), s_rules.whole.held);
        Check(IsLocomotionAnimId(PlayedBy(s_rules.lacking)) && Torso(s_rules.lacking.guid) == Legs(s_rules.lacking.guid), "the creature of display %u, which has nothing in place of animation %u of spell %u, runs (%u)",
            s_rules.lacking.Get(F_UNIT_DISPLAYID), s_rules.lacked.held, s_rules.lacked.spell, PlayedBy(s_rules.lacking));
    });
    script.After(2000, "they arrived", [] {
        Check(PlayedBy(s_rules.lacking) == ANIM_STAND, "the second stands with the aura (%u)", PlayedBy(s_rules.lacking));
        std::vector<uint64_t> guids;

        for (const Thing& unit : s_rules.creatures) {
            guids.push_back(unit.guid);
        }

        Update().OutOfRange(guids).Send();
    });
}

/// What the upper body plays, or the whole body when the upper body has nothing of its own.
static M2BoneSequenceInfo PlayingOn(const Thing& thing) {
    M2BoneSequenceInfo info = {};
    Unit unit = Unit::From(Object(thing.guid));
    const int32_t torso = unit ? unit.State().m_animation.m_splitBone : -1;

    if (unit && unit->m_worldModel) {
        unit->m_worldModel->GetBoneSequenceInfo(torso != -1 && unit->m_worldModel->GetBoneSequenceId(torso) != INVALID_ANIMATION ? torso : M2_KEY_BONE_NONE, info);
    }

    return info;
}

static bool IsStill(const Thing& thing) {
    return std::fabs(PlayingOn(thing).m_speed) < 0.01f;
}

/// The animation the first row for the one it is on names itself, 0 when it names none.
static uint32_t NamedAt(const SpellVisualRow& visual, uint32_t start) {
    for (const SpellVisualEventRow& row : g_table<SpellVisualEventRow>.Rows()) {
        for (const SpellVisualKitEffectRow& effect : g_table<SpellVisualKitEffectRow>.Rows()) {
            const bool here = row.visualId == visual.id && row.startEvent == start && row.targetType == SpellVisualEventRow::TARGET_TARGET && effect.kitId == static_cast<uint32_t>(row.kitId);
            const SpellVisualAnimRow* anim = here && effect.effectType == SpellVisualKitEffectRow::TYPE_ANIMATION ? g_table<SpellVisualAnimRow>.Find(effect.effect) : nullptr;

            if (anim && anim->loopAnimId > 0) {
                return static_cast<uint32_t>(anim->loopAnimId);
            }
        }
    }

    return 0;
}

static const uint32_t MARKS = UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_JUMP_LANDING | UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_KNOCKDOWN | UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_BIRTH | UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_LIFT_OFF_OR_LAND |
                              UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_SUBMERGE | UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_ANIM_TIER_TRANSITION;

static bool LeavesMark(uint32_t anim) {
    const int32_t behavior = GetAnimBehaviorId(anim);
    return behavior == ANIM_JUMP_END || behavior == ANIM_KNOCKDOWN || behavior == ANIM_BIRTH || behavior == ANIM_LIFT_OFF || behavior == ANIM_LAND || behavior == ANIM_SUBMERGE;
}

static uint32_t MarksOn(const Thing& thing) {
    return Unit::From(Object(thing.guid)).State().m_animation.m_animFlags & MARKS;
}

static ModelKeysState& FileOf(const Rules::Filed& filed) {
    return Object(filed.thing->guid)->m_worldModel->m_shared->Whole().m_keysStates[filed.file];
}

/// The first of these spells whose animation the unit has under its own id or in its place, in a file it has read or not.
static Rules::Filed FindFiled(Thing& thing, const std::vector<Rules::Asks>& spells, ModelKeysState state) {
    Unit unit = Unit::From(Object(thing.guid));

    for (const Rules::Asks& asks : spells) {
        if (!unit || !Units::ModelHasAnim(unit, asks.held)) {
            continue;
        }

        CM2Model* model = unit->m_worldModel;
        const uint32_t played = model->ResolveSequenceFallback(Units::FormOf(unit, asks.held));
        const Rules::Filed found = { asks, &thing, model->FindSequenceIndex(played, 0) };

        if (FileOf(found) == state) {
            Trace("display %u, spell %u: animation %u, %u in the model, %s", thing.Get(F_UNIT_DISPLAYID), asks.spell, asks.held, played, state == ModelKeysState::Apart ? "in a file to read" : "read");
            return found;
        }
    }

    return {};
}

/// Whether something is laid over what a body plays, like a hit.
static bool IsHit(const Thing& thing) {
    Unit unit = Unit::From(Object(thing.guid));
    CM2Model* model = unit ? unit->m_worldModel : nullptr;

    if (!model) {
        return false;
    }

    for (const uint32_t bone : { static_cast<uint32_t>(M2_KEY_BONE_NONE), static_cast<uint32_t>(unit.State().m_animation.m_splitBone) }) {
        const uint16_t index = model->FindBone(bone);
        const uint16_t laid = index < model->GetBoneCount() ? model->m_bones[index].secondarySequence.m_sequenceIndex : 0xFFFF;

        if (laid != 0xFFFF && Units::IsWoundAnim(static_cast<int32_t>(model->m_shared->Model().skeleton->sequences[laid].id))) {
            return true;
        }
    }

    return false;
}

static void FindHeld() {
    Rules& rules = s_rules;
    Unit self = Unit::From(Object(s_cases.c.guid));

    for (const SpellRec& spell : g_table<SpellRec>.Rows()) {
        const SpellVisualRow* visual = NewerVisuals::Of(&spell);

        if (!visual) {
            continue;
        }

        const uint32_t id = static_cast<uint32_t>(spell.m_ID);
        const std::vector<const AnimKitSegmentRow*> ofAura = PartsAt(*visual, Event::EVENT_AURA_START, SpellVisualEventRow::TARGET_TARGET);
        const std::vector<const AnimKitSegmentRow*> ofChannel = PartsAt(*visual, Event::EVENT_CHANNEL_START, SpellVisualEventRow::TARGET_TARGET);
        const std::vector<const AnimKitSegmentRow*> ofCast = PartsAt(*visual, Event::EVENT_CAST, SpellVisualEventRow::TARGET_CASTER);

        if (!rules.blow.spell && !ofAura.empty() && ofAura[0]->speed == 0.0f && IsMeleeAttackAnim(static_cast<uint32_t>(ofAura[0]->animId)) && !IsWeaponSpecialAnim(static_cast<uint32_t>(ofAura[0]->animId)) && Moves(*ofAura[0], false) &&
            LengthOf(ofAura[0]->animId) > ofAura[0]->startTime) {
            rules.blow = { id, 0, static_cast<uint32_t>(ofAura[0]->animId) };
            rules.blowTime = ofAura[0]->startTime;
        }

        if (!rules.special.spell && !ofChannel.empty() && ofChannel[0]->speed == 0.0f && (ofChannel[0]->animId == ANIM_SPECIAL_1H || ofChannel[0]->animId == ANIM_SPECIAL_2H)) {
            rules.special = { id, 0, static_cast<uint32_t>(ofChannel[0]->animId) };
        }

        if (!rules.strike.spell && ofCast.size() == 1 && ofCast[0]->speed > 0.0f && ofCast[0]->startTime > 200 && LengthOf(ofCast[0]->animId) > ofCast[0]->startTime + 400) {
            rules.strike = { id, 0, static_cast<uint32_t>(ofCast[0]->animId) };
            rules.strikeTime = ofCast[0]->startTime;
        }

        if (AskedAnim anim; !rules.lackedCast.spell && SpellRec::GetCastTime(&spell, 0, 0, 1) > 0 && NewerVisuals::CastingAnim(&spell, true, &anim) && !Units::ModelHasAnim(self, anim.id)) {
            rules.lackedCast = { id, 0, anim.id };
        }

        if (const Rules::Asks asks = { id, NamedAt(*visual, Event::EVENT_AURA_START), NamedAt(*visual, Event::EVENT_AURA_END) }; asks.opening && asks.held && asks.opening != asks.held) {
            rules.ended.push_back(asks);
        }

        if (const uint32_t held = NamedAt(*visual, Event::EVENT_AURA_START); held && !IsDeadOrDyingAnim(held)) {
            rules.named.push_back({ id, 0, held });
        }

        if (AskedAnim anim; SpellRec::GetCastTime(&spell, 0, 0, 1) > 0 && (NewerVisuals::OpeningAnim(&spell, true, &anim) || NewerVisuals::CastingAnim(&spell, true, &anim)) && LeavesMark(anim.id)) {
            rules.marked.push_back({ id, 0, anim.id });
        }
    }

    rules.lacked = LackedBy(*self->m_worldModel);

    for (const Rules::Asks* asks : { &rules.blow, &rules.special, &rules.strike, &rules.lackedCast, &rules.lacked }) {
        Trace("spell %u: held %u of %u ms", asks->spell, asks->held, LengthOf(static_cast<int32_t>(asks->held)));
        Check(asks->spell != 0, "the data has a spell for each of what is held");
    }

    Check(!rules.ended.empty(), "the data has an aura whose end has an animation (%u)", static_cast<uint32_t>(rules.ended.size()));
}

/// What a visual holds gives way to a swing, to the end of its aura and to what a model that lacks it does, and comes back.
static void StepsHeld(Script& script) {
    static const auto inPose = [](const Thing& thing, const char* when) {
        const M2BoneSequenceInfo info = PlayingOn(thing);
        Check(info.m_sequenceId == s_rules.blow.held && std::fabs(info.m_speed) < 0.01f && info.m_time >= s_rules.blowTime && info.m_time < s_rules.blowTime + 20, "%s: still at %u ms of animation %u (%u at %u ms, speed %g)", when, s_rules.blowTime,
            s_rules.blow.held, info.m_sequenceId, info.m_time, info.m_speed);
    };
    static const auto stands = [](const Thing& thing, const char* after) {
        const M2BoneSequenceInfo info = PlayingOn(thing);
        Check(info.m_sequenceId == ANIM_STAND && info.m_speed == 1.0f, "it stands after %s (%u at speed %g)", after, info.m_sequenceId, info.m_speed);
    };
    static const auto standState = [](Thing& thing, uint32_t state) {
        thing.Set(F_UNIT_BYTES_1, state);
        Update().Values(thing, { F_UNIT_BYTES_1 }).Send();
    };

    // ---- A pose that is a blow, and the swings of who holds it.
    script.After(500, "B has an aura that holds it in a blow", [] {
        FindHeld();
        SendAuras(s_cases.b.guid, { Has(s_rules.blow.spell) }, false);
    });
    script.After(500, "B swings", [] {
        inPose(s_cases.b, "before the fight");
        SendAttackStart(s_cases.b.guid, s_cases.a.guid);
        SendSwing(s_cases.b.guid, s_cases.a.guid, HIT_INFO_FLAGS::HIT_INFO_FLAG_AFFECTS_VICTIM, 10, VS_WOUND);
        s_rules.until = s_rules.other = 0;
    });
    script.After(100, "100 ms later, B swings again", [] {
        const M2BoneSequenceInfo info = PlayingOn(s_cases.b);
        Check(IsMeleeAttackAnim(info.m_sequenceId) && info.m_sequenceId != s_rules.blow.held && info.m_speed > 0.5f, "the swing shows (%u at speed %g)", info.m_sequenceId, info.m_speed);
        SendSwing(s_cases.b.guid, s_cases.a.guid, HIT_INFO_FLAGS::HIT_INFO_FLAG_AFFECTS_VICTIM, 10, VS_WOUND);
    });
    script.When("the pose has B again", [] {
        const M2BoneSequenceInfo info = PlayingOn(s_cases.b);

        // The swings seen: each has its own start.
        if (!IsStill(s_cases.b) && s_rules.until != info.m_startTime) {
            s_rules.until = info.m_startTime;
            s_rules.other++;
        }

        return IsStill(s_cases.b);
    }, 6000, [] {
        inPose(s_cases.b, "after the swings");
        Check(s_rules.other == 2, "two swings showed (%u)", s_rules.other);
        SendAttackStop(s_cases.b.guid, s_cases.a.guid, false);
    });
    script.After(500, "the aura ends", [] {
        inPose(s_cases.b, "after the fight");
        SendAuras(s_cases.b.guid, { NO_AURA }, false);
    });

    // ---- The blow with a weapon, whose form is the one of the hands, and a body that is never split.
    script.After(150, "150 ms later, A channels in the pose of a blow with a weapon, C is of a model that is not split", [] {
        stands(s_cases.b, "the aura");
        Channels(s_cases.a, s_rules.special.spell, s_cases.b.guid);
        Unit::From(Object(s_cases.c.guid)).State().m_animation.m_animFlags |= UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_NO_TORSO_SPLIT;
        SendAuras(s_cases.c.guid, { Has(s_rules.blow.spell) }, false);
    });
    script.After(700, "both end", [] {
        Unit unit = Unit::From(Object(s_cases.a.guid));
        const M2BoneSequenceInfo info = PlayingOn(s_cases.a);
        Check(info.m_sequenceId == Units::FormOf(unit, s_rules.special.held) && info.m_sequenceId != s_rules.special.held && IsStill(s_cases.a), "A holds animation %u in the form %u of its hands (%u at speed %g)", s_rules.special.held,
            Units::FormOf(unit, s_rules.special.held), info.m_sequenceId, info.m_speed);
        inPose(s_cases.c, "of a model that is not split");
        Channels(s_cases.a, 0, 0);
        SendAuras(s_cases.c.guid, { NO_AURA }, false);
    });
    script.After(150, "150 ms later, C fights with an aura its model has nothing for", [] {
        stands(s_cases.a, "the channel");
        stands(s_cases.c, "the aura, not split");
        Unit::From(Object(s_cases.c.guid)).State().m_animation.m_animFlags &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_NO_TORSO_SPLIT;
        SendAuras(s_cases.c.guid, { Has(s_rules.lacked.spell) }, false);
        SendAttackStart(s_cases.c.guid, s_cases.a.guid);
        SendSwing(s_cases.c.guid, s_cases.a.guid, HIT_INFO_FLAGS::HIT_INFO_FLAG_AFFECTS_VICTIM, 10, VS_WOUND);
    });

    // ---- What the model lacks leaves the stance and the seat.
    script.After(2000, "C casts with an animation its model has nothing for", [] {
        const M2BoneSequenceInfo info = PlayingOn(s_cases.c);
        Check(IsWeaponReadyAnim(info.m_sequenceId) && info.m_speed == 1.0f, "C is in its stance under the aura (%u at speed %g)", info.m_sequenceId, info.m_speed);
        SendSpellStart(s_cases.c.guid, ++s_cases.casts, s_rules.lackedCast.spell, 5000, s_cases.a.guid);
    });
    script.After(500, "the cast is interrupted, C sits", [] {
        const M2BoneSequenceInfo info = PlayingOn(s_cases.c);
        Check(IsWeaponReadyAnim(info.m_sequenceId) && info.m_speed == 1.0f, "C is in its stance in the cast (%u at speed %g)", info.m_sequenceId, info.m_speed);
        SendSpellFailure(s_cases.c.guid, s_cases.casts, s_rules.lackedCast.spell, static_cast<uint8_t>(SpellCastResult::SPELL_FAILED_INTERRUPTED));
        SendAttackStop(s_cases.c.guid, s_cases.a.guid, false);
        standState(s_cases.c, UNIT_SITTING);
    });
    script.When("C sits under the aura", [] { return Torso(s_cases.c.guid) == ANIM_SIT_GROUND && PlayingOn(s_cases.c).m_speed == 1.0f; }, 5000, [] {
        SendAuras(s_cases.c.guid, { NO_AURA }, false);
        standState(s_cases.c, UNIT_STANDING);
    });

    // ---- A hit is laid over what is held, which ends as before.
    script.After(1500, "A channels, B has the aura, neither fights", [] {
        Channels(s_cases.a, s_rules.special.spell, s_cases.b.guid);
        SendAuras(s_cases.b.guid, { Has(s_rules.blow.spell) }, false);
    });
    script.After(700, "someone out of sight hits both", [] {
        Check(IsStill(s_cases.a), "A is in its pose");
        inPose(s_cases.b, "before the hit");

        // Without the one who swings, the hit does not wait for the swing.
        for (const Thing* hit : { &s_cases.a, &s_cases.b }) {
            SendSwing(7777, hit->guid, HIT_INFO_FLAGS::HIT_INFO_FLAG_AFFECTS_VICTIM, 10, VS_WOUND);
        }
    });
    script.When("the hits show", [] { return IsHit(s_cases.a) && IsHit(s_cases.b); }, 1000, [] {
        Check(IsStill(s_cases.a), "the pose of A goes on under the hit");
        inPose(s_cases.b, "under the hit");
        Channels(s_cases.a, 0, 0);
        SendAuras(s_cases.b.guid, { NO_AURA }, false);
    });
    script.After(200, "the channel and the aura ended", [] {
        stands(s_cases.a, "the channel, hit");
        stands(s_cases.b, "the aura, hit");
    });

    // ---- What is played once starts at its place. What opens an aura and cannot play then is not played later.
    script.After(1500, "A strikes from the middle of a blow", [] { SendGoAt(s_cases.a.guid, ++s_cases.casts, s_rules.strike.spell, { s_cases.b.guid }, {}, nullptr, ClockNow()); });
    script.After(50, "50 ms later, B casts and has an aura under which it falls", [] {
        Unit unit = Unit::From(Object(s_cases.a.guid));
        const M2BoneSequenceInfo info = PlayingOn(s_cases.a);
        Check(info.m_sequenceId == Units::FormOf(unit, s_rules.strike.held) && info.m_time >= s_rules.strikeTime && info.m_time < s_rules.strikeTime + 400, "A plays animation %u from %u ms (%u at %u ms, speed %g)", s_rules.strike.held, s_rules.strikeTime,
            info.m_sequenceId, info.m_time, info.m_speed);
        SendSpellStart(s_cases.b.guid, ++s_cases.casts, s_rules.cast, 5000, s_cases.a.guid);
        SendAuras(s_cases.b.guid, { Has(s_rules.fall.spell) }, false);
    });
    script.After(300, "the cast is interrupted", [] {
        Check(Torso(s_cases.b.guid) == s_rules.castAnim, "B plays animation %u of the cast (%u)", s_rules.castAnim, Torso(s_cases.b.guid));
        SendSpellFailure(s_cases.b.guid, s_cases.casts, s_rules.cast, static_cast<uint8_t>(SpellCastResult::SPELL_FAILED_INTERRUPTED));
    });
    script.After(100, "the aura ends", [] {
        Check(Torso(s_cases.b.guid) == s_rules.fall.held, "B lies in animation %u, and does not fall now (%u)", s_rules.fall.held, Torso(s_cases.b.guid));
        SendAuras(s_cases.b.guid, { NO_AURA }, false);
    });

    // ---- The end of an aura that held the whole body has an animation of its own.
    script.After(500, "creatures that go under the ground come", [] {
        std::vector<uint32_t> models;
        Update update;
        s_rules.creatures.clear();
        s_rules.creature = Thing();

        for (const CreatureDisplayRow& display : g_table<CreatureDisplayRow>.StockRows()) {
            if (s_rules.creatures.size() >= 12) {
                break;
            }

            const CreatureModelRow* model = !display.extendedDisplayInfoId ? g_table<CreatureModelRow>.FindStock(display.modelId) : nullptr;
            const std::string file = model ? model->modelName : "";
            const bool burrows = file.find("Jormungar") != std::string::npos || file.find("CryptLord") != std::string::npos || file.find("CryptFiend") != std::string::npos || file.find("Worm") != std::string::npos;

            if (!burrows || std::find(models.begin(), models.end(), model->id) != models.end()) {
                continue;
            }

            const uint32_t nth = static_cast<uint32_t>(models.size());
            const float ahead = 12.0f + 3.0f * static_cast<float>(nth);
            Thing unit = MakeUnit(6500 + nth, 6500 + nth, "Burrows", PLACE[0] + std::cos(PLACE[3]) * ahead, PLACE[1] + std::sin(PLACE[3]) * ahead, PLACE[2], PLACE[3] + 1.5708f);
            unit.Set(F_UNIT_DISPLAYID, display.id);
            update.Create(unit);
            models.push_back(model->id);
            s_rules.creatures.push_back(unit);
        }

        update.Send();
    });
    script.When("one has both animations of an aura", [] {
        for (Thing& unit : s_rules.creatures) {
            Unit creature = Unit::From(Object(unit.guid));

            if (!s_rules.comes.thing) {
                s_rules.comes = FindFiled(unit, s_rules.named, ModelKeysState::Apart);
            }

            // Of another model, for the two not to share a file.
            if (!s_rules.cut.thing && s_rules.comes.thing != &unit) {
                s_rules.cut = FindFiled(unit, s_rules.marked, ModelKeysState::Here);
            }

            for (const Rules::Asks& asks : s_rules.ended) {
                if (creature && !s_rules.creature.guid && Units::ModelHasAnim(creature, asks.opening) && Units::ModelHasAnim(creature, asks.held) && creature->m_worldModel->HasSequence(asks.held)) {
                    s_rules.creature = unit;
                    s_rules.end = asks;
                }
            }

        }

        return s_rules.creature.guid && s_rules.comes.thing && s_rules.cut.thing;
    }, 20000);
    script.After(500, "an aura comes and ends at once, and a cast", [] {
        const Rules::Filed& comes = s_rules.comes;
        const Rules::Filed& cut = s_rules.cut;
        Trace("display %u, spell %u: held %u, end %u", s_rules.creature.Get(F_UNIT_DISPLAYID), s_rules.end.spell, s_rules.end.opening, s_rules.end.held);
        Check(FileOf(comes) == ModelKeysState::Apart, "the file of the animation of the aura is still to read");

        // The models of the data that have the one of the cast have it at once: this one says for a moment that it does not.
        Check(FileOf(cut) == ModelKeysState::Here, "the animation of the cast is there");
        FileOf(cut) = ModelKeysState::Loading;

        // What ends before the file of its animation is there leaves nothing behind.
        SendAuras(comes.thing->guid, { Has(comes.asks.spell) }, false);
        SendAuras(comes.thing->guid, {}, true);
        SendSpellStart(cut.thing->guid, ++s_cases.casts, cut.asks.spell, 5000, s_cases.a.guid);
        SendSpellFailure(cut.thing->guid, s_cases.casts, cut.asks.spell, static_cast<uint8_t>(SpellCastResult::SPELL_FAILED_INTERRUPTED));
    });
    script.After(100, "both files are there", [] { FileOf(s_rules.cut) = ModelKeysState::Here; });
    script.When("both files are there", [] { return FileOf(s_rules.comes) == ModelKeysState::Here; }, 8000, [] { s_rules.until = s_rules.other = 0; });
    script.When("120 frames later", [] {
        s_rules.other += Torso(s_rules.comes.thing->guid) != ANIM_STAND || Torso(s_rules.cut.thing->guid) != ANIM_STAND ? 1 : 0;
        return ++s_rules.until > 120;
    }, 8000, [] {
        const Thing& cut = *s_rules.cut.thing;
        const Place& place = cut.place;
        Check(s_rules.other == 0, "animations %u of spell %u and %u of spell %u did not play after what asked for them (%u frames)", s_rules.comes.asks.held, s_rules.comes.asks.spell, s_rules.cut.asks.held, s_rules.cut.asks.spell, s_rules.other);
        Check(MarksOn(cut) == 0, "nothing waits for the end of animation %u, which never played (%x)", s_rules.cut.asks.held, MarksOn(cut));
        SendMonsterMove(cut, place.x, place.y, place.z, place.x + std::cos(place.facing) * 7.0f, place.y + std::sin(place.facing) * 7.0f, place.z, 1000, 91);
    });
    script.After(500, "it goes", [] { Check(IsLocomotionAnimId(Legs(s_rules.cut.thing->guid)), "the creature of the cast goes (%u)", Legs(s_rules.cut.thing->guid)); });
    script.After(1500, "it casts again", [] {
        Check(Torso(s_rules.cut.thing->guid) == ANIM_STAND, "the creature of the cast stands (%u)", Torso(s_rules.cut.thing->guid));
        SendSpellStart(s_rules.cut.thing->guid, ++s_cases.casts, s_rules.cut.asks.spell, 5000, s_cases.a.guid);
    });
    script.After(200, "the cast is interrupted, B runs", [] {
        const Rules::Filed& cut = s_rules.cut;
        Check(GetAnimBehaviorId(Torso(cut.thing->guid)) == GetAnimBehaviorId(cut.asks.held) && MarksOn(*cut.thing) != 0, "it plays animation %u of the cast (%u), which leaves a mark (%x)", cut.asks.held, Torso(cut.thing->guid), MarksOn(*cut.thing));
        SendSpellFailure(cut.thing->guid, s_cases.casts, cut.asks.spell, static_cast<uint8_t>(SpellCastResult::SPELL_FAILED_INTERRUPTED));

        // On a path, which has no slope to fall from.
        Place& place = s_cases.b.place;
        const Place from = place;
        place.x -= std::cos(place.facing) * 21.0f;
        place.y -= std::sin(place.facing) * 21.0f;
        SendMonsterMove(s_cases.b, from.x, from.y, from.z, place.x, place.y, place.z, 3000, 92);
    });

    // ---- The file of an animation comes while its unit runs, which chooses again meanwhile.
    static const auto holds = [] {
        Unit unit = Unit::From(Object(s_rules.over.thing->guid));
        return Units::IsPlayOf(unit, unit->m_worldModel->GetBoneSequenceId(unit.State().m_animation.m_splitBone), s_rules.over.asks.held);
    };
    static const auto runs = [](uint32_t durationMs, uint32_t splineId) {
        const Thing& thing = *s_rules.over.thing;
        const C3Vector at = Object(thing.guid)->GetPosition();
        const float yards = static_cast<float>(durationMs) * 0.007f;
        SendMonsterMove(thing, at.x, at.y, at.z, at.x - std::cos(thing.place.facing) * yards, at.y - std::sin(thing.place.facing) * yards, at.z, durationMs, splineId);
    };
    script.After(300, "an aura comes over the legs of B", [] {
        Check(MarksOn(*s_rules.cut.thing) == 0 && Torso(s_rules.cut.thing->guid) == ANIM_STAND, "the creature of the cast stands again (%u, %x)", Torso(s_rules.cut.thing->guid), MarksOn(*s_rules.cut.thing));
        std::vector<Rules::Asks> over;
        std::copy_if(s_rules.named.begin(), s_rules.named.end(), std::back_inserter(over), [](const Rules::Asks& asks) { return IsUpperBodyAnim(asks.held) && LengthOf(static_cast<int32_t>(asks.held)) > 900; });
        s_rules.over = FindFiled(s_cases.b, over, ModelKeysState::Apart);
        Check(s_rules.over.thing && IsLocomotionAnimId(Legs(s_cases.b.guid)), "B runs (%u), and has an animation in a file to read", Legs(s_cases.b.guid));

        // Its model says for a moment that the file is on its way, for the step after to have it read.
        FileOf(s_rules.over) = ModelKeysState::Loading;
        SendAuras(s_cases.b.guid, { Has(s_rules.over.asks.spell) }, false);
    });
    script.After(100, "B chooses again while the file is on its way", [] {
        Unit unit = Unit::From(Object(s_cases.b.guid));
        FileOf(s_rules.over) = ModelKeysState::Apart;
        Units::UpdateAuraAnimation(unit);
        Units::UpdateBaseAnimation(unit, ANIM_PLAY_FLAGS::PLAY_NONE, ANIM_SELECTION_FLAGS::ALL);
        Check(FileOf(s_rules.over) == ModelKeysState::Loading && !holds(), "the file is on its way");
    });
    script.When("B holds its animation", [] { return holds(); }, 3000);
    script.After(200, "the aura ends", [] {
        Check(holds() && IsLocomotionAnimId(Legs(s_cases.b.guid)), "B runs (%u) and holds animation %u of spell %u (%u)", Legs(s_cases.b.guid), s_rules.over.asks.held, s_rules.over.asks.spell, Torso(s_cases.b.guid));
        SendAuras(s_cases.b.guid, { NO_AURA }, false);
    });
    script.After(150, "150 ms later", [] {
        Check(!holds() && IsLocomotionAnimId(Legs(s_cases.b.guid)), "B runs (%u) without it (%u)", Legs(s_cases.b.guid), Torso(s_cases.b.guid));

        // The same for who stops before the file is there, and runs again under the aura.
        std::vector<Rules::Asks> over;
        std::copy_if(s_rules.named.begin(), s_rules.named.end(), std::back_inserter(over), [](const Rules::Asks& asks) { return IsUpperBodyAnim(asks.held) && LengthOf(static_cast<int32_t>(asks.held)) > 900; });
        s_rules.over = Rules::Filed();

        for (Thing* const other : { &s_cases.a, &s_cases.c, &s_cases.d }) {
            if (!s_rules.over.thing) {
                s_rules.over = FindFiled(*other, over, ModelKeysState::Apart);
            }
        }

        Check(s_rules.over.thing != nullptr, "one of the others has an animation in a file to read");
        s_rules.over.thing->place.facing = s_cases.b.place.facing;
        SendAuras(s_rules.over.thing->guid, {}, true);
        runs(4000, 93);
    });
    script.After(300, "it stops while the file is on its way", [] {
        const uint64_t guid = s_rules.over.thing->guid;
        Check(IsLocomotionAnimId(Legs(guid)) && FileOf(s_rules.over) == ModelKeysState::Apart, "it runs (%u)", Legs(guid));
        SendAuras(guid, { Has(s_rules.over.asks.spell) }, false);
        const C3Vector at = Object(guid)->GetPosition();
        Out stop;
        stop.Packed(guid).U8(0).F32(at.x).F32(at.y).F32(at.z).U32(94).U8(1);
        stop.Send(SMSG_ON_MONSTER_MOVE);
    });
    script.When("it stands", [] { return !IsLocomotionAnimId(Legs(s_rules.over.thing->guid)); }, 1000);
    script.When("its whole body holds the animation", [] { return Units::IsPlayOf(Unit::From(Object(s_rules.over.thing->guid)), Legs(s_rules.over.thing->guid), s_rules.over.asks.held); }, 3000, [] { runs(2000, 95); });
    script.After(300, "it runs again", [] {
        const uint64_t guid = s_rules.over.thing->guid;
        Check(holds() && IsLocomotionAnimId(Legs(guid)), "it runs (%u) and still holds animation %u of spell %u (%u)", Legs(guid), s_rules.over.asks.held, s_rules.over.asks.spell, Torso(guid));
        SendAuras(guid, { NO_AURA }, false);
    });
    script.After(150, "150 ms later", [] {
        Check(!holds(), "it is without it (%u)", Torso(s_rules.over.thing->guid));
        SendAuras(s_rules.creature.guid, { Has(s_rules.end.spell) }, false);
    });
    script.When("the creature holds the animation of the aura", [] { return Torso(s_rules.creature.guid) == s_rules.end.opening; }, 6000);
    script.After(1000, "the aura ends", [] {
        Check(Torso(s_rules.creature.guid) == s_rules.end.opening, "the creature holds animation %u (%u)", s_rules.end.opening, Torso(s_rules.creature.guid));
        SendAuras(s_rules.creature.guid, { NO_AURA }, false);
    });
    script.When("the animation of the end plays", [] { return Torso(s_rules.creature.guid) == s_rules.end.held; }, 1500);
    script.When("the creature stands", [] { return Torso(s_rules.creature.guid) == ANIM_STAND; }, 8000, [] {
        std::vector<uint64_t> guids;

        for (const Thing& unit : s_rules.creatures) {
            guids.push_back(unit.guid);
        }

        Update().OutOfRange(guids).Send();
    });
}

// ---- A missile that is the weapon of its caster.

namespace {

/// The spell of the steps below, and what is known of its flight.
struct Thrown {
    uint32_t spell = 0;
    const SpellVisualMissileRow* missile = nullptr;
    std::weak_ptr<CMissile> flown;
    uint32_t soundsStarted = 0;
    uint32_t soundsEnded = 0;
    uint32_t missiles = 0;
    uint32_t leftOut = 0;
};

Thrown s_thrown;

void FindThrown() {
    s_thrown = Thrown();

    for (const SpellRec& spell : g_table<SpellRec>.Rows()) {
        if (s_thrown.spell) {
            break;
        }

        const SpellVisualRow* visual = NewerVisuals::Of(&spell);
        const SpellVisualMissileRow* missile = nullptr;

        if (visual && spell.m_speed > 0.0f && ThrowsWeapon(*visual, &missile) && g_table<SpellMissileMotionRec>.Find(static_cast<int32_t>(missile->missileMotionId)) && SI2::IsSoundKitLooping(static_cast<int32_t>(missile->soundId))) {
            s_thrown.spell = static_cast<uint32_t>(spell.m_ID);
            s_thrown.missile = missile;
        }
    }

    Trace("the weapon is thrown by spell %u: missile %u, motion %u, sound %u", s_thrown.spell, s_thrown.missile ? s_thrown.missile->id : 0, s_thrown.missile ? s_thrown.missile->missileMotionId : 0, s_thrown.missile ? s_thrown.missile->soundId : 0);
    Check(s_thrown.spell != 0, "the data has a spell that throws the weapon of its caster, on a path and with a looped sound");
}

const RunningNewerVisuals::Flight* FlightOf(uint64_t guid) {
    CGObject_C* object = Object(guid);
    const RunningNewerVisuals* box = object && object->m_entity ? static_cast<const RunningNewerVisuals*>(Ecs::BoxOf(object->m_entity, Ecs::BOX_NEWER_VISUALS)) : nullptr;
    return box && !box->flights.empty() ? &box->flights.front() : nullptr;
}

const CEffect* ModelOf(uint64_t guid, const RunningNewerVisuals::Flight& flight) {
    CGObject_C* object = Object(guid);

    for (const CEffect* effect = object ? object->m_effectList : nullptr; effect; effect = effect->m_next) {
        if (flight.tag && effect->m_newerTag == flight.tag) {
            return effect;
        }
    }

    return nullptr;
}

/// A throws at D: in the middle of its way it is the weapon, off the straight line, and it sounds.
void InFlight(const char* when) {
    const RunningNewerVisuals::Flight* flight = FlightOf(s_cases.a.guid);
    const CEffect* effect = flight ? ModelOf(s_cases.a.guid, *flight) : nullptr;
    // A model asked for by its number has only that for a name.
    const std::string model = effect && effect->m_model ? SFile::NameOf(FileKey(effect->m_model->m_shared->m_fileName)) : "none";
    Check(SStrStrI(model.c_str(), "\\objectcomponents\\weapon"), "%s: a weapon flies: %s", when, model.c_str());

    if (!effect || !flight->led) {
        Check(false, "%s: the missile has its path and its sound", when);
        return;
    }

    const C3Vector way = flight->to - flight->from;
    const C3Vector gone = effect->m_position - flight->from;
    const float along = (gone.x * way.x + gone.y * way.y + gone.z * way.z) / way.SquaredMag();
    const float aside = (gone - way * along).Mag();
    Check(along > 0.1f && along < 0.9f && aside > way.Mag() * 0.05f, "%s: %.2f of the way, it is %.1f yards off a straight line of %.1f", when, along, aside, way.Mag());

    SI2SoundHandle& sound = flight->led->m_missileSound;
    Check(SI2::IsPlaying(&sound), "%s: its sound plays", when);
    s_thrown.flown = flight->led;
    s_thrown.soundsStarted++;
    sound.m_sound.SetFinishedCallback2([](SESound*, void*) { s_thrown.soundsEnded++; }, nullptr);
}

/// Where a sound is, by what the sound engine tells of all of them.
bool PlaceOf(SI2SoundHandle& sound, C3Vector* place) {
    static SEChannelInfo s_info[512];
    uint32_t counts[5] = {};
    const int32_t count = SE2::GetChannelInfo(s_info, static_cast<int32_t>(std::size(s_info)), 1, 1, 1, 1, &counts[0], &counts[1], &counts[2], &counts[3], &counts[4]);

    for (int32_t index = 0; index < count; index++) {
        if (s_info[index].m_userData && s_info[index].m_userData == sound.m_sound.GetUserData()) {
            *place = s_info[index].m_position;
            return true;
        }
    }

    return false;
}

/// In flight: moved twice at one time, the weapon stays turned as it was, and its sound flies before a model is read.
void HeldInFlight() {
    const RunningNewerVisuals::Flight* flight = FlightOf(s_cases.a.guid);

    if (!flight || !flight->led) {
        Check(false, "the missile has its path");
        return;
    }

    CMissile& led = *flight->led;
    const float progress = led.m_progress + 0.001f;
    const C44Matrix first = led.MoveLed(flight->to, progress);
    const C44Matrix again = led.MoveLed(flight->to, progress);
    const float turned = (C3Vector(first.a0, first.a1, first.a2) - C3Vector(again.a0, again.a1, again.a2)).Mag();
    Check(turned < 0.001f, "moved twice at one time, it stays turned as it was (%g)", turned);

    CM2Model* own = led.m_model;
    led.m_model = World::s_m2Scene->CreateModel("Creature\\Ragnaros\\Ragnaros.m2", 0);
    led.MoveLed(flight->to, progress);
    C3Vector place;
    const bool known = PlaceOf(led.m_missileSound, &place);
    const float away = (place - C3Vector(again.d0, again.d1, again.d2)).Mag();
    Check(led.m_model && !led.m_model->IsLoaded(0, 0), "its model is still to be read");
    Check(known && away < 0.01f, "its sound is where it flies, %.2f yards away", away);

    if (led.m_model) {
        led.m_model->Release();
    }

    led.m_model = own;
}

void Landed(const char* when) {
    Check(s_thrown.flown.expired(), "%s: nothing keeps the missile", when);
    Check(s_thrown.soundsStarted > 0 && s_thrown.soundsEnded == s_thrown.soundsStarted, "%s: its sound is over (%u of %u)", when, s_thrown.soundsEnded, s_thrown.soundsStarted);
    Check(NewerVisuals::Waiting() == 0 && Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS) == 0, "%s: nothing flies: %u objects, %u boxes", when, NewerVisuals::Waiting(), Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS));
    Clean(when);
}

void Throw() {
    SendGo(s_cases.a.guid, ++s_cases.casts, s_thrown.spell, { s_cases.d.guid });
}

} // namespace

static void StepsThrown(Script& script) {
    script.After(500, "A takes a weapon", [] {
        FindThrown();
        SetMainHand(s_cases.a, true);
        Update().Values(s_cases.a, { MAIN_HAND }).Send();
    });
    script.After(2000, "A throws it at D", Throw);
    script.After(500, "in flight", [] {
        InFlight("a throw");
        HeldInFlight();
    });
    script.When("it arrived", [] { return NewerVisuals::Waiting() == 0; }, 5000);
    script.After(700, "after it", [] {
        Landed("a throw");
        Throw();
    });
    script.After(500, "in flight again, and the scripts of the motions go", [] {
        InFlight("a throw that loses its script");

        // As a script that slowed it down leaves it.
        if (const RunningNewerVisuals::Flight* flight = FlightOf(s_cases.a.guid); flight && flight->led) {
            flight->led->m_speed = 0.01f;
        }

        CMissile::ScriptManagerCallback(1);
    });
    script.After(3500, "it arrived in its time", [] {
        Landed("a throw that lost its script");
        Throw();
    });
    script.After(500, "in flight again, and D goes out of range", [] {
        InFlight("a throw that loses its target");
        Update().OutOfRange({ s_cases.d.guid }).Send();
    });
    script.After(100, "D is gone", [] { Check(!HasObject(s_cases.d.guid) && FlightOf(s_cases.a.guid), "the weapon flies on to where D stood"); });
    script.When("it arrived", [] { return NewerVisuals::Waiting() == 0; }, 5000);
    script.After(700, "after it", [] {
        Landed("a throw that lost its target");
        Update().Create(s_cases.d).Send();
    });
    script.When("D is there", [] { return HasObject(s_cases.d.guid); }, 20000);
    script.After(500, "A throws at D again", Throw);
    script.After(500, "in flight, and A goes out of range", [] {
        InFlight("a throw that loses its caster");
        Update().OutOfRange({ s_cases.a.guid }).Send();
    });
    script.After(700, "A is gone", [] {
        Check(!HasObject(s_cases.a.guid), "A is out of range");
        Landed("a throw that lost its caster");
        SetMainHand(s_cases.a, false);
        Update().Create(s_cases.a).Send();
    });
    script.When("A is there, without a weapon", [] { return HasObject(s_cases.a.guid); }, 20000);
    script.After(1000, "A throws what it does not hold", [] {
        s_thrown.missiles = NewerVisuals::Counted().missiles;
        s_thrown.leftOut = NewerVisuals::Counted().leftOut[NewerVisuals::REASON_MISSILE_MODEL];
        Throw();
    });
    script.After(300, "nothing flies", [] {
        const RunningNewerVisuals::Flight* flight = FlightOf(s_cases.a.guid);
        Check(flight && !flight->tag && !flight->led, "the spell is on its way, without a missile");
        Check(NewerVisuals::Counted().missiles == s_thrown.missiles && NewerVisuals::Counted().leftOut[NewerVisuals::REASON_MISSILE_MODEL] > s_thrown.leftOut, "it is counted as left out");
    });
    script.When("the spell arrived", [] { return NewerVisuals::Waiting() == 0; }, 5000);
    script.After(500, "after it", [] { Landed("a throw of nothing"); });
}

static uint32_t WaitingSound(uint32_t* delay);

// ---- A missile held in the cast, one over the ground, the sounds of several, and what a kit does to the unit itself.

namespace {

/// The spells of the steps below, and what is known from one step to the next.
struct AskedCases {
    uint32_t held = 0;
    uint32_t ground = 0;
    uint32_t sound = 0; // its missile has a sound whose kit does not say that it loops
    uint32_t motion = 0; // its missiles, several at once, fly by a motion the newer table alone has
    int32_t motionCount = 0;
    uint32_t tint = 0;
    uint32_t opacity = 0;
    uint32_t flash = 0;
    uint32_t trail = 0;
    const SpellProceduralEffectRow* tintRow = nullptr;
    const SpellProceduralEffectRow* opacityRow = nullptr;
    const SpellProceduralEffectRow* flashRow = nullptr;
    const SpellProceduralEffectRow* trailRow = nullptr;
    uint32_t newerTrail = 0; // its trail has a texture and times of its own, and begins at once
    uint32_t trailLook = 0;  // its trail takes its times from the strike
    const SpellProceduralEffectRow* newerTrailRow = nullptr;
    uint32_t strokes = 0; // its channel has a trail of which one stroke begins soon and another late
    const SpellProceduralEffectRow* strokesRow = nullptr;
    uint32_t laterAura = 0; // what it shows on who has it waits a while
    SpellVisualEventRow once; // an event that names no end, of the visual the steps are about
    const SpellProceduralEffectRow* trailLookRow = nullptr;
    const CM2Model* model = nullptr;
    uint32_t procedures = 0;
};

AskedCases s_asked;

/// The first procedure of this kind the visual shows at a moment.
const SpellProceduralEffectRow* ProcedureOf(const SpellVisualRow& visual, uint32_t start, int32_t target, uint32_t type) {
    for (const SpellVisualEventRow& row : g_table<SpellVisualEventRow>.Rows()) {
        if (row.visualId != visual.id || row.startEvent != start || row.targetType != target) {
            continue;
        }

        for (const SpellVisualKitEffectRow& effect : g_table<SpellVisualKitEffectRow>.Rows()) {
            const bool ofKit = effect.kitId == static_cast<uint32_t>(row.kitId) && effect.effectType == SpellVisualKitEffectRow::TYPE_PROCEDURE;
            const SpellProceduralEffectRow* procedure = ofKit ? g_table<SpellProceduralEffectRow>.Find(effect.effect) : nullptr;

            if (procedure && procedure->type == type) {
                return procedure;
            }
        }
    }

    return nullptr;
}

struct TrailTimes {
    uint32_t rows = 0;
    float delay = 0.0f;
    float end = 0.0f;
};

/// When the strips of a trail begin and when the last one is gone, in seconds.
TrailTimes TimesOf(const SpellProceduralEffectRow* procedure) {
    TrailTimes times;

    for (const WeaponTrailParamRow& row : g_table<WeaponTrailParamRow>.NewerRows()) {
        if (procedure && row.trailId == static_cast<uint32_t>(procedure->value[0])) {
            times.delay = times.rows++ ? std::max(times.delay, row.initialDelay) : row.initialDelay;
            times.end = std::max(times.end, row.initialDelay + row.duration + row.edgeLifeSpan);
        }
    }

    return times;
}

/// Of the trails a channel of the visual shows until its end, the first with a stroke in the first half second and one after more than 1.2 s.
const SpellProceduralEffectRow* StrokesOf(const SpellVisualRow& visual) {
    const bool isHeld = std::ranges::any_of(g_table<SpellVisualEventRow>.Rows(), [&](const SpellVisualEventRow& row) { return row.visualId == visual.id && row.startEvent == Event::EVENT_CHANNEL_START && row.endEvent == Event::EVENT_CHANNEL_END && row.targetType == SpellVisualEventRow::TARGET_CASTER; });
    const SpellProceduralEffectRow* const trail = isHeld ? ProcedureOf(visual, Event::EVENT_CHANNEL_START, SpellVisualEventRow::TARGET_CASTER, 27) : nullptr;
    uint32_t soon = 0;
    uint32_t late = 0;
    uint32_t between = 0;

    for (const WeaponTrailParamRow& row : g_table<WeaponTrailParamRow>.NewerRows()) {
        if (trail && row.trailId == static_cast<uint32_t>(trail->value[0])) {
            (row.initialDelay <= 0.5f ? soon : row.initialDelay >= 1.2f ? late : between)++;
        }
    }

    return soon && late && !between && NewerTrails::Has(static_cast<uint32_t>(trail->value[0])) ? trail : nullptr;
}

/// The strips of A that have begun, and those whose time is still to come.
struct Strokes {
    size_t begun = 0;
    size_t ahead = 0;
};

Strokes StrokesOfA() {
    Strokes strokes;

    for (const NewerTrails::Shown& shown : NewerTrails::ShownOn(WOWGUID{ s_cases.a.guid })) {
        (shown.isAhead ? strokes.ahead : strokes.begun)++;
    }

    return strokes;
}

/// Whether what an aura shows on who has it waits, long enough for the steps, and ends with it.
bool WaitsUnderAura(const SpellVisualRow& visual) {
    return std::ranges::any_of(g_table<SpellVisualEventRow>.Rows(), [&](const SpellVisualEventRow& row) {
        return row.visualId == visual.id && row.startEvent == Event::EVENT_AURA_START && row.endEvent == Event::EVENT_AURA_END && row.targetType == SpellVisualEventRow::TARGET_TARGET && row.startMinOffsetMs >= 400 && row.startMinOffsetMs <= 1000;
    });
}

/// Whether the cast of a visual has its caster play a strike the tables have a trail for.
bool HasStrike(const SpellVisualRow& visual) {
    for (const SpellVisualEventRow& row : g_table<SpellVisualEventRow>.Rows()) {
        if (row.visualId != visual.id || row.startEvent != SpellVisualEventRow::EVENT_CAST || row.targetType != SpellVisualEventRow::TARGET_CASTER) {
            continue;
        }

        for (const SpellVisualKitEffectRow& effect : g_table<SpellVisualKitEffectRow>.Rows()) {
            const bool ofKit = effect.kitId == static_cast<uint32_t>(row.kitId) && effect.effectType == SpellVisualKitEffectRow::TYPE_ANIMATION;
            const SpellVisualAnimRow* anim = ofKit ? g_table<SpellVisualAnimRow>.Find(effect.effect) : nullptr;

            const AnimKits::Segments segments = anim ? AnimKits::Of(anim->animKitId) : AnimKits::Segments();
            const int32_t strike = segments.empty() ? -1 : segments.front()->animId;

            if (std::ranges::any_of(g_table<WeaponTrailModelRow>.NewerRows(), [&](const WeaponTrailModelRow& trail) { return static_cast<int32_t>(trail.animationId) == strike; })) {
                return true;
            }
        }
    }

    return false;
}

/// The strips of A of the trail a procedure names, with the frames they were drawn in.
bool HasTrails(const SpellProceduralEffectRow& procedure, uint32_t* frames) {
    bool has = false;

    for (const NewerTrails::Shown& shown : NewerTrails::ShownOn(WOWGUID{ s_cases.a.guid })) {
        const bool isDrawn = shown.trail == static_cast<uint32_t>(procedure.value[0]) && !shown.waits && shown.edges >= 2;
        has = has || isDrawn;
        *frames += isDrawn ? shown.frames : 0;
    }

    return has;
}

struct AskedSurface {
    uint32_t spell = 0; // its aura gives a glow, without a duration, to the one who has it
    const EdgeGlowEffectRow* row = nullptr;
    const EdgeGlowEffectRow* above = nullptr; // of a greater priority
    const DissolveEffectRow* cover = nullptr; // without a duration, all its pictures in the data
    uint32_t covers = 0; // that can start
    bool cut = false;
    bool look = false;
    const SurfaceEffects* record = nullptr;
    const ShadowyEffectRow* brief = nullptr; // with a fade out longer than its duration
    uint32_t startedMs = 0;
    uint32_t lastSeenMs = 0;
    float most = 0.0f; // the greatest strength of it that was seen
};

AskedSurface s_surface;

void FindSurface() {
    s_surface = AskedSurface();

    for (const SpellRec& spell : g_table<SpellRec>.Rows()) {
        const SpellVisualRow* visual = s_surface.row ? nullptr : NewerVisuals::Of(&spell);

        if (!visual) {
            continue;
        }

        for (const SpellVisualEventRow& event : g_table<SpellVisualEventRow>.Rows()) {
            if (event.visualId != visual->id || event.startEvent != Event::EVENT_AURA_START || event.targetType != SpellVisualEventRow::TARGET_TARGET) {
                continue;
            }

            for (const SpellVisualKitEffectRow& effect : g_table<SpellVisualKitEffectRow>.Rows()) {
                const bool isGlow = effect.kitId == static_cast<uint32_t>(event.kitId) && effect.effectType == SpellVisualKitEffectRow::TYPE_EDGE_GLOW;
                const EdgeGlowEffectRow* row = isGlow ? g_table<EdgeGlowEffectRow>.Find(static_cast<int32_t>(effect.effect)) : nullptr;

                if (row && row->duration == 0.0f && row->initialDelay == 0.0f && row->fadeIn <= 0.5f && row->fadeOut >= 0.1f && row->fadeOut <= 0.5f) {
                    s_surface.spell = static_cast<uint32_t>(spell.m_ID);
                    s_surface.row = row;
                }
            }
        }
    }

    for (const EdgeGlowEffectRow& row : g_table<EdgeGlowEffectRow>.Rows()) {
        if (s_surface.row && !s_surface.above && row.priority > s_surface.row->priority && row.duration == 0.0f && row.initialDelay == 0.0f && row.fadeIn <= 0.5f && row.fadeOut <= 0.5f) {
            s_surface.above = &row;
        }
    }
}

const SurfaceEffects* SurfaceOf(uint64_t guid) {
    const CGObject_C* object = Object(guid);
    return object ? MaterialEffects::On(object) : nullptr;
}

bool HasGlowOf(uint64_t guid, const EdgeGlowEffectRow& row) {
    const SurfaceEffects* shown = SurfaceOf(guid);
    return shown && shown->values.glow && shown->values.glow->colour.x == row.glowRed && shown->values.glow->colour.y == row.glowGreen && shown->values.glow->colour.z == row.glowBlue && shown->values.glow->power == row.fresnelCoefficient;
}

MaterialEffects::Origin SurfaceOrigin(bool isEnded) {
    MaterialEffects::Origin origin;
    origin.event = g_table<SpellVisualEventRow>.Rows().data();
    origin.caster = WOWGUID{ s_cases.a.guid };
    origin.isEnded = isEnded;
    return origin;
}

/// Notes how strong the look of a unit is now. @return whether it is over
bool WatchBrief(uint64_t guid) {
    const SurfaceEffects* shown = SurfaceOf(guid);

    if (shown && shown->values.look) {
        s_surface.most = std::max(s_surface.most, shown->values.look->edgeStrength);
        s_surface.lastSeenMs = OsGetAsyncTimeMs();
    }

    return !shown && OsGetAsyncTimeMs() != s_surface.startedMs;
}

uint32_t EndSurface(uint64_t guid) {
    return MaterialEffects::End(Object(guid), [](const MaterialEffects::Origin& origin, bool) { return origin.caster == WOWGUID{ s_cases.a.guid }; });
}

void FindShown() {
    s_asked = AskedCases();
    const auto take = [](uint32_t& spell, const SpellProceduralEffectRow*& row, const SpellRec& of, const SpellProceduralEffectRow* found, bool good) {
        if (!spell && found && good) {
            spell = static_cast<uint32_t>(of.m_ID);
            row = found;
        }
    };

    for (const SpellRec& spell : g_table<SpellRec>.Rows()) {
        const SpellVisualRow* visual = NewerVisuals::Of(&spell);

        if (!visual) {
            continue;
        }

        const uint32_t id = static_cast<uint32_t>(spell.m_ID);

        for (const SpellVisualMissileRow& missile : g_table<SpellVisualMissileRow>.Rows()) {
            const SpellVisualEffectNameRow* name = visual->missileSetId && missile.setId == visual->missileSetId && spell.m_speed > 0.0f ? g_table<SpellVisualEffectNameRow>.Find(missile.effectNameId) : nullptr;

            if (!name || name->type != SpellVisualEffectNameRow::TYPE_FILE) {
                continue;
            }

            if (!s_asked.held && (visual->flags & SpellVisualRow::FLAG_HOLDS_MISSILE) && missile.attachment >= 0) {
                s_asked.held = id;
            }

            if (!s_asked.ground && (missile.flags & SpellVisualMissileRow::FLAG_FOLLOWS_GROUND) && spell.m_speed < 40.0f) {
                s_asked.ground = id;
            }

            const int32_t sound = static_cast<int32_t>(missile.soundId);

            if (!s_asked.sound && sound && spell.m_speed < 40.0f && SI2::SoundKitExists(sound) && !SI2::IsSoundKitLooping(sound)) {
                s_asked.sound = id;
            }

            const int32_t motion = static_cast<int32_t>(missile.missileMotionId);

            if (!s_asked.motion && motion && spell.m_speed >= 10.0f && spell.m_speed <= 20.0f && !g_table<SpellMissileMotionRec>.Find(motion) && MissileMotions::CountOf(motion) > 1) {
                s_asked.motion = id;
                s_asked.motionCount = MissileMotions::CountOf(motion);
            }
        }

        const SpellProceduralEffectRow* tint = ProcedureOf(*visual, Event::EVENT_AURA_START, SpellVisualEventRow::TARGET_TARGET, 1);
        take(s_asked.tint, s_asked.tintRow, spell, tint, true);
        const SpellProceduralEffectRow* opacity = ProcedureOf(*visual, Event::EVENT_AURA_START, SpellVisualEventRow::TARGET_TARGET, 14);
        take(s_asked.opacity, s_asked.opacityRow, spell, opacity, opacity && opacity->value[0] > 0.0f && opacity->value[0] < 0.9f && opacity->value[2] == 0.0f);
        const SpellProceduralEffectRow* flash = ProcedureOf(*visual, Event::EVENT_IMPACT, SpellVisualEventRow::TARGET_TARGET, 13);
        take(s_asked.flash, s_asked.flashRow, spell, flash, flash && flash->value[2] > 1.0f && spell.m_speed == 0.0f);
        const SpellProceduralEffectRow* trail = ProcedureOf(*visual, Event::EVENT_CAST, SpellVisualEventRow::TARGET_CASTER, 8);
        take(s_asked.trail, s_asked.trailRow, spell, trail, trail && trail->value[2] > 200.0f);
        const SpellProceduralEffectRow* newerTrail = ProcedureOf(*visual, Event::EVENT_CAST, SpellVisualEventRow::TARGET_CASTER, 27);
        const bool isShown = newerTrail && NewerTrails::Has(static_cast<uint32_t>(newerTrail->value[0]));
        const TrailTimes times = TimesOf(isShown ? newerTrail : nullptr);
        take(s_asked.newerTrail, s_asked.newerTrailRow, spell, newerTrail, times.rows && times.delay == 0.0f && times.end <= 2.5f);
        const SpellProceduralEffectRow* strokes = s_asked.strokes ? nullptr : StrokesOf(*visual);
        take(s_asked.strokes, s_asked.strokesRow, spell, strokes, true);
        s_asked.laterAura = !s_asked.laterAura && WaitsUnderAura(*visual) ? id : s_asked.laterAura;
        take(s_asked.trailLook, s_asked.trailLookRow, spell, newerTrail, isShown && !times.rows && !s_asked.trailLook && HasStrike(*visual));
    }

    Trace("a missile is held by spell %u, goes over the ground for %u, has a sound that does not loop for %u; a tint %u, an opacity %u, a flash %u, a trail %u", s_asked.held, s_asked.ground, s_asked.sound, s_asked.tint, s_asked.opacity,
        s_asked.flash, s_asked.trail);
    Check(s_asked.held && s_asked.ground && s_asked.sound && s_asked.tint && s_asked.opacity && s_asked.flash && s_asked.trail && s_asked.laterAura, "the data has a spell for each");

    // With the tables, a spell that is not found would leave its steps without anything to check.
    if (g_table<WeaponTrailRow>.NewerRows().empty()) {
        Trace("the data has no textured trails");
    } else {
        Check(s_asked.newerTrail && s_asked.trailLook && s_asked.strokes, "the data has a spell with a textured trail %u, with one in the look of its strike %u, with one of several strokes in a channel %u", s_asked.newerTrail, s_asked.trailLook,
            s_asked.strokes);
    }

    uint32_t delay = 0;

    if (g_table<SoundKitAdvancedRow>.NewerRows().empty()) {
        Trace("the data has no sounds that wait");
    } else {
        Check(WaitingSound(&delay) != 0, "the data has a sound that waits");
    }
}

const RunningNewerVisuals* BoxOf(uint64_t guid) {
    CGObject_C* object = Object(guid);
    return object && object->m_entity ? static_cast<const RunningNewerVisuals*>(Ecs::BoxOf(object->m_entity, Ecs::BOX_NEWER_VISUALS)) : nullptr;
}

/// A holds a missile: it is on its model, and nothing flies.
void CheckHolds(const char* when) {
    const RunningNewerVisuals* box = BoxOf(s_cases.a.guid);
    s_asked.model = box && !box->held.empty() ? box->held.front().model.get() : nullptr;
    Check(s_asked.model && s_asked.model->m_attachParent == Object(s_cases.a.guid)->GetObjectModel() && box->flights.empty(), "%s: the missile is on A", when);
}

void StartHeld() {
    SendSpellStart(s_cases.a.guid, ++s_cases.casts, s_asked.held, 5000, s_cases.d.guid);
}

/// The colour a unit is drawn with, as the procedures say it: 0xRRGGBB.
uint32_t TintOf(uint64_t guid) {
    const UnitEffects& effects = Units::Effects(Unit::From(Object(guid)));
    const CImVector color = effects.m_procEffects ? effects.m_procEffects->m_color : CImVector();
    return (static_cast<uint32_t>(color.r) << 16) | (static_cast<uint32_t>(color.g) << 8) | color.b;
}

uint32_t OpacityOf(uint64_t guid) {
    return Object(guid)->m_fade->m_alpha;
}

} // namespace

static void StepsMissiles(Script& script) {
    script.After(500, "A starts a cast that holds its missile", [] {
        FindShown();
        StartHeld();
    });
    script.After(300, "the missile shows, and the cast is interrupted", [] {
        CheckHolds("a cast");
        SendSpellFailure(s_cases.a.guid, s_cases.casts, s_asked.held, static_cast<uint8_t>(SpellCastResult::SPELL_FAILED_INTERRUPTED));
    });
    script.After(100, "after it", [] {
        Check(!BoxOf(s_cases.a.guid), "nothing is held after a cast that failed");
        StartHeld();
    });
    script.After(300, "the cast goes", [] {
        CheckHolds("a cast that goes");
        SendGo(s_cases.a.guid, s_cases.casts, s_asked.held, { s_cases.d.guid });
    });
    script.After(100, "the missile flies", [] {
        const RunningNewerVisuals* box = BoxOf(s_cases.a.guid);
        // The first of its set is the one that was held; its motion may send others beside it.
        const auto first = box ? std::find_if(box->flights.begin(), box->flights.end(), [](const RunningNewerVisuals::Flight& flight) { return flight.leads; }) : std::vector<RunningNewerVisuals::Flight>::const_iterator();
        const CEffect* effect = box && first != box->flights.end() ? ModelOf(s_cases.a.guid, *first) : nullptr;
        Check(effect && effect->m_model == s_asked.model && !effect->m_model->m_attachParent && box->held.empty(), "it is the one A held, off its model");
        Check(effect && (first->from - Object(s_cases.a.guid)->GetPosition()).Mag() < 5.0f, "it left from A");
    });
    script.When("it arrived", [] { return NewerVisuals::Waiting() == 0; }, 5000, StartHeld);
    script.After(300, "A goes out of range in its cast", [] {
        CheckHolds("a cast whose caster goes");
        Update().OutOfRange({ s_cases.a.guid }).Send();
    });
    script.After(200, "A is gone", [] {
        Check(!HasObject(s_cases.a.guid) && Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS) == 0, "the missile went with A");
        Update().Create(s_cases.a).Send();
    });
    script.When("A is there", [] { return HasObject(s_cases.a.guid); }, 20000);

    script.After(1000, "A sends a missile over the ground at D", [] { SendGo(s_cases.a.guid, ++s_cases.casts, s_asked.ground, { s_cases.d.guid }); });
    script.When("it is half way", [] { return !BoxOf(s_cases.a.guid) || BoxOf(s_cases.a.guid)->flights.empty() || (BoxOf(s_cases.a.guid)->flights.front().led && BoxOf(s_cases.a.guid)->flights.front().led->m_progress > 0.5f); }, 5000, [] {
        const RunningNewerVisuals* box = BoxOf(s_cases.a.guid);

        if (!box || box->flights.empty()) {
            Check(false, "a missile flies over the ground");
            return;
        }

        const RunningNewerVisuals::Flight& flight = box->flights.front();
        const CMissile& led = *flight.led;
        const C3Vector up(led.m_position.x, led.m_position.y, led.m_position.z + 2.0f);
        const C3Vector down(led.m_position.x, led.m_position.y, led.m_position.z - 30.0f);
        C3Vector ground;
        float part = 1.0f;
        const bool known = World::Intersect(up, down, &ground, &part, WORLD_QUERY_M2_COLLISION | WORLD_QUERY_WMO_COLLISION | WORLD_QUERY_TERRAIN, nullptr) != 0;
        const float over = led.m_position.z - ground.z;
        const float line = flight.from.z + (flight.to.z - flight.from.z) * led.m_progress;
        Check(known && over > led.m_groundOffset - 0.1f && over < led.m_groundOffset + 1.0f, "at %.2f of its way it is %.2f yards over what is below, asked for %.2f, and %.2f over its line", led.m_progress, over, led.m_groundOffset,
            led.m_position.z - line);
    });
    script.When("it arrived", [] { return NewerVisuals::Waiting() == 0; }, 5000);

    script.After(1000, "A sends missiles with a sound at C and D", [] { SendGo(s_cases.a.guid, ++s_cases.casts, s_asked.sound, { s_cases.c.guid, s_cases.d.guid }); });
    script.After(150, "in flight", [] {
        const RunningNewerVisuals* box = BoxOf(s_cases.a.guid);
        size_t sounding = 0;
        size_t flying = 0;

        if (box) {
            flying = box->flights.size();
            sounding = static_cast<size_t>(std::count_if(box->flights.begin(), box->flights.end(), [](const RunningNewerVisuals::Flight& flight) { return flight.led && SI2::IsPlaying(&flight.led->m_missileSound); }));
        }

        Check(flying > 0 && sounding == flying, "each of the %zu missiles has its sound (%zu)", flying, sounding);
    });
    script.When("they arrived", [] { return NewerVisuals::Waiting() == 0; }, 20000);

    script.After(1000, "A sends missiles that fly by a motion of the newer table", [] {
        uint32_t others = 0;

        for (const SpellMissileMotionRec& row : g_table<SpellMissileMotionRec>.Rows()) {
            const MissileMotionRow* newer = g_table<MissileMotionRow>.Find(static_cast<uint32_t>(row.m_id));
            MissileMotions::Motion motion;
            others += !MissileMotions::Find(row.m_id, &motion) || motion.script != (newer ? newer->script : row.m_scriptBody);
        }

        Check(others == 0, "a motion is the one of the newer table when it has it, else the one of the 3.3.5 table (%zu rows of it, %u others)", g_table<MissileMotionRow>.Rows().size(), others);

        if (s_asked.motion) {
            SendGo(s_cases.a.guid, ++s_cases.casts, s_asked.motion, { s_cases.d.guid });
        } else {
            Trace("the data has no spell whose motion the newer table alone has: no missile is sent");
        }
    });
    script.After(400, "in flight", [] {
        const RunningNewerVisuals* box = s_asked.motion ? BoxOf(s_cases.a.guid) : nullptr;
        size_t onPath = 0;

        if (box) {
            onPath = static_cast<size_t>(std::count_if(box->flights.begin(), box->flights.end(), [](const RunningNewerVisuals::Flight& flight) {
                return flight.led && flight.led->HasMotion() && (flight.led->m_lastModelPos - flight.led->m_position).Mag() > 0.1f;
            }));
        }

        Check(!s_asked.motion || (box && box->flights.size() == static_cast<size_t>(s_asked.motionCount) && onPath == box->flights.size()), "spell %u: %zu of %d missiles are off the straight line", s_asked.motion, onPath, s_asked.motionCount);
    });
    script.When("they arrived", [] { return NewerVisuals::Waiting() == 0; }, 20000);
}

/// The effects of B this picks.
template <class Test>
static uint32_t EffectsOfB(const Test& test) {
    uint32_t count = 0;

    for (const CEffect* effect = Object(s_cases.b.guid)->m_effectList; effect; effect = effect->m_next) {
        count += !(effect->m_flags & CEffect::EFFECT_FLAGS::EFFECT_DESTROY_PENDING) && test(*effect);
    }

    return count;
}

static uint32_t ItemLooksOfB() {
    return EffectsOfB([](const CEffect& effect) { return (effect.m_flags & CEffect::EFFECT_FLAGS::EFFECT_ITEM_VISUAL) != 0; });
}

/// How many starts wait on B for an aura of this caster.
static size_t WaitingOnB(uint64_t caster) {
    const RunningNewerVisuals* const box = BoxOf(s_cases.b.guid);
    return box ? static_cast<size_t>(std::ranges::count_if(box->later, [&](const RunningNewerVisuals::Later& later) { return !later.end && later.spellId == s_asked.laterAura && later.caster.m_guid == caster; })) : 0;
}

/// A sound with a wait that is long enough to be seen, and that is not heard in the time of the steps after it.
static uint32_t WaitingSound(uint32_t* delay) {
    for (const SoundKitRow& kit : g_table<SoundKitRow>.NewerRows()) {
        const SoundKitAdvancedRow* more = g_table<SoundKitAdvancedRow>.Find(kit.soundKitAdvancedId);

        if (more && more->delayMin >= 600 && more->delayMax <= 1200 && SI2::SoundKitExists(static_cast<int32_t>(kit.id)) && !(kit.flags & SoundKitRow::FLAG_LOOPING)) {
            *delay = more->delayMax;
            return kit.id;
        }
    }

    return 0;
}

static void StepsProcedures(Script& script) {
    script.After(1000, "B has an aura of A and of C that shows after a while", [] {
        SendAuras(s_cases.b.guid, { { 0, s_asked.laterAura, BUFF, 80, 1, s_cases.a.guid, 60000 }, { 1, s_asked.laterAura, BUFF, 80, 1, s_cases.c.guid, 60000 } }, false);
    });
    script.After(100, "the one of A ends before it showed", [] {
        Check(WaitingOnB(s_cases.a.guid) && WaitingOnB(s_cases.c.guid), "both wait (%zu and %zu)", WaitingOnB(s_cases.a.guid), WaitingOnB(s_cases.c.guid));
        SendAuras(s_cases.b.guid, { { 0, 0, 0, 0, 0, 0, 0 } }, false);
    });
    script.After(100, "the one of C still waits", [] {
        Check(!WaitingOnB(s_cases.a.guid) && WaitingOnB(s_cases.c.guid), "what waited for A is forgotten, what waits for C is not (%zu and %zu)", WaitingOnB(s_cases.a.guid), WaitingOnB(s_cases.c.guid));
    });
    script.After(1000, "the one of C ends", [] {
        Check(!WaitingOnB(s_cases.c.guid), "it started");
        // With the look of an item, of an event that names no end: the aura ends it all the same.
        const SpellRec* const spell = g_table<SpellRec>.Find(static_cast<int32_t>(s_asked.laterAura));
        s_asked.once = SpellVisualEventRow();
        s_asked.once.visualId = NewerVisuals::Of(spell)->id;
        s_asked.once.startEvent = Event::EVENT_AURA_START;
        s_asked.once.endEvent = Event::EVENT_ONE_SHOT;
        UnitProcedure procedure;
        procedure.event = &s_asked.once;
        SpellProceduralEffectRow item;
        item.type = 17;
        item.value[1] = 6948.0f;
        NewerProcedures::Show(Unit::From(Object(s_cases.b.guid)), spell, item, procedure);
        Check(ItemLooksOfB() == 1, "B has the look of an item (%u)", ItemLooksOfB());
        SendAuras(s_cases.b.guid, { { 1, 0, 0, 0, 0, 0, 0 } }, false);
    });
    script.After(1000, "B has an aura that tints of A and of C", [] {
        Check(ItemLooksOfB() == 0, "the look of the item went with the aura");
        SendAuras(s_cases.b.guid, { { 0, s_asked.tint, BUFF, 80, 1, s_cases.a.guid, 60000 }, { 1, s_asked.tint, BUFF, 80, 1, s_cases.c.guid, 60000 } }, false);
    });
    script.After(300, "the one of A ends", [] {
        const uint32_t color = static_cast<uint32_t>(s_asked.tintRow->value[0]);
        Check(TintOf(s_cases.b.guid) == color, "B has the colour of the row: %06X of %06X", TintOf(s_cases.b.guid), color);
        SendAuras(s_cases.b.guid, { { 0, 0, 0, 0, 0, 0, 0 } }, false);
    });
    script.After(300, "the one of C ends", [] {
        Check(Units::Effects(Unit::From(Object(s_cases.b.guid))).m_procEffects != nullptr, "B keeps the colour of the aura of C");
        SendAuras(s_cases.b.guid, { { 1, 0, 0, 0, 0, 0, 0 } }, false);
    });
    script.After(300, "B has an aura that makes it see-through", [] {
        Check(!Units::Effects(Unit::From(Object(s_cases.b.guid))).m_procEffects, "B has its own colour again");
        SendAuras(s_cases.b.guid, { { 0, s_asked.opacity, BUFF, 80, 1, s_cases.a.guid, 60000 } }, false);
    });
    script.After(1500, "it ends", [] {
        const uint32_t asked = static_cast<uint32_t>(s_asked.opacityRow->value[0] * 255.0f);
        Check(OpacityOf(s_cases.b.guid) + 1 >= asked && OpacityOf(s_cases.b.guid) <= asked + 1, "B has the opacity of the row: %u of %u", OpacityOf(s_cases.b.guid), asked);
        SendAuras(s_cases.b.guid, { { 0, 0, 0, 0, 0, 0, 0 } }, false);
    });
    // No spell at hand holds one on another unit than its caster: it is given to the unit as the kit of a missile would.
    script.After(1500, "A holds a tint and an opacity on B", [] {
        Check(OpacityOf(s_cases.b.guid) == 255, "B is whole again (%u)", OpacityOf(s_cases.b.guid));
        const Unit unit = Unit::From(Object(s_cases.b.guid));
        UnitProcedure procedure;
        procedure.event = g_table<SpellVisualEventRow>.Rows().data();
        procedure.starter = WOWGUID{ s_cases.a.guid };
        NewerProcedures::Show(unit, g_table<SpellRec>.Find(static_cast<int32_t>(s_asked.tint)), *s_asked.tintRow, procedure);
        NewerProcedures::Show(unit, g_table<SpellRec>.Find(static_cast<int32_t>(s_asked.opacity)), *s_asked.opacityRow, procedure);
        SpellProceduralEffectRow item;
        item.type = 17;
        item.value[1] = 6948.0f;
        NewerProcedures::Show(unit, nullptr, item, procedure);
        uint32_t delay = 0;

        if (const uint32_t sound = WaitingSound(&delay)) {
            CEffect* effect = new (SMemAlloc(sizeof(CEffect), __FILE__, __LINE__, 0)) CEffect();
            effect->AddSoundEffect(static_cast<int32_t>(sound), 0, 0, nullptr, unit.Object(), 0);
            Check(effect->m_waitingSound == static_cast<int32_t>(sound), "the sound %u waits, %u ms at most", sound, delay);
            effect->Release();
        }
    });
    script.After(300, "they are there", [] {
        uint32_t delay = 0;
        const uint32_t waiting = EffectsOfB([](const CEffect& effect) { return effect.m_waitingSound != 0; });
        Check(!WaitingSound(&delay) || waiting == 1, "the sound still waits (%u)", waiting);
        Check(ItemLooksOfB() == 1, "B has the look of an item (%u)", ItemLooksOfB());
    });
    script.After(1500, "A goes out of sight", [] {
        Check(Units::Effects(Unit::From(Object(s_cases.b.guid))).m_procEffects && OpacityOf(s_cases.b.guid) < 255, "B keeps both while A is there (%u)", OpacityOf(s_cases.b.guid));
        Check(EffectsOfB([](const CEffect& effect) { return effect.m_waitingSound != 0; }) == 0, "the sound was heard");
        Update().OutOfRange({ s_cases.a.guid }).Send();
    });
    script.After(1500, "A is gone", [] {
        const UnitEffects& effects = Units::Effects(Unit::From(Object(s_cases.b.guid)));
        Check(!HasObject(s_cases.a.guid) && !effects.m_procEffects && !effects.m_auraEffects && OpacityOf(s_cases.b.guid) == 255, "B has its colour again and is whole (%u)", OpacityOf(s_cases.b.guid));
        Check(ItemLooksOfB() == 0, "and has the look of the item no more");
        // A kind of sound of a unit: those the client has, and one of those it has not.
        const Unit unit = Unit::From(Object(s_cases.b.guid));
        Check(KitSounds::Play(unit, 1) && KitSounds::Play(unit, 25) && !KitSounds::Play(unit, 38) && !KitSounds::Play(nullptr, 1), "the kinds of sounds of a unit the client has are played");
        Update().Create(s_cases.a).Send();
    });
    script.When("A is there", [] { return HasObject(s_cases.a.guid); }, 20000);
    script.After(1000, "A hits B with a spell that flashes", [] {
        SendGo(s_cases.a.guid, ++s_cases.casts, s_asked.flash, { s_cases.b.guid });
    });
    script.After(100, "B flashes, and goes out of range", [] {
        const Unit unit = Unit::From(Object(s_cases.b.guid));
        Check(unit.State().m_tint && unit.State().m_tint->m_flashDuration == static_cast<uint32_t>(s_asked.flashRow->value[2] * 1000.0f), "B flashes for the time of the row, %.1f s", s_asked.flashRow->value[2]);
        Update().OutOfRange({ s_cases.b.guid }).Send();
    });
    script.After(200, "B comes back", [] { Update().Create(s_cases.b).Send(); });
    script.When("B is there", [] { return HasObject(s_cases.b.guid); }, 20000, [] {
        SetMainHand(s_cases.a, true);
        s_cases.a.Set(F_UNIT_BYTES_2, 1);
        Update().Values(s_cases.a, { MAIN_HAND, F_UNIT_BYTES_2 }).Send();
    });
    script.After(2000, "A strikes with a trail", [] { SendGo(s_cases.a.guid, ++s_cases.casts, s_asked.trail, { s_cases.b.guid }); });
    script.After(100, "the trail", [] {
        const Unit unit = Unit::From(Object(s_cases.a.guid));
        const WTOBJECT* trail = unit.State().m_weapons.m_weaponTrails[0];
        const SWING* swing = trail ? trail->m_swing : nullptr;
        const uint32_t color = static_cast<uint32_t>(s_asked.trailRow->value[0]);
        Check(swing && swing->m_duration == static_cast<uint32_t>(s_asked.trailRow->value[2]) && swing->m_color.r == static_cast<uint8_t>(color >> 16) && swing->m_color.b == static_cast<uint8_t>(color),
            "the weapon of A draws a trail with the colour and for the time of the row, %u ms", swing ? swing->m_duration : 0);

        if (s_asked.newerTrail) {
            SendGo(s_cases.a.guid, ++s_cases.casts, s_asked.newerTrail, { s_cases.b.guid });
        }
    });
    script.After(200, "the textured trail", [] {
        uint32_t frames = 0;
        Check(!s_asked.newerTrail || HasTrails(*s_asked.newerTrailRow, &frames), "the weapon of A draws the textured trail of spell %u, in %u frames", s_asked.newerTrail, frames);
    });
    script.After(3000, "it is over", [] {
        Check(!s_asked.newerTrail || NewerTrails::ShownOn(WOWGUID{ s_cases.a.guid }).empty(), "nothing of it is left");
        NewerTrails::Show(Unit::From(Object(s_cases.a.guid)), 0xFFFFFFFF);
        Check(!NewerTrails::Has(0) && !NewerTrails::Has(0xFFFFFFFF), "a trail without a row is none");

        if (s_asked.trailLook) {
            SendGo(s_cases.a.guid, ++s_cases.casts, s_asked.trailLook, { s_cases.b.guid });
        }
    });
    script.When("the trail of a strike in the look of its spell", [] {
        uint32_t frames = 0;
        return !s_asked.trailLook || (HasTrails(*s_asked.trailLookRow, &frames) && frames >= 2);
    }, 1500);
    script.After(0, "it was drawn", [] { Trace("the strike of spell %u gave its trail the times", s_asked.trailLook); });
    script.When("it is over too", [] { return NewerTrails::ShownOn(WOWGUID{ s_cases.a.guid }).empty(); }, 5000);
    script.After(500, "A channels a trail of several strokes, and has the same of an event without an end", [] {
        if (s_asked.strokes) {
            Channels(s_cases.a, s_asked.strokes, s_cases.b.guid);
            s_asked.once = SpellVisualEventRow();
            s_asked.once.visualId = NewerVisuals::Of(g_table<SpellRec>.Find(static_cast<int32_t>(s_asked.strokes)))->id;
            s_asked.once.startEvent = Event::EVENT_CAST;
            s_asked.once.endEvent = Event::EVENT_ONE_SHOT;
            NewerTrails::Show(Unit::From(Object(s_cases.a.guid)), static_cast<uint32_t>(s_asked.strokesRow->value[0]), { &s_asked.once, s_asked.strokes, WOWGUID{ s_cases.a.guid } });
        }
    });
    script.After(600, "the channel ends before the last stroke", [] {
        const Strokes before = StrokesOfA();

        if (s_asked.strokes) {
            NewerVisuals::ChannelEnd(Unit::From(Object(s_cases.a.guid)), static_cast<int32_t>(s_asked.strokes));
            const Strokes after = StrokesOfA();
            Check(before.begun && before.ahead && after.begun == before.begun && after.ahead * 2 == before.ahead, "spell %u: of %zu strokes that have begun %zu go on, of %zu to come %zu are left, those of the event without an end", s_asked.strokes,
                before.begun, after.begun, before.ahead, after.ahead);
            Channels(s_cases.a, 0, 0);
        }
    });
    script.When("nothing of them is left", [] { return NewerTrails::ShownOn(WOWGUID{ s_cases.a.guid }).empty(); }, 5000, [] {
        SetMainHand(s_cases.a, false);
        Update().Values(s_cases.a, { MAIN_HAND }).Send();
    });
}

/// Whether the last frame drew these parts of effects and no other.
static bool DrewOnly(std::initializer_list<ModernPrograms::ModelEffectPart> parts) {
    const SurfaceEffects::Draws draws = SurfaceEffects::LastDraws();

    for (uint32_t i = 0; i < draws.size(); i++) {
        const bool isAsked = std::ranges::find(parts, static_cast<ModernPrograms::ModelEffectPart>(i)) != parts.end();

        if (isAsked != (draws[i] != 0)) {
            return false;
        }
    }

    return true;
}

/// What a kit does to the surface of a unit: the values, and the parts that are drawn of them. The file of each part is that of ChooseModelEffectPrograms.
static void StepsSurface(Script& script) {
    using enum ModernPrograms::ModelEffectPart;
    script.After(1000, "B has an aura with a glow", [] {
        FindSurface();
        Check(DrewOnly({}), "nothing is drawn before: %s", SurfaceDraws().c_str());
        Check(s_surface.row && s_surface.above, "the data has an aura with a glow, spell %u, and one of a greater priority", s_surface.spell);
        SendAuras(s_cases.b.guid, { { 0, s_surface.spell, BUFF, 80, 1, s_cases.a.guid, 60000 } }, false);
    });
    script.After(1000, "it shows, and one of a greater priority comes", [] {
        s_surface.record = SurfaceOf(s_cases.b.guid);
        const float asked = s_surface.row->glowAlpha * s_surface.row->glowMultiplier;
        Check(HasGlowOf(s_cases.b.guid, *s_surface.row) && std::fabs(s_surface.record->values.glow->strength - asked) < 0.01f, "B has the glow of its row, %.2f", asked);
        Check(DrewOnly({ Glow }), "its glow is drawn, and nothing else: %s", SurfaceDraws().c_str());
        const uint32_t type = SpellVisualKitEffectRow::TYPE_EDGE_GLOW;
        const int32_t above = static_cast<int32_t>(s_surface.above->id);
        Check(MaterialEffects::Start(Object(s_cases.b.guid), type, above, SurfaceOrigin(false)) == MaterialEffects::Answer::NoEnd, "without an end, one without a duration is refused");
        Check(MaterialEffects::Start(Object(s_cases.b.guid), type, 0x7FFFFFFF, SurfaceOrigin(true)) == MaterialEffects::Answer::NoRow, "a row that is not there is refused");
        Check(MaterialEffects::Start(Object(s_cases.b.guid), type, above, SurfaceOrigin(true)) == MaterialEffects::Answer::Started, "the other one starts");
    });
    script.After(1000, "it ends", [] {
        Check(HasGlowOf(s_cases.b.guid, *s_surface.above) && SurfaceOf(s_cases.b.guid) == s_surface.record, "the greater priority shows, in the same record");
        MaterialEffects::End(Object(s_cases.b.guid), [](const MaterialEffects::Origin& origin, bool) { return origin.spellId == 0; });
    });
    script.After(1000, "the aura ends", [] {
        Check(HasGlowOf(s_cases.b.guid, *s_surface.row), "the first one shows again");
        SendAuras(s_cases.b.guid, { { 0, 0, 0, 0, 0, 0, 0 } }, false);
    });
    script.After(1000, "C is covered", [] {
        Check(!SurfaceOf(s_cases.b.guid), "nothing is left after the fade");
        Check(DrewOnly({}), "nor drawn: %s", SurfaceDraws().c_str());

        for (const DissolveEffectRow& row : g_table<DissolveEffectRow>.Rows()) {
            if (row.duration != 0.0f || row.fadeInTime > 0.5f || row.startValue != 0.0f || row.endValue != 1.0f || row.curveId) {
                continue;
            }

            if (MaterialEffects::Start(Object(s_cases.c.guid), SpellVisualKitEffectRow::TYPE_DISSOLVE, row.id, SurfaceOrigin(true)) == MaterialEffects::Answer::Started) {
                s_surface.covers++;
                s_surface.cover = &row;
                break;
            }
        }

        Trace("%s cover has all its pictures", s_surface.cover ? "a" : "no");
    });
    script.After(1000, "C goes out of sight", [] {
        const SurfaceEffects* shown = SurfaceOf(s_cases.c.guid);
        Check(s_surface.cover ? shown && shown->values.cover && shown->values.cover->share == 1.0f && shown->pictures[0] : !shown, "C is covered whole when the pictures are there, and else not at all");
        Check(s_surface.cover ? DrewOnly({ Layer }) : DrewOnly({}), "it is laid over what C shows: %s", SurfaceDraws().c_str());
        Check(EndSurface(s_cases.c.guid) == s_surface.covers, "it ends");
        Update().OutOfRange({ s_cases.c.guid }).Send();
    });
    script.After(500, "B is cut, in two colours", [] {
        Check(DrewOnly({}), "nothing is drawn of who left: %s", SurfaceDraws().c_str());

        for (const DissolveEffectRow& row : g_table<DissolveEffectRow>.Rows()) {
            if (!s_surface.cut && row.duration == 0.0f && !(row.flags & DissolveEffectRow::FLAG_LAID_OVER) && row.startValue > 0.0f && row.endValue > 0.0f && row.endValue < 1.0f && !row.curveId) {
                s_surface.cut = MaterialEffects::Start(Object(s_cases.b.guid), SpellVisualKitEffectRow::TYPE_DISSOLVE, row.id, SurfaceOrigin(true)) == MaterialEffects::Answer::Started;
            }
        }

        for (const ShadowyEffectRow& row : g_table<ShadowyEffectRow>.Rows()) {
            if (!s_surface.look && row.duration == 0.0f && row.initialDelay == 0.0f && row.fadeInTime <= 0.5f && row.fadeOutTime <= 0.5f) {
                s_surface.look = MaterialEffects::Start(Object(s_cases.b.guid), SpellVisualKitEffectRow::TYPE_SHADOWY, row.id, SurfaceOrigin(true)) == MaterialEffects::Answer::Started;
            }
        }

        Check(s_surface.cut && s_surface.look, "both start");
    });
    script.After(1500, "it ends", [] {
        const SurfaceEffects::Draws draws = SurfaceEffects::LastDraws();
        const uint32_t band = draws[static_cast<size_t>(Band)];
        Check(draws[static_cast<size_t>(Look)] && draws[static_cast<size_t>(CutDepth)] >= band && band, "its look, its own depth and what burns are drawn: %s", SurfaceDraws().c_str());
        Check(!draws[static_cast<size_t>(Glow)] && !draws[static_cast<size_t>(Layer)], "nothing else is");
        EndSurface(s_cases.b.guid);
    });
    script.After(1500, "nothing is left of it; B has a look that fades out for longer than it lasts", [] {
        Check(DrewOnly({}), "nothing is drawn: %s", SurfaceDraws().c_str());
        const auto isPlain = [](uint32_t curve) { return !curve || (Curves::IsPlayable(curve) && Curves::At(curve, 0.5f) == 0.5f && Curves::At(curve, 1.0f) == 1.0f); };

        for (const ShadowyEffectRow& row : g_table<ShadowyEffectRow>.Rows()) {
            if (!s_surface.brief && row.duration > 0.0f && row.fadeOutTime > row.duration && row.fadeInTime <= row.duration && row.initialDelay == 0.0f && isPlain(row.curveId) && row.outerStrength * row.value > 0.0f) {
                s_surface.brief = &row;
            }
        }

        Check(s_surface.brief && MaterialEffects::Start(Object(s_cases.b.guid), SpellVisualKitEffectRow::TYPE_SHADOWY, s_surface.brief->id, SurfaceOrigin(false)) == MaterialEffects::Answer::Started, "it starts");
        s_surface.startedMs = OsGetAsyncTimeMs();
    });
    script.When("it is over", [] { return s_surface.brief && WatchBrief(s_cases.b.guid); }, 10000, [] {
        const float whole = s_surface.brief->outerStrength * s_surface.brief->value;
        const float seconds = static_cast<float>(s_surface.lastSeenMs - s_surface.startedMs) * 0.001f;
        Check(s_surface.most > 0.8f * whole && s_surface.most <= whole, "it was as strong as its row says: %.2f of %.2f", s_surface.most, whole);
        // It is looked at a frame after its values were made.
        const float all = s_surface.brief->duration + s_surface.brief->fadeOutTime + 0.05f;
        Check(seconds > s_surface.brief->duration + 0.5f * s_surface.brief->fadeOutTime && seconds < all, "and faded after its %.2f seconds, for %.2f: it was seen for %.2f",
            s_surface.brief->duration, s_surface.brief->fadeOutTime, seconds);
    });
    script.After(500, "C comes back", [] { Update().Create(s_cases.c).Send(); });
    script.When("C is there", [] { return HasObject(s_cases.c.guid); }, 20000, [] { Check(!SurfaceOf(s_cases.c.guid), "nothing of it came back"); });
}

// ---- Chains and beams.

namespace {

/// The spells whose newer visual ties the caster to others, 0 when the data has none.
struct ChainCases {
    uint32_t aura = 0;    // for as long as the aura lasts
    uint32_t channel = 0; // for as long as the channel lasts
    uint32_t cast = 0;    // for the time of the chain
    uint32_t castMs = 0;
    uint32_t onGround = 0; // a spell whose models show textures on the ground whatever the setting
};

ChainCases s_chains;

/// What a row asks for between two people; its chain is 0 when it asks for none.
NewerChains::Asked ChainOf(const SpellVisualRow& visual, const SpellVisualEventRow& row) {
    NewerVisuals::Moment moment;
    moment.visual = &visual;
    moment.event = row.startEvent;
    moment.caster = WOWGUID{ s_cases.a.guid };
    moment.target = WOWGUID{ s_cases.b.guid };

    for (const SpellVisualKitEffectRow& effect : g_table<SpellVisualKitEffectRow>.Rows()) {
        if (effect.kitId != static_cast<uint32_t>(row.kitId)) {
            continue;
        }

        const SpellProceduralEffectRow* procedure = effect.effectType == SpellVisualKitEffectRow::TYPE_PROCEDURE ? g_table<SpellProceduralEffectRow>.Find(effect.effect) : nullptr;

        if (procedure && NewerChains::IsChain(*procedure)) {
            return NewerChains::OfProcedure(moment, *procedure, false);
        }

        if (effect.effectType == SpellVisualKitEffectRow::TYPE_BEAM) {
            return NewerChains::OfBeam(moment, effect.effect, false);
        }
    }

    return {};
}

void FindChains() {
    s_chains = ChainCases();

    for (const SpellRec& spell : g_table<SpellRec>.Rows()) {
        const SpellVisualRow* visual = NewerVisuals::Of(&spell);

        if (!visual || (s_chains.aura && s_chains.channel && s_chains.cast)) {
            continue;
        }

        for (const SpellVisualEventRow& row : g_table<SpellVisualEventRow>.Rows()) {
            const bool aura = row.startEvent == Event::EVENT_AURA_START && row.endEvent == Event::EVENT_AURA_END && row.targetType == SpellVisualEventRow::TARGET_TARGET;
            const bool channel = row.startEvent == Event::EVENT_CHANNEL_START && row.endEvent == Event::EVENT_CHANNEL_END;
            const bool cast = row.startEvent == Event::EVENT_CAST && row.targetType == SpellVisualEventRow::TARGET_CASTER;
            uint32_t& found = aura ? s_chains.aura : channel ? s_chains.channel : s_chains.cast;

            if (row.visualId != visual->id || (!aura && !channel && !cast) || found) {
                continue;
            }

            const NewerChains::Asked asked = ChainOf(*visual, row);
            const std::vector<const SpellChainRow*> chains = CLightning::ChainsOf(asked.chainId);

            if (chains.empty() || asked.lasts == cast) {
                continue;
            }

            found = static_cast<uint32_t>(spell.m_ID);

            for (const SpellChainRow* chain : chains) {
                s_chains.castMs = cast ? std::max(s_chains.castMs, chain->delay + chain->duration + 3 * static_cast<uint32_t>(chain->delayBetween)) : s_chains.castMs;
            }
        }
    }

    Trace("spells with a chain: under an aura %u, in a channel %u, at a cast %u for %u ms", s_chains.aura, s_chains.channel, s_chains.cast, s_chains.castMs);

    if (g_table<SpellChainRow>.NewerRows().empty() || g_table<BeamEffectRow>.NewerRows().empty()) {
        Trace("the data has no newer chains or no beams");
    } else {
        Check(s_chains.aura && s_chains.channel && s_chains.cast, "the data has a spell for each");
    }
}

std::vector<NewerChains::Held::Line> LinesOn(const Thing& thing) {
    std::vector<NewerChains::Held::Line> lines;
    const CGObject_C* object = Object(thing.guid);

    for (const CEffect* effect = object ? object->m_effectList : nullptr; effect; effect = effect->m_next) {
        if (effect->m_newerChains) {
            const std::span<const NewerChains::Held::Line> held = effect->m_newerChains->Lines();
            lines.insert(lines.end(), held.begin(), held.end());
        }
    }

    return lines;
}

/// Whether a line of the list is drawn between the two, each end within a few yards of who it is on.
bool Ties(const std::vector<NewerChains::Held::Line>& lines, const Thing& from, const Thing& to) {
    const auto isBy = [](const Thing& thing, const C3Vector& point) {
        const CGObject_C* object = Object(thing.guid);
        return object && C3Vector::Distance(object->GetPosition(), point) < 5.0f;
    };
    return std::any_of(lines.begin(), lines.end(), [&](const NewerChains::Held::Line& line) { return line.drawn && line.from.m_guid == from.guid && line.to.m_guid == to.guid && isBy(from, line.start) && isBy(to, line.end); });
}

} // namespace

static void StepsChains(Script& script) {
    script.After(1000, "B has an aura that ties it to A and to C", [] {
        FindChains();
        Check(CLightning::ChainsOf(0xFFFFFFF0).empty() && !NewerChains::OfBeam(NewerVisuals::Moment(), 0xFFFFFFF0, false).chainId, "a chain and a beam the tables lack are none");
        SendAuras(s_cases.b.guid, { { 0, s_chains.aura, BUFF, 80, 1, s_cases.a.guid, 60000 }, { 1, s_chains.aura, BUFF, 80, 1, s_cases.c.guid, 60000 } }, false);
    });
    script.After(500, "the one of A ends", [] {
        const std::vector<NewerChains::Held::Line> lines = LinesOn(s_cases.b);
        Check(!s_chains.aura || (lines.size() == 2 && Ties(lines, s_cases.a, s_cases.b) && Ties(lines, s_cases.c, s_cases.b)), "a chain comes to B from A and one from C (%zu)", lines.size());
        SendAuras(s_cases.b.guid, { { 0, 0, 0, 0, 0, 0, 0 } }, false);
    });
    script.After(300, "C goes out of sight", [] {
        const std::vector<NewerChains::Held::Line> lines = LinesOn(s_cases.b);
        Check(!s_chains.aura || (lines.size() == 1 && Ties(lines, s_cases.c, s_cases.b)), "only the one from C is left (%zu)", lines.size());
        Update().OutOfRange({ s_cases.c.guid }).Send();
    });
    script.After(300, "C comes back", [] {
        const std::vector<NewerChains::Held::Line> lines = LinesOn(s_cases.b);
        Check(!s_chains.aura || (lines.size() == 1 && !lines[0].drawn), "the chain of who is gone is not drawn");
        Update().Create(s_cases.c).Send();
    });
    script.When("C is there", [] { return HasObject(s_cases.c.guid); }, 20000);
    script.After(500, "the aura of C ends", [] {
        Check(!s_chains.aura || Ties(LinesOn(s_cases.b), s_cases.c, s_cases.b), "it is drawn again");
        SendAuras(s_cases.b.guid, { { 1, 0, 0, 0, 0, 0, 0 } }, false);
    });

    script.After(300, "A channels a chain on B", [] {
        Check(LinesOn(s_cases.b).empty(), "nothing ties B any more");
        Channels(s_cases.a, s_chains.channel, s_chains.channel ? s_cases.b.guid : 0);
    });
    script.After(500, "B goes out of sight", [] {
        Check(!s_chains.channel || Ties(LinesOn(s_cases.a), s_cases.a, s_cases.b), "the chain goes from A to B");
        Update().OutOfRange({ s_cases.b.guid }).Send();
    });
    script.After(300, "the channel ends", [] {
        const std::vector<NewerChains::Held::Line> lines = LinesOn(s_cases.a);
        Check(std::none_of(lines.begin(), lines.end(), [](const NewerChains::Held::Line& line) { return line.drawn; }), "no chain is drawn to who is gone");
        Channels(s_cases.a, 0, 0);
        Update().Create(s_cases.b).Send();
    });
    script.When("B is there", [] { return HasObject(s_cases.b.guid); }, 20000);

    script.After(500, "A hits B, C and D with a chain", [] {
        Check(LinesOn(s_cases.a).empty(), "the chain ended with the channel");
        SendGoAt(s_cases.a.guid, ++s_cases.casts, s_chains.cast, { s_cases.b.guid, s_cases.c.guid, s_cases.d.guid }, {}, nullptr, ClockNow());
    });
    script.After(20, "at once", [] {
        const std::vector<NewerChains::Held::Line> lines = LinesOn(s_cases.a);
        const bool each = !lines.empty() && std::all_of(lines.begin(), lines.end(), [](const NewerChains::Held::Line& line) { return line.fromSource; });
        Check(!s_chains.cast || (lines.size() >= 3 && Ties(lines, s_cases.a, s_cases.b) && Ties(lines, each ? s_cases.a : s_cases.b, s_cases.c) && Ties(lines, each ? s_cases.a : s_cases.c, s_cases.d)), "%zu chains, %s", lines.size(), each ? "each from A" : "from one to the next");
    });
    script.When("the chains had their time", [] { return LinesOn(s_cases.a).empty(); }, 15000);

    // An effect that is a chain has no model to mark.
    script.After(300, "a chain of each kind, of a spell that marks its models", [] {
        for (const SpellRec& spell : g_table<SpellRec>.Rows()) {
            s_chains.onGround = !s_chains.onGround && (spell.m_attributesExE & SPELL_ATTR5::SPELL_ATTR5_ALWAYS_SHOW_GROUND_TEXTURE) ? static_cast<uint32_t>(spell.m_ID) : s_chains.onGround;
        }

        const WOWGUID a = { s_cases.a.guid };
        CEffect* effect = new (SMemAlloc(sizeof(CEffect), __FILE__, __LINE__, 0)) CEffect();
        effect->AddLightning(static_cast<int32_t>(FrameTime::s_curTimeMs + 400), s_chains.onGround, nullptr, &a, CEffect::EFFECT_FLAGS::EFFECT_NONE);
        effect->Release();

        NewerVisuals::Moment moment;
        moment.visual = NewerVisuals::Of(g_table<SpellRec>.Find(static_cast<int32_t>(s_chains.cast)));
        moment.spellId = s_chains.onGround;
        moment.event = Event::EVENT_CAST;
        moment.caster = a;
        moment.target = { s_cases.b.guid };
        NewerVisuals::Start(moment);
    });
    script.After(100, "both are there", [] {
        uint32_t stock = 0;

        for (const CEffect* effect = Object(s_cases.a.guid)->m_effectList; effect; effect = effect->m_next) {
            stock += effect->m_spellId == s_chains.onGround && !effect->m_model && !effect->m_newerEvent && (effect->m_flags & CEffect::EFFECT_FLAGS::EFFECT_POST_INITIALIZED);
        }

        Check(s_chains.onGround && stock == 1, "the 3.3.5 one of spell %u is begun (%u)", s_chains.onGround, stock);
        Check(!s_chains.cast || !LinesOn(s_cases.a).empty(), "the newer one too");
    });
    script.When("they had their time", [] { return LinesOn(s_cases.a).empty(); }, 15000);
}

static CRibbonEmitter* MakeRibbon(float edgesPerSecond, float life, bool hasMovingTint) {
    CRibbonEmitter* const ribbon = new CRibbonEmitter();
    CImVector white;
    white.Set(1.0f, 1.0f, 1.0f, 1.0f);
    CAaRect cell;
    cell.minX = cell.minY = 0.0f;
    cell.maxX = cell.maxY = 1.0f;
    ribbon->SetNewer(true, hasMovingTint);
    ribbon->Initialize(edgesPerSecond, life, white, {}, {}, {}, cell, 1, 1);
    return ribbon;
}

/// The trail of a newer ribbon that is never drawn: the colours its edges are born with, and how many there are.
static void CheckRibbonEmitter() {
    std::vector<CRibbonEmitter::Edge> edges;
    CRibbonEmitter* const ribbon = MakeRibbon(10.0f, 1.0f, true);
    // Its model is half faded, which is not to be seen in the edges.
    const auto move = [&](float x, float red, float alpha, float seconds) {
        ribbon->SetColor(red, 1.0f, 1.0f);
        ribbon->SetAlpha(alpha, 0.5f);
        ribbon->SetPos(C44Matrix(), C3Vector(x, 0.0f, 0.0f), nullptr);
        ribbon->Update(seconds, 0);
        ribbon->GetEdges(edges);
    };

    // The alpha goes as the place does and the red the other way: an edge born between two updates has those of its own moment.
    move(0.0f, 1.0f, 0.0f, 0.1f);
    move(1.0f, 0.0f, 1.0f, 0.25f);
    bool between = false;
    const auto isBorn = [&](const CRibbonEmitter::Edge& edge) {
        between = between || (edge.tint.alpha > 0.1f && edge.tint.alpha < 0.9f);
        return std::fabs(edge.tint.alpha - edge.below.x) < 1.0e-4f && std::fabs(edge.tint.colour.x - (1.0f - edge.below.x)) < 1.0e-4f && edge.tint.colour.y == 1.0f;
    };
    bool isKept = std::all_of(edges.begin(), edges.end(), isBorn);
    Check(edges.size() == 4 && isKept && between, "the %zu edges of a ribbon have the colours of the moments they were born in", edges.size());

    // What comes later changes no edge that is there.
    const std::vector<CRibbonEmitter::Edge> before = edges;
    move(1.0f, 0.5f, 0.25f, 0.2f);
    isKept = edges.size() > before.size() - 1;

    for (size_t i = 1; isKept && i < before.size(); i++) {
        const CRibbonEmitter::Edge& now = edges[edges.size() - i];
        const CRibbonEmitter::Edge& then = before[before.size() - i];
        isKept = now.tint.alpha == then.tint.alpha && now.tint.colour.x == then.tint.colour.x && now.age > then.age;
    }

    Check(isKept && edges.front().tint.alpha == 0.25f && ribbon->GetLeastAlpha() == 0.0f, "and keep them as they age, %zu edges now", edges.size());

    // A colour of a file that is no number.
    const float none = std::numeric_limits<float>::quiet_NaN();
    move(2.0f, none, none, 0.2f);
    move(3.0f, none, 1.0f, 0.2f);
    Check(std::ranges::all_of(edges, [](const CRibbonEmitter::Edge& edge) { return edge.tint.alpha >= 0.0f && edge.tint.alpha <= 1.0f && edge.tint.colour.x >= 0.0f && edge.tint.colour.x <= 1.0f; }), "a colour that is no number is 0 in the %zu edges", edges.size());
    ribbon->DecRef();

    // One edge a second and a life of 0.6 seconds: enough for a curve, and for the keys of a colour that moves.
    for (const bool moves : { false, true }) {
        CRibbonEmitter* const slow = MakeRibbon(1.0f, 0.6f, moves);

        for (uint32_t i = 0; i < 100; i++) {
            slow->SetPos(C44Matrix(), C3Vector(0.1f * static_cast<float>(i), 0.0f, 0.0f), nullptr);
            slow->Update(0.01f, 0);
        }

        slow->GetEdges(edges);
        Check(moves ? edges.size() >= 19 && edges.size() <= 21 : edges.size() >= 9 && edges.size() <= 11, "a ribbon whose colour %s has %zu edges", moves ? "moves" : "stands still", edges.size());
        slow->DecRef();
    }
}

// ---- The models of the kits: how much of them is seen, their size, the spells channelled by the rows of a cast.

namespace {

/// A row of a kit that lasts, found in the data, and the effect it makes.
struct Shown {
    NewerVisuals::Moment moment;
    const SpellVisualEventRow* event = nullptr;
    const SpellVisualKitModelAttachRow* attach = nullptr;
    const SpellVisualEffectNameRow* name = nullptr;
    uint64_t holder = 0;
};

Shown s_shown;
uint32_t s_castChannel = 0;

using Wanted = bool (*)(const SpellVisualEventRow&, const SpellVisualKitModelAttachRow&, const SpellVisualEffectNameRow&);

/// The effect of that row, null when it is not there.
CEffect* TheShown() {
    CGObject_C* object = s_shown.attach ? Object(s_shown.holder) : nullptr;

    for (CEffect* effect = object ? object->m_effectList : nullptr; effect; effect = effect->m_next) {
        if (effect->m_newerAttach == s_shown.attach && !(effect->m_flags & CEffect::EFFECT_FLAGS::EFFECT_DESTROY_PENDING)) {
            return effect;
        }
    }

    return nullptr;
}

/// The model plays the segment of its kit that lasts as long as the effect, which is not its first.
bool HoldsSegment() {
    const CEffect* effect = TheShown();
    const AnimKitSegmentRow* segment = effect && effect->m_newerAnimation.runs ? effect->m_newerAnimation.segment : nullptr;
    return segment && segment->orderIndex > 0 && segment->endCondition == AnimKitSegmentRow::END_WITH_KIT;
}

void EndShown() {
    if (s_shown.event) {
        s_shown.moment.event = s_shown.event->endEvent;
        NewerVisuals::End(s_shown.moment);
    }
}

/// Starts the first kit of a spell that holds on a person such a model, and ends when its moment does.
bool ShowFirst(Wanted wanted) {
    uint32_t spells = 0;
    s_shown = Shown();

    for (const auto& [visualId, spell] : SpellsOfVisuals(&spells)) {
        for (const SpellVisualEventRow& row : g_table<SpellVisualEventRow>.Rows()) {
            const bool aura = row.startEvent == Event::EVENT_AURA_START && row.endEvent == Event::EVENT_AURA_END;
            const bool cast = row.startEvent == Event::EVENT_PRECAST_START && row.endEvent == Event::EVENT_PRECAST_END;

            if (row.visualId != visualId || row.startMinOffsetMs > 0 || !(aura ? row.targetType == SpellVisualEventRow::TARGET_TARGET : cast && row.targetType == SpellVisualEventRow::TARGET_CASTER)) {
                continue;
            }

            for (const SpellVisualKitEffectRow& effect : g_table<SpellVisualKitEffectRow>.Rows()) {
                const bool model = effect.kitId == static_cast<uint32_t>(row.kitId) && effect.effectType == SpellVisualKitEffectRow::TYPE_MODEL_ATTACH;
                const SpellVisualKitModelAttachRow* attach = model ? g_table<SpellVisualKitModelAttachRow>.Find(effect.effect) : nullptr;
                const SpellVisualEffectNameRow* name = attach ? g_table<SpellVisualEffectNameRow>.Find(attach->effectNameId) : nullptr;

                if (!name || attach->startDelay > 0.0f || !wanted(row, *attach, *name)) {
                    continue;
                }

                s_shown.moment.visual = NewerVisuals::Find(static_cast<int32_t>(visualId));
                s_shown.moment.spellId = spell;
                s_shown.moment.event = row.startEvent;
                s_shown.moment.caster = WOWGUID{ s_cases.a.guid };
                s_shown.moment.target = WOWGUID{ s_cases.b.guid };
                s_shown.event = &row;
                s_shown.attach = attach;
                s_shown.name = name;
                s_shown.holder = aura ? s_cases.b.guid : s_cases.a.guid;
                NewerVisuals::Start(s_shown.moment);

                // A file the data lacks, or an attachment the body lacks.
                if (!TheShown()) {
                    EndShown();
                    s_shown = Shown();
                    continue;
                }

                Trace("spell %u, visual %u, model row %u", spell, visualId, attach->id);
                return true;
            }
        }
    }

    return false;
}

/// A channelled spell whose visual has rows for a cast and none for a channel.
uint32_t FindCastChannel() {
    for (const SpellRec& spell : g_table<SpellRec>.Rows()) {
        if (!(spell.m_attributesEx & (SPELL_ATTR1::SPELL_ATTR1_IS_CHANNELLED | SPELL_ATTR1::SPELL_ATTR1_IS_SELF_CHANNELLED))) {
            continue;
        }

        const SpellVisualRow* visual = NewerVisuals::Of(&spell);

        if (visual && !HasEvent(*visual, Event::EVENT_CHANNEL_START) && Holds(*visual, Event::EVENT_PRECAST_START, Event::EVENT_PRECAST_END, SpellVisualEventRow::TARGET_CASTER)) {
            return static_cast<uint32_t>(spell.m_ID);
        }
    }

    return 0;
}

} // namespace

static void StepsModels(Script& script) {
    script.After(1000, "a model of which a part is seen, on a unit of which a half is seen", [] {
        const bool found = ShowFirst([](const SpellVisualEventRow&, const SpellVisualKitModelAttachRow& attach, const SpellVisualEffectNameRow& name) {
            return name.alpha > 0.0f && name.alpha < 1.0f && attach.attachmentId >= 0 && attach.attachmentId != 255 && name.type == SpellVisualEffectNameRow::TYPE_FILE;
        });
        Check(found, "the data has such a model");
    });
    script.When("it is there", [] { return TheShown() && TheShown()->m_model && TheShown()->m_model->m_attachParent; }, 5000);
    script.After(300, "how much of it is seen", [] {
        if (const CEffect* effect = TheShown()) {
            const CM2Model& on = *effect->m_model->m_attachParent;
            Check(std::fabs(effect->m_model->m_alpha - s_shown.name->alpha * on.m_alpha) < 0.01f && std::fabs(effect->m_model->m_effectiveAlpha - s_shown.name->alpha * on.m_effectiveAlpha) < 0.01f,
                "%.2f of the model and %.2f of its particles are seen, %.2f by its row, on a unit of %.2f", effect->m_model->m_alpha, effect->m_model->m_effectiveAlpha, s_shown.name->alpha, on.m_alpha);
        } else {
            Check(false, "the model is still there");
        }

        EndShown();
    });
    script.After(3000, "a model its kit makes smaller than the bounds of its own size", [] {
        const bool found = ShowFirst([](const SpellVisualEventRow&, const SpellVisualKitModelAttachRow& attach, const SpellVisualEffectNameRow& name) {
            return name.scale == 1.0f && attach.scale > 0.0f && attach.scale < name.minAllowedScale && name.maxAllowedScale > 1.0f && attach.attachmentId >= 0 && attach.attachmentId != 255 && name.type == SpellVisualEffectNameRow::TYPE_FILE;
        });
        Check(found, "the data has such a model");
    });
    script.When("it is there", [] { return TheShown() && TheShown()->m_model && TheShown()->m_model->m_attachParent; }, 5000);
    script.After(300, "its size", [] {
        if (const CEffect* effect = TheShown()) {
            Check(std::fabs(effect->NewerScale(1.0f, 1.0f) - effect->m_newerDrawn.scale) < 0.001f && std::fabs(effect->m_newerDrawn.scale - s_shown.attach->scale) <= std::fabs(s_shown.attach->scaleVariation) + 0.001f, "its size is the one its kit gives, %.2f of %.2f", effect->NewerScale(1.0f, 1.0f), s_shown.attach->scale);
            Check(std::fabs(effect->NewerScale(10.0f, 1.0f) - effect->m_newerDrawn.scale * s_shown.name->maxAllowedScale) < 0.001f, "on a body ten times as large the bounds hold it before: %.2f", effect->NewerScale(10.0f, 1.0f));
        } else {
            Check(false, "the model is still there");
        }

        EndShown();
    });
    script.After(3000, "a model its kit of animations plays at a speed of its own", [] {
        const bool found = ShowFirst([](const SpellVisualEventRow&, const SpellVisualKitModelAttachRow& attach, const SpellVisualEffectNameRow& name) {
            const AnimKits::Segments segments = AnimKits::Of(attach.animKitId);
            return !segments.empty() && name.type == SpellVisualEffectNameRow::TYPE_FILE && segments[0]->speed > 1.0f && !segments[0]->startConditionDelay && segments[0]->endCondition == AnimKitSegmentRow::END_WITH_ANIMATION;
        });
        Check(found, "the data has such a model");
    });
    script.When("it is there", [] { return TheShown() && TheShown()->m_model && TheShown()->m_model->IsLoaded(0, 0); }, 5000, [] {
        const CEffect& effect = *TheShown();
        const float speed = AnimKits::Of(s_shown.attach->animKitId)[0]->speed;
        Check(effect.m_newerAnimation.runs && std::fabs(effect.m_model->GetBoneSequenceSpeed(M2_KEY_BONE_NONE) - speed) < 0.001f, "it plays at %.2f, %.2f by its kit", effect.m_model->GetBoneSequenceSpeed(M2_KEY_BONE_NONE), speed);
        EndShown();
    });
    script.After(3000, "a model whose row holds one animation and no other", [] {
        const bool found = ShowFirst([](const SpellVisualEventRow&, const SpellVisualKitModelAttachRow& attach, const SpellVisualEffectNameRow& name) {
            return attach.startAnimId < 0 && attach.animId > 0 && !attach.animKitId && name.type == SpellVisualEffectNameRow::TYPE_FILE;
        });
        Check(found, "the data has such a model");
    });
    script.When("it is there", [] { return TheShown() && TheShown()->m_model && TheShown()->m_model->IsLoaded(0, 0); }, 5000, [] {
        const uint32_t plays = TheShown()->m_model->GetBoneSequenceId(M2_KEY_BONE_NONE);
        Check(plays == static_cast<uint32_t>(s_shown.attach->animId), "it plays %u at once, %d by its row", plays, s_shown.attach->animId);
        EndShown();
    });
    script.After(3000, "a model whose kit of animations has an end of its own", [] {
        const bool found = ShowFirst([](const SpellVisualEventRow&, const SpellVisualKitModelAttachRow& attach, const SpellVisualEffectNameRow& name) {
            const AnimKits::Segments segments = AnimKits::Of(attach.animKitId);
            return name.type == SpellVisualEffectNameRow::TYPE_FILE && !segments.empty() && segments[0]->endCondition == AnimKitSegmentRow::END_WITH_ANIMATION
                && std::any_of(segments.begin(), segments.end(), [&](const AnimKitSegmentRow* row) { return row != segments[0] && row->endCondition == AnimKitSegmentRow::END_WITH_KIT && AnimKits::After(*row, segments); });
        });
        Check(found, "the data has such a model");
    });
    script.When("it is there", [] { return TheShown() && TheShown()->m_model && TheShown()->m_model->IsLoaded(0, 0); }, 5000);
    script.When("it holds the segment after its first", HoldsSegment, 8000, [] {
        Check(HoldsSegment(), "it goes from one segment to the next");
        NewerVisuals::Start(s_shown.moment);
        Check(TheShown() && TheShown()->m_model->IsLoaded(0, 0) && !HoldsSegment(), "shown again its file is in memory, and it begins with its first segment");
    });
    script.When("it holds the segment after its first again", HoldsSegment, 8000);
    script.After(3000, "it lasts, and ends", [] {
        Check(HoldsSegment() && !TheShown()->m_newerAnimation.ends, "from memory too it goes from one segment to the next, and its end does not play before");
        EndShown();
        Check(TheShown() && TheShown()->m_newerAnimation.ends, "its end plays");
    });
    script.When("the model goes after it", [] { return !TheShown(); }, 8000);
    script.After(500, "a model a positioner puts between two parts of the body", [] {
        const bool found = ShowFirst([](const SpellVisualEventRow&, const SpellVisualKitModelAttachRow& attach, const SpellVisualEffectNameRow& name) {
            const Positioners::Place place = Positioners::Of(attach.positionerId);
            return name.type == SpellVisualEffectNameRow::TYPE_FILE && attach.attachmentId < 0 && place.to >= 0 && place.share > 0.0f && !place.still && std::ranges::none_of(attach.offset, [](float way) { return way != 0.0f; }) && std::ranges::none_of(attach.offsetVariation, [](float way) { return way != 0.0f; });
        });
        Check(found, "the data has such a model");
    });
    script.When("it is there", [] { return TheShown() && TheShown()->m_model && TheShown()->m_model->m_attachParent; }, 5000);
    script.After(300, "where it is", [] {
        if (CEffect* effect = TheShown()) {
            CM2Model& body = *effect->m_model->m_attachParent;
            const C3Vector from = body.GetAttachmentPosition(effect->m_newerPlace.from);
            const C3Vector to = body.GetAttachmentPosition(effect->m_newerPlace.to);
            const C44Matrix stands = effect->m_model->GetAnimatedWorldTransform();
            const C3Vector way = C3Vector(stands.d0, stands.d1, stands.d2) - (from + (to - from) * effect->m_newerPlace.share);
            Check(way.Mag() < 0.05f, "it stands %.3f from its place between %d and %d", way.Mag(), effect->m_newerPlace.from, effect->m_newerPlace.to);
        } else {
            Check(false, "the model is still there");
        }

        EndShown();
    });
    script.After(3000, "a model that is an item", [] {
        const bool found = ShowFirst([](const SpellVisualEventRow&, const SpellVisualKitModelAttachRow&, const SpellVisualEffectNameRow& name) { return name.type == SpellVisualEffectNameRow::TYPE_ITEM; });
        const std::shared_ptr<const ItemLook> look = found ? ItemLooks::OfItem(s_shown.name->genericId) : nullptr;
        Check(look && !look->models.empty() && !look->models[0].textures.empty(), "the data has such a model, with its textures");
    });
    script.When("it is there", [] { return TheShown() && TheShown()->m_model && TheShown()->m_model->IsLoaded(0, 0); }, 5000, [] { EndShown(); });
    script.After(1000, "a model that is a creature", [] {
        const bool found = ShowFirst([](const SpellVisualEventRow&, const SpellVisualKitModelAttachRow&, const SpellVisualEffectNameRow& name) { return name.type == SpellVisualEffectNameRow::TYPE_DISPLAY; });
        Check(found, "the data has such a model");
    });
    script.When("it is there", [] { return TheShown() && TheShown()->m_model && TheShown()->m_model->IsLoaded(0, 0); }, 5000, [] {
        const CreatureLook look = CreatureLooks::Find(static_cast<int32_t>(s_shown.name->genericId));
        Check(look && std::fabs(TheShown()->m_newerSize - look.display->modelScale * look.model->modelScale) < 0.001f, "it has the size of its look, %.2f", TheShown()->m_newerSize);
        EndShown();
    });
    script.After(3000, "A channels a spell whose visual has the rows of a cast alone", [] {
        s_castChannel = FindCastChannel();
        Check(s_castChannel != 0, "the data has such a spell");
        SetChannelFields(s_cases.a, s_castChannel, s_cases.b.guid);
        SendChannelStart(s_cases.a.guid, s_castChannel, 20000);
    });
    script.After(1000, "it shows, and ends", [] {
        Check(Lasting(s_cases.a.guid) > 0, "the channel holds on A what the cast would (%u)", Lasting(s_cases.a.guid));
        SendChannelUpdate(s_cases.a.guid, 0);
        SetChannelFields(s_cases.a, 0, 0);
    });
    script.After(400, "after the channel", [] { Clean("a channel by the rows of a cast ended"); });
}

// ---- The shakes of the camera, and what a kit leaves to chance.

namespace {

struct Shaken {
    const CameraEffectEntryRow* part = nullptr; ///< of an effect made of shakes alone, for every camera, the largest
    float reach = 0.0f;                         ///< what all the parts of its effect add up to at most, in yards
    float seconds = 0.0f;                       ///< until the last of them is over
    uint32_t spell = 0;                         ///< a spell that asks for shakes when it is cast or hits
    uint32_t counted = 0;
    C3Vector rest;
    float farthest = 0.0f;
    uint32_t start = 0;
    uint32_t chanceSpell = 0; ///< a spell with a kit that waits a time drawn, and a model placed by chance
    const SpellVisualKitRow* waits = nullptr;
    const SpellVisualEventRow* waitsAt = nullptr;
    uint32_t leap = 0;   ///< a spell that moves the camera of its caster alone when it is cast
    uint32_t strike = 0; ///< one that turns it when it hits
    const CameraEffectEntryRow* blast = nullptr; ///< the turn about a drawn axis of an effect of a kit, for every camera
    C3Vector restAxes[2];
    float turned = 0.0f; ///< the farthest an axis of the camera went, in radians
};

Shaken s_shaken;

CGCamera* TheCamera() {
    return CGWorldFrame::GetActive() ? CGWorldFrame::GetActiveCamera() : nullptr;
}

/// A sine along one axis, felt less from afar, that ends: what a shake is.
bool Shakes(const CameraEffectEntryRow& part) {
    return part.type == CameraEffectEntryRow::TYPE_MOVE && part.movement == CameraEffectEntryRow::MOVEMENT_SINE && part.attenuation == CameraEffectEntryRow::ATTENUATION_LINEAR && !part.flags && part.direction >= CameraEffectEntryRow::DIRECTION_FORWARD
        && part.direction <= CameraEffectEntryRow::DIRECTION_UP && part.duration > 0.0f;
}

/// A spell with an effect for the camera of its caster alone at this moment, with a part of this type and all of them played.
uint32_t FindOfCaster(uint32_t start, int32_t type) {
    for (const SpellRec& spell : g_table<SpellRec>.Rows()) {
        const SpellVisualRow* visual = NewerVisuals::Of(&spell);

        if (!visual || spell.m_speed > 0.0f) {
            continue;
        }

        for (const SpellVisualEventRow& row : g_table<SpellVisualEventRow>.Rows()) {
            if (row.visualId != visual->id || row.startEvent != start) {
                continue;
            }

            for (const SpellVisualKitEffectRow& kitEffect : g_table<SpellVisualKitEffectRow>.Rows()) {
                const CameraEffectRow* effect = kitEffect.kitId == static_cast<uint32_t>(row.kitId) && kitEffect.effectType == SpellVisualKitEffectRow::TYPE_CAMERA ? g_table<CameraEffectRow>.Find(kitEffect.effect) : nullptr;

                if (!effect || !(effect->flags & CameraEffectRow::FLAG_CASTER_ONLY)) {
                    continue;
                }

                bool all = true;
                bool has = false;

                for (const CameraEffectEntryRow& part : g_table<CameraEffectEntryRow>.Rows()) {
                    if (part.effectId == effect->id) {
                        all = all && CameraMotions::Plays(part);
                        has = has || part.type == type;
                    }
                }

                if (all && has) {
                    return static_cast<uint32_t>(spell.m_ID);
                }
            }
        }
    }

    return 0;
}

void FindShaken() {
    s_shaken = Shaken();
    s_shaken.leap = FindOfCaster(Event::EVENT_CAST, CameraEffectEntryRow::TYPE_MOVE);
    s_shaken.strike = FindOfCaster(Event::EVENT_IMPACT, CameraEffectEntryRow::TYPE_TURN);
    for (const CameraEffectEntryRow& part : g_table<CameraEffectEntryRow>.Rows()) {
        const bool drawn = part.type == CameraEffectEntryRow::TYPE_TURN && part.direction == CameraEffectEntryRow::DIRECTION_DRAWN && CameraMotions::Plays(part);

        if (drawn && std::ranges::any_of(g_table<SpellVisualKitEffectRow>.Rows(), [&](const SpellVisualKitEffectRow& effect) { return effect.effectType == SpellVisualKitEffectRow::TYPE_CAMERA && effect.effect == part.effectId; })) {
            s_shaken.blast = &part;
            break;
        }
    }

    Trace("a spell that moves the camera of its caster %u, one that turns it %u, a blast %u", s_shaken.leap, s_shaken.strike, s_shaken.blast ? s_shaken.blast->effectId : 0);
    Check(s_shaken.leap && s_shaken.strike && s_shaken.blast, "the data has the three");

    for (const CameraEffectEntryRow& part : g_table<CameraEffectEntryRow>.Rows()) {
        const CameraEffectRow* effect = g_table<CameraEffectRow>.Find(part.effectId);
        float reach = 0.0f;
        float seconds = 0.0f;
        bool all = effect && !(effect->flags & CameraEffectRow::FLAG_CASTER_ONLY);

        for (const CameraEffectEntryRow& other : g_table<CameraEffectEntryRow>.Rows()) {
            if (other.effectId == part.effectId) {
                all = all && Shakes(other);
                reach += other.amplitude;
                seconds = std::max(seconds, other.delay + other.duration);
            }
        }

        if (all && seconds < 3.0f && (!s_shaken.part || part.amplitude > s_shaken.part->amplitude)) {
            s_shaken.part = &part;
            s_shaken.reach = reach;
            s_shaken.seconds = seconds;
        }
    }

    for (const SpellRec& spell : g_table<SpellRec>.Rows()) {
        if (s_shaken.spell && s_shaken.waits) {
            break;
        }

        const SpellVisualRow* visual = NewerVisuals::Of(&spell);

        if (!visual) {
            continue;
        }

        for (const SpellVisualEventRow& row : g_table<SpellVisualEventRow>.Rows()) {
            if (row.visualId != visual->id) {
                continue;
            }

            for (const SpellVisualKitEffectRow& effect : g_table<SpellVisualKitEffectRow>.Rows()) {
                if (effect.kitId == static_cast<uint32_t>(row.kitId) && effect.effectType == SpellVisualKitEffectRow::TYPE_CAMERA && row.startEvent == Event::EVENT_CAST && !s_shaken.spell
                    && std::ranges::any_of(g_table<CameraEffectEntryRow>.Rows(), [&](const CameraEffectEntryRow& part) { return part.effectId == effect.effect && Shakes(part); })) {
                    s_shaken.spell = static_cast<uint32_t>(spell.m_ID);
                }
            }

            const SpellVisualKitRow* kit = g_table<SpellVisualKitRow>.Find(static_cast<uint32_t>(row.kitId));

            if (kit && kit->delayMax > kit->delayMin && !s_shaken.waits) {
                s_shaken.waits = kit;
                s_shaken.waitsAt = &row;
                s_shaken.chanceSpell = static_cast<uint32_t>(spell.m_ID);
            }
        }
    }

    Trace("a shake of %.3f yards at most for %.2f s, a spell that shakes %u, a spell with a kit that waits %u", s_shaken.reach, s_shaken.seconds, s_shaken.spell, s_shaken.chanceSpell);
    Check(s_shaken.part && s_shaken.spell && s_shaken.waits, "the data has a shake, a spell with one, a kit that waits a time drawn");
}

void Measure() {
    s_shaken.rest = TheCamera()->m_position;
    s_shaken.restAxes[0] = TheCamera()->Forward();
    s_shaken.restAxes[1] = TheCamera()->Right();
    s_shaken.farthest = 0.0f;
    s_shaken.turned = 0.0f;
    s_shaken.start = OsGetAsyncTimeMs();
}

/// Plays the shake this far to the side of the camera, and starts to measure.
void Shake(float distance) {
    Measure();
    CameraEffects::Play(s_shaken.part->effectId, C3Vector(s_shaken.rest.x + distance, s_shaken.rest.y, s_shaken.rest.z), WOWGUID());
}

/// The spell of this caster hits B, who is near, and the measure starts.
void ShakeBySpell(uint64_t caster, uint32_t spell) {
    Measure();
    s_shaken.counted = NewerVisuals::Counted().shakes;
    SendGoAt(caster, ++s_cases.casts, spell, { s_cases.b.guid }, {}, nullptr, ClockNow());
}

/// Measured each frame; true once no shake is left and a frame was drawn without any.
bool Still() {
    CGCamera* camera = TheCamera();
    const float turned = std::max(C3Vector::Distance(camera->Forward(), s_shaken.restAxes[0]), C3Vector::Distance(camera->Right(), s_shaken.restAxes[1]));
    s_shaken.farthest = std::max(s_shaken.farthest, C3Vector::Distance(camera->m_position, s_shaken.rest));
    s_shaken.turned = std::max(s_shaken.turned, turned);
    return !camera->m_cameraShakeList.Head() && !camera->m_motions.Any() && C3Vector::Distance(camera->m_position, s_shaken.rest) == 0.0f && turned == 0.0f;
}

void SetStrength(const char* value) {
    if (CVar* strength = CVar::Lookup("ShakeStrengthCamera")) {
        strength->Set(value, true, false, false, true);
    }
}

} // namespace

static void StepsCamera(Script& script) {
    script.After(1500, "the camera is at rest", [] {
        FindShaken();
        CameraEffectEntryRow part;
        part.delay = 1.0f;
        part.duration = 2.0f;
        part.radiusMin = 10.0f;
        part.radiusMax = 30.0f;
        const CameraEffects::Now half = CameraEffects::At(part, 1.5f, 20.0f);
        Check(CameraEffects::At(part, 0.9f, 0.0f).waits && CameraEffects::At(part, 3.0f, 0.0f).over && !half.waits && !half.over, "a part waits its delay, and is over after its time");
        Check(half.reach == 0.5f && CameraEffects::At(part, 1.5f, 5.0f).reach == 1.0f && CameraEffects::At(part, 1.5f, 40.0f).reach == 0.0f && half.curve == 1.0f, "it is felt whole near, half way less, not from afar");
        const C3Vector head(PLACE[0], PLACE[1], PLACE[2] + 2.0f);
        const float down = CGCamera::ShakeBeforeWalls(head, C3Vector(0.0f, 0.0f, -50.0f), 0.2f).z;
        Check(down < -1.0f && down > -2.5f, "a shake stops before the ground (%.2f)", down);
        Check(CGCamera::ShakeBeforeWalls(head, C3Vector(0.0f, 0.0f, 0.25f), 0.2f).z == 0.25f, "in the open it is whole");
        const float none = std::numeric_limits<float>::quiet_NaN();
        const C3Vector kept = CGCamera::ShakeBeforeWalls(head, C3Vector(none, 0.0f, 1.0f), 0.2f);
        part.frequency = none;
        Check(!CameraEffects::HasNumbers(part) && kept.Mag() == 0.0f, "what is no number is not played, and moves nothing");
        Check(!CameraEffects::Play(0xFFFFFFFFu, C3Vector(), WOWGUID()).known, "an effect the table does not have is not known");
        Shake(0.0f);
    });
    script.When("the camera is back where it was", Still, 8000, [] {
        const float seconds = (OsGetAsyncTimeMs() - s_shaken.start) * 0.001f;
        Check(s_shaken.farthest > s_shaken.part->amplitude * 0.3f && s_shaken.farthest <= s_shaken.reach * 1.01f, "the camera went %.4f yards off, %.4f at most, and is back exactly", s_shaken.farthest, s_shaken.reach);
        Check(seconds < s_shaken.seconds + 0.5f, "it was back after %.2f s, the shake lasts %.2f s", seconds, s_shaken.seconds);
        Shake(1000.0f);
    });
    script.When("the one from afar is over", Still, 8000, [] {
        Check(s_shaken.farthest == 0.0f, "a shake far away moves nothing (%.4f)", s_shaken.farthest);
        SetStrength("0");
        Shake(0.0f);
    });
    script.When("the one at no strength is over", Still, 8000, [] {
        Check(s_shaken.farthest == 0.0f, "at strength 0 nothing moves (%.4f)", s_shaken.farthest);
        SetStrength("1");
        s_shaken.counted = NewerVisuals::Counted().shakes;
        s_shaken.farthest = 0.0f;
        SendGoAt(s_cases.a.guid, ++s_cases.casts, s_shaken.spell, { s_cases.b.guid }, {}, nullptr, ClockNow());
    });
    script.After(100, "a spell of A shakes", [] {
        Check(NewerVisuals::Counted().shakes > s_shaken.counted && TheCamera()->m_cameraShakeList.Head(), "the spell started %u shakes", NewerVisuals::Counted().shakes - s_shaken.counted);
    });
    script.When("the one of the spell is over", Still, 10000, [] { Trace("the spell moved the camera %.4f yards", s_shaken.farthest); });

    // ---- The shakes for the camera of the caster alone.
    script.After(1000, "the player casts a spell that moves the camera", [] { ShakeBySpell(g_server.player.guid, s_shaken.leap); });
    script.After(20, "it started", [] { Check(NewerVisuals::Counted().shakes > s_shaken.counted && TheCamera()->m_motions.Any(), "it started %u parts", NewerVisuals::Counted().shakes - s_shaken.counted); });
    script.When("the camera is back where it was", Still, 5000, [] {
        Check(s_shaken.farthest > 0.05f && s_shaken.farthest < 2.0f && s_shaken.turned > 0.0005f, "the camera went %.4f yards and %.4f radians off, and is back exactly after %u ms", s_shaken.farthest, s_shaken.turned, OsGetAsyncTimeMs() - s_shaken.start);
    });
    script.After(1000, "the player casts a strike that turns it", [] { ShakeBySpell(g_server.player.guid, s_shaken.strike); });
    script.After(20, "it started", [] { Check(TheCamera()->m_motions.Any(), "it started %u parts", NewerVisuals::Counted().shakes - s_shaken.counted); });
    script.When("the camera is back where it was", Still, 5000, [] {
        Check(s_shaken.turned > 0.0005f && s_shaken.turned < 0.36f, "the camera went %.4f yards and %.4f radians off, and is back exactly after %u ms", s_shaken.farthest, s_shaken.turned, OsGetAsyncTimeMs() - s_shaken.start);
    });
    script.After(1000, "A casts the same strike", [] { ShakeBySpell(s_cases.a.guid, s_shaken.strike); });
    script.After(100, "it hit", [] {
        Check(Still() && s_shaken.farthest == 0.0f && s_shaken.turned == 0.0f && NewerVisuals::Counted().shakes == s_shaken.counted, "the strike of another moves nothing");
        SetStrength("0");
        ShakeBySpell(g_server.player.guid, s_shaken.strike);
    });
    script.When("the strike of the player at no strength is over", Still, 5000, [] {
        Check(NewerVisuals::Counted().shakes > s_shaken.counted && s_shaken.turned == 0.0f && s_shaken.farthest == 0.0f, "at strength 0 it moves nothing");
        SetStrength("1");
    });
    script.After(500, "a blast that turns every camera near about a drawn axis, and moves it", [] {
        Measure();
        const CameraEffects::Played played = CameraEffects::Play(s_shaken.blast->effectId, s_shaken.rest, WOWGUID());
        Check(played.started >= 2 && !played.leftOut, "all its %u parts started", played.started);
    });
    script.When("the camera is back where it was", Still, 5000, [] {
        // The move has the amplitude of the turn, in yards for degrees, and neither goes further than its row says.
        const float most = s_shaken.blast->amplitude;
        Check(s_shaken.farthest > 0.0f && s_shaken.farthest <= most * 1.01f && s_shaken.turned > 0.0f && s_shaken.turned <= most * DEG_TO_RAD * 1.01f, "the camera went %.4f yards and %.5f radians off, and is back exactly after %u ms", s_shaken.farthest, s_shaken.turned,
            OsGetAsyncTimeMs() - s_shaken.start);
    });

    // ---- What a kit leaves to chance.
    script.After(500, "a kit that waits a time drawn", [] {
        uint32_t least = UINT32_MAX;
        uint32_t most = 0;

        for (uint32_t round = 0; round < 200; round++) {
            const uint32_t delay = KitVariation::DrawDelay(*s_shaken.waits);
            least = std::min(least, delay);
            most = std::max(most, delay);
        }

        Check(least >= s_shaken.waits->delayMin && most <= s_shaken.waits->delayMax && least < most, "the kit waits %u to %u ms, of %u to %u", least, most, s_shaken.waits->delayMin, s_shaken.waits->delayMax);

        SpellVisualKitModelAttachRow row;
        row.offset[2] = 2.0f;
        row.offsetVariation[2] = 1.0f;
        row.scale = 1.0f;
        row.scaleVariation = 0.25f;
        row.yaw = 0.5f;
        float low = 9.0f;
        float high = -9.0f;
        bool within = true;

        for (uint32_t round = 0; round < 200; round++) {
            const KitVariation::Placement place = KitVariation::DrawPlacement(row);
            low = std::min(low, place.offset.z);
            high = std::max(high, place.offset.z);
            within = within && place.scale >= 0.75f && place.scale <= 1.25f && place.yaw == 0.5f && place.offset.x == 0.0f;
        }

        Check(within && low >= 1.0f && low < 1.5f && high > 2.5f && high <= 3.0f, "a model is placed on both sides of what its row says, %.2f to %.2f, and what does not vary stays", low, high);
        const uint32_t before = g_rndSeed.rndacc;
        row.offsetVariation[2] = row.scaleVariation = 0.0f;
        KitVariation::DrawPlacement(row);
        Check(g_rndSeed.rndacc == before, "a row that leaves nothing to chance draws nothing");

        s_rules.before = KitsStarted();
        NewerVisuals::Start(MomentOf(&VisualOf(s_shaken.chanceSpell), s_shaken.chanceSpell, s_shaken.waitsAt->startEvent, s_cases.a.guid, s_cases.b.guid));
    });
    script.After(1000, "the kit played", [] {
        Check(KitsStarted() > s_rules.before, "the kit that waited played (%u)", KitsStarted() - s_rules.before);
        NewerVisuals::End(MomentOf(&VisualOf(s_shaken.chanceSpell), s_shaken.chanceSpell, s_shaken.waitsAt->endEvent, s_cases.a.guid, s_cases.b.guid));
    });
}

static void SceneSpellVisualRules(Script& script) {
    CheckRibbonEmitter();
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    StepsEnterWorld(script);
    script.After(500, "four people", [] {
        s_cases = Cases();
        MakeFour();
        Update().Create(s_cases.a).Create(s_cases.b).Create(s_cases.c).Create(s_cases.d).Send();
    });
    script.When("they are there", [] { return HasObject(s_cases.a.guid) && HasObject(s_cases.b.guid) && HasObject(s_cases.c.guid) && HasObject(s_cases.d.guid); }, 20000, [] {
        FindCases();
        FindRules();
        // Ahead of the character, in sight, away from the four.
        const float ahead[2] = { std::cos(PLACE[3]), std::sin(PLACE[3]) };
        s_rules.place[0] = PLACE[0] + ahead[0] * 5.0f;
        s_rules.place[1] = PLACE[1] + ahead[1] * 5.0f;
        s_rules.place[2] = PLACE[2];

        // The runs have the sound off, and a sound that does not start leaves no effect. The output is none either way.
        if (CVar* sound = CVar::Lookup("Sound_EnableAllSound")) {
            sound->Set("1", true, false, false, true);
        }
    });

    // ---- The animation of a cast begins with the cast.
    script.After(1500, "A starts a cast of 5 s with an animation", [] {
        SendSpellStart(s_cases.a.guid, ++s_cases.casts, s_rules.cast, 5000, s_cases.b.guid);
    });
    script.After(200, "200 ms later", [] {
        Check(Torso(s_cases.a.guid) == s_rules.castAnim, "A plays animation %u of its cast (%u)", s_rules.castAnim, Torso(s_cases.a.guid));
        SendSpellFailure(s_cases.a.guid, s_cases.casts, s_rules.cast, static_cast<uint8_t>(SpellCastResult::SPELL_FAILED_INTERRUPTED));
    });

    // ---- On whom an impact shows, and how often.
    script.After(1500, "a spell without speed of A hits three others", [] {
        s_rules.before = KitsStarted();
        SendGoAt(s_cases.a.guid, ++s_cases.casts, s_rules.impact, { s_cases.b.guid, s_cases.c.guid, s_cases.d.guid }, {}, nullptr, ClockNow());
    });
    script.After(60, "after the hits", [] {
        const uint32_t cast = RowsOf(VisualOf(s_rules.impact), Event::EVENT_CAST, 0);
        Check(Held(s_cases.a.guid, Event::EVENT_IMPACT, 0) == 0, "no impact shows on A, who hit the others (%u)", Held(s_cases.a.guid, Event::EVENT_IMPACT, 0));
        Check(Held(s_cases.b.guid, Event::EVENT_IMPACT, SpellVisualEventRow::TARGET_TARGET) > 0 && Held(s_cases.c.guid, Event::EVENT_IMPACT, SpellVisualEventRow::TARGET_TARGET) > 0, "the impact shows on B and on C");
        Check(KitsStarted() - s_rules.before == cast + 3, "%u kits of the cast and one on each of the three: %u", cast, KitsStarted() - s_rules.before);
    });
    script.After(3000, "the same spell hits A himself", [] {
        SendGoAt(s_cases.a.guid, ++s_cases.casts, s_rules.impact, { s_cases.a.guid }, {}, nullptr, ClockNow());
    });
    script.After(60, "after the hit", [] {
        Check(Held(s_cases.a.guid, Event::EVENT_IMPACT, SpellVisualEventRow::TARGET_CASTER) > 0 && Held(s_cases.a.guid, Event::EVENT_IMPACT, SpellVisualEventRow::TARGET_TARGET) == 0, "the row for the caster shows on A, not the one for the target");
    });
    script.After(3000, "a spell whose impact is for the caster alone hits three others", [] {
        s_rules.before = KitsStarted();
        SendGoAt(s_cases.a.guid, ++s_cases.casts, s_rules.impactCaster, { s_cases.b.guid, s_cases.c.guid, s_cases.d.guid }, {}, nullptr, ClockNow());
    });
    script.After(60, "after the hits", [] {
        const uint32_t cast = RowsOf(VisualOf(s_rules.impactCaster), Event::EVENT_CAST, 0);
        Check(KitsStarted() - s_rules.before == cast + 1, "%u kits of the cast and one impact for the whole cast: %u", cast, KitsStarted() - s_rules.before);
    });

    // ---- A place: once for the cast, where the spell was cast, hits or not.
    script.After(1500, "a spell with an impact at a place is cast at a place and hits three", [] {
        s_rules.before = KitsStarted();
        SendGoAt(s_cases.a.guid, ++s_cases.casts, s_rules.impactPlace, { s_cases.b.guid, s_cases.c.guid, s_cases.d.guid }, {}, s_rules.place, ClockNow());
    });
    script.After(60, "after the hits", [] {
        const uint32_t cast = RowsOf(VisualOf(s_rules.impactPlace), Event::EVENT_CAST, 0);
        Check(KitsStarted() - s_rules.before == cast + 1, "%u kits of the cast and one at the place: %u", cast, KitsStarted() - s_rules.before);
        CGObject_C* object = Object(s_cases.a.guid);
        bool there = false;

        for (const CEffect* effect = object ? object->m_effectList : nullptr; effect; effect = effect->m_next) {
            if (effect->m_newerName && effect->m_newerEvent && effect->m_newerEvent->targetType == SpellVisualEventRow::TARGET_AREA) {
                there = std::fabs(effect->m_position.x - s_rules.place[0]) < 0.1f && std::fabs(effect->m_position.y - s_rules.place[1]) < 0.1f;
            }
        }

        Check(there, "its model is at the place of the cast, not on those it hit");
    });

    // ---- A missed target has its missile, and no impact.
    script.After(1500, "a spell with a missile misses D", [] {
        s_rules.before = NewerVisuals::Counted().missiles;
        SendGoAt(s_cases.a.guid, ++s_cases.casts, s_cases.missile, {}, { s_cases.d.guid }, nullptr, ClockNow());
    });
    script.After(300, "in flight", [] { Check(NewerVisuals::Counted().missiles > s_rules.before && NewerVisuals::Waiting() == 1, "a missile flies to D: %u", NewerVisuals::Counted().missiles - s_rules.before); });
    script.When("it arrived", [] { return NewerVisuals::Waiting() == 0; }, 8000, [] { Check(Held(s_cases.d.guid, Event::EVENT_IMPACT, 0) == 0, "no impact shows on D, who was missed"); });

    // ---- The rows of an aura.
    script.After(500, "B has an aura of A whose row is for the caster alone, and another with a row for each", [] {
        SendAuras(s_cases.b.guid, { { 0, s_rules.auraCaster, BUFF, 80, 1, s_cases.a.guid, 60000 }, { 1, s_rules.auraBoth, BUFF, 80, 1, s_cases.a.guid, 60000 } }, false);
    });
    script.After(1000, "the auras show", [] {
        Check(Held(s_cases.a.guid, Event::EVENT_AURA_START, 0) == 0, "nothing of the auras of B is on A (%u)", Held(s_cases.a.guid, Event::EVENT_AURA_START, 0));
        Check(Held(s_cases.b.guid, Event::EVENT_AURA_START, SpellVisualEventRow::TARGET_TARGET) > 0 && Held(s_cases.b.guid, Event::EVENT_AURA_START, SpellVisualEventRow::TARGET_CASTER) == 0, "the row for the target alone is on B");
        SendAuras(s_cases.b.guid, { { 0, 0, 0, 0, 0, 0, 0 }, { 1, 0, 0, 0, 0, 0, 0 } }, false);
        SendAuras(s_cases.a.guid, { { 0, s_rules.auraCaster, BUFF, 80, 1, s_cases.a.guid, 60000 }, { 1, s_rules.auraBoth, BUFF, 80, 1, s_cases.a.guid, 60000 } }, false);
    });
    script.After(1000, "A has them of himself", [] {
        Check(Lasting(s_cases.b.guid) == 0, "nothing is left on B (%u)", Lasting(s_cases.b.guid));
        Check(Held(s_cases.a.guid, Event::EVENT_AURA_START, SpellVisualEventRow::TARGET_CASTER) > 1 && Held(s_cases.a.guid, Event::EVENT_AURA_START, SpellVisualEventRow::TARGET_TARGET) == 0, "the rows for the caster are on A, not the one for the target");
        SendAuras(s_cases.a.guid, { { 0, 0, 0, 0, 0, 0, 0 }, { 1, 0, 0, 0, 0, 0, 0 } }, false);
    });
    script.After(500, "B has the same aura of A and of C", [] {
        Clean("the auras of A removed");
        SendAuras(s_cases.b.guid, { { 0, s_cases.aura, BUFF, 80, 1, s_cases.a.guid, 60000 }, { 1, s_cases.aura, BUFF, 80, 1, s_cases.c.guid, 60000 } }, false);
    });
    script.After(500, "the one of A ends", [] {
        s_rules.held = Lasting(s_cases.b.guid);
        SendAuras(s_cases.b.guid, { { 0, 0, 0, 0, 0, 0, 0 } }, false);
    });
    script.After(500, "the one of C stays", [] {
        Check(s_rules.held > 0 && Lasting(s_cases.b.guid) == s_rules.held, "B still shows the aura of C: %u, %u before", Lasting(s_cases.b.guid), s_rules.held);
        SendAuras(s_cases.b.guid, { { 1, 0, 0, 0, 0, 0, 0 } }, false);
    });

    // ---- Two channel the same spell on one.
    script.After(500, "A and C channel the same spell on B", [] {
        Clean("both auras removed");

        for (Thing* unit : { &s_cases.a, &s_cases.c }) {
            SetChannelFields(*unit, s_cases.channel, s_cases.b.guid);
            SendChannelStart(unit->guid, s_cases.channel, 20000);
        }
    });
    script.After(1000, "A stops", [] {
        s_rules.held = Lasting(s_cases.c.guid);
        Check(s_rules.held > 0 && Lasting(s_cases.a.guid) == s_rules.held, "A and C show the same: %u and %u", Lasting(s_cases.a.guid), s_rules.held);
        SendChannelUpdate(s_cases.a.guid, 0);
        SetChannelFields(s_cases.a, 0, 0);
    });
    script.After(1000, "C goes on", [] {
        Check(Lasting(s_cases.c.guid) == s_rules.held && Lasting(s_cases.a.guid) == 0, "C keeps what its channel shows (%u of %u), A nothing (%u)", Lasting(s_cases.c.guid), s_rules.held, Lasting(s_cases.a.guid));
        SendChannelUpdate(s_cases.c.guid, 0);
        SetChannelFields(s_cases.c, 0, 0);
    });

    // ---- A person who comes with an aura, on a mount: the models of both come after the aura.
    script.After(500, "someone comes on a mount, with an aura", [] {
        Clean("both channels ended");
        s_rules.late = MakePlayer(6409, "Caselate", s_rules.place[0], s_rules.place[1], s_rules.place[2], PLACE[3]);
        s_rules.late.Set(F_UNIT_MOUNTDISPLAYID, CreatureDisplay(5));
        Update().Create(s_rules.late).Send();
        SendAuras(s_rules.late.guid, { { 0, s_cases.aura, BUFF, 80, 1, s_cases.a.guid, 60000 } }, false);
    });
    script.After(4000, "the models are there", [] {
        Check(Lasting(s_rules.late.guid) > 0, "the aura shows on who came with it (%u)", Lasting(s_rules.late.guid));
        Update().OutOfRange({ s_rules.late.guid }).Send();
    });

    // ---- An area: a dynamic object.
    script.After(500, "an area", [] {
        s_rules.ground = MakeArea(0xF100000000000077ull, s_rules.area, s_cases.a.guid, s_rules.place, ClockNow());
        Update().Create(s_rules.ground).Send();
    });
    script.After(4000, "the area after 4 s", [] {
        Check(Lasting(s_rules.ground.guid) > 1 && OfAreas(true) > 0, "the area holds a model and a looped sound (%u), and %u of its models are in the map", Lasting(s_rules.ground.guid), OfAreas(true));
        SendDestroy(s_rules.ground.guid, false);
    });
    script.After(200, "the area is gone", [] { Check(!HasObject(s_rules.ground.guid), "the area is gone; %u of its effects play their end", OfAreas(false)); });
    script.When("nothing of it is left", [] { return OfAreas(false) == 0; }, 5000);
    script.After(500, "a thrown area", [] {
        if (s_rules.thrownArea) {
            const uint32_t now = ClockNow();
            SendGoAt(s_cases.d.guid, 1, s_rules.thrownArea, {}, {}, s_rules.place, now);
            s_rules.ground = MakeArea(0xF100000000000078ull, s_rules.thrownArea, s_cases.d.guid, s_rules.place, now);
            Update().Create(s_rules.ground).Send();
        }
    });
    script.After(100, "while it flies", [] { Check(!s_rules.thrownArea || Effects(s_rules.ground.guid) == 0, "nothing of the area shows before the spell lands (%u)", Effects(s_rules.ground.guid)); });
    script.After(5000, "it landed", [] {
        Check(!s_rules.thrownArea || Lasting(s_rules.ground.guid) > 0, "the area shows (%u)", Lasting(s_rules.ground.guid));

        if (s_rules.thrownArea) {
            Update().OutOfRange({ s_rules.ground.guid }).Send();
        }
    });
    script.When("nothing of it is left", [] { return OfAreas(false) == 0; }, 5000);
    StepsModels(script);
    StepsAnimations(script);
    StepsWholeBody(script);
    StepsSegments(script);
    StepsEnds(script);
    StepsBones(script);
    StepsOwn(script);
    StepsHeld(script);
    StepsThrown(script);
    StepsMissiles(script);
    StepsProcedures(script);
    StepsSurface(script);
    StepsChains(script);
    StepsCamera(script);
    StepsReplacedAnims(script, s_rules.cast);
    script.After(500, "the end", [] {
        Clean("the rules");
        Check(NewerVisuals::Waiting() == 0 && Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS) == 0, "nothing waits: %u objects, %u boxes", NewerVisuals::Waiting(), Ecs::BoxCount(Ecs::BOX_NEWER_VISUALS));
        TraceCounts("of the scene");
        Check(InWorld(), "still in the world");
    });
    StepsLogout(script);
    StepsQuit(script);
}

static SceneEntry s_spellVisualRules("spell-visual-rules", "newer visuals of spells: on whom an impact and an aura show and how often, the animations of casts, channels and auras, two casters of one spell, areas, a weapon that is thrown", SceneSpellVisualRules);
