#include "game/spells/NewerVisuals.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <new>
#include <set>
#include <span>
#include <tuple>
#include <unordered_map>
#include <vector>
#include "engine/core/files/SFile2-Core.h"
#include "engine/console/IConsole.h"
#include "engine/math/cmath.h"
#include "engine/models/M2Model.h"
#include "engine/platform/TimeManager.h"
#include "engine/storm/storm.h"
#include "game/data/db2/Animations.h"
#include "game/data/records/SpellRadiusRec.h"
#include "game/data/records/SpellRec.h"
#include "game/ecs/Ecs.h"
#include "game/entities/effects/Effect_C.h"
#include "game/entities/effects/MissileMotions.h"
#include "game/entities/effects/Missile_C.h"
#include "game/entities/effects/NewerTrails.h"
#include "game/entities/effects/NewerVisualsBox.h"
#include "game/entities/effects/ViolenceLevels.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/movement/Movement_C.h"
#include "game/entities/objects/DynamicObject.h"
#include "game/entities/objects/DynamicObjects.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/units/UnitCombatLog_C.h"
#include <cstdint>
#include "engine/math/C3Vector.h"
#include "engine/math/C44Matrix.h"
#include "game/data/Tables.h"
#include "game/data/db2/AnimationRows.h"
#include "game/data/db2/CameraEffectRows.h"
#include "game/data/db2/ChainRows.h"
#include "game/data/db2/MissileRows.h"
#include "game/data/db2/SpellVisualRows.h"
#include "game/entities/units/Types.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitAnimation.h"
#include "game/entities/units/UnitAnimationKinds.h"
#include "game/entities/units/UnitAuras.h"
#include "game/entities/units/UnitCast.h"
#include "game/entities/units/UnitEffects.h"
#include "game/entities/units/UnitFight.h"
#include "game/entities/units/UnitMotion.h"
#include "game/entities/units/UnitSpellRules.h"
#include "game/entities/units/UnitWeapons.h"
#include "game/spells/AreaModels.h"
#include "game/spells/ChosenVisuals.h"
#include "game/spells/NewerChains.h"
#include "game/spells/NewerMissiles.h"
#include "game/spells/NewerProcedures.h"
#include "game/spells/SpellEnums.h"
#include "game/spells/Spell_C.h"
#include "game/sound/SoundInterface2.h"
#include "game/spells/KitSounds.h"
#include "game/spells/KitVariation.h"
#include "game/spells/MaterialEffects.h"
#include "game/spells/AnimKits.h"
#include "game/spells/EffectModels.h"
#include "game/spells/Positioners.h"
#include "game/spells/SpellDensity.h"
#include "game/spells/UnitAnimKits.h"
#include "game/ui/framework/GameUI.h"
#include "game/world/World.h"
#include "game/world/camera/CameraEffects.h"

namespace {

using Event = SpellVisualEventRow::Event;
using SpellDensity::Played;
using Struck = RunningNewerVisuals::Struck;

// ---- The lists: the events of a visual, the effects of a kit, the missiles of a set.

struct Lists {
    const SpellVisualRow* madeFor = nullptr; // the rows the lists were made from
    std::vector<const SpellVisualEventRow*> events;      // by visual
    std::vector<const SpellVisualKitEffectRow*> effects; // by kit
    std::vector<const SpellVisualMissileRow*> missiles;  // by set
    std::unordered_map<uint32_t, NewerVisuals::Reason> refused; // why the model of a row cannot be shown; NUM_REASONS: it can
};

Lists s_lists;
NewerVisuals::Counts s_counts;
std::set<uint64_t> s_named;
std::vector<uint64_t> s_active; // the objects that have a box
uint32_t s_nextTag = 1;
// The event of the kit of an emote, by kit: the tables have none, and an effect points at the event that started it.
std::unordered_map<uint32_t, SpellVisualEventRow> s_emoteEvents;

template <class Row, uint32_t Row::* Parent>
void Sort(std::span<const Row> rows, std::vector<const Row*>& out) {
    out.clear();
    out.reserve(rows.size());

    for (const Row& row : rows) {
        out.push_back(&row);
    }

    std::stable_sort(out.begin(), out.end(), [](const Row* left, const Row* right) { return left->*Parent < right->*Parent; });
}

template <class Row, uint32_t Row::* Parent>
std::span<const Row* const> Of(const std::vector<const Row*>& rows, uint32_t parent) {
    const auto first = std::lower_bound(rows.begin(), rows.end(), parent, [](const Row* row, uint32_t id) { return row->*Parent < id; });
    auto last = first;

    while (last != rows.end() && (*last)->*Parent == parent) {
        ++last;
    }

    return { rows.data() + (first - rows.begin()), static_cast<size_t>(last - first) };
}

const Lists& TheLists() {
    const SpellVisualRow* rows = g_table<SpellVisualRow>.Rows().data();

    if (s_lists.madeFor != rows) {
        s_lists = Lists();
        s_lists.madeFor = rows;
        Sort<SpellVisualEventRow, &SpellVisualEventRow::visualId>(g_table<SpellVisualEventRow>.Rows(), s_lists.events);
        Sort<SpellVisualKitEffectRow, &SpellVisualKitEffectRow::kitId>(g_table<SpellVisualKitEffectRow>.Rows(), s_lists.effects);
        Sort<SpellVisualMissileRow, &SpellVisualMissileRow::setId>(g_table<SpellVisualMissileRow>.Rows(), s_lists.missiles);
    }

    return s_lists;
}

std::span<const SpellVisualEventRow* const> EventsOf(const SpellVisualRow& visual) {
    return Of<SpellVisualEventRow, &SpellVisualEventRow::visualId>(TheLists().events, visual.id);
}

std::span<const SpellVisualKitEffectRow* const> EffectsOf(uint32_t kitId) {
    return Of<SpellVisualKitEffectRow, &SpellVisualKitEffectRow::kitId>(TheLists().effects, kitId);
}

std::span<const SpellVisualMissileRow* const> MissilesOf(uint32_t setId) {
    if (!setId) {
        return {};
    }

    return Of<SpellVisualMissileRow, &SpellVisualMissileRow::setId>(TheLists().missiles, setId);
}

// ---- What is left out.

void LeftOut(NewerVisuals::Reason reason, uint32_t what, const char* said) {
    s_counts.leftOut[reason]++;

    if (s_named.insert((static_cast<uint64_t>(reason) << 32) | what).second) {
        ConsoleWriteA("Spell visuals: %s: %s %u is left out", WARNING_COLOR, NewerVisuals::ReasonName(reason), said, what);
    }
}

/// The file of the model of a row, empty when it cannot be shown: then the reason is counted.
FileKey FileOf(const SpellVisualEffectNameRow& name) {
    TheLists();
    const FileKey file(name.modelFile);
    const auto [known, isNew] = s_lists.refused.try_emplace(name.id, NewerVisuals::NUM_REASONS);

    if (isNew && name.type != SpellVisualEffectNameRow::TYPE_FILE) {
        known->second = NewerVisuals::REASON_MODEL_KIND;
    } else if (isNew && (file.IsEmpty() || !SFile::FileExists(file))) {
        known->second = NewerVisuals::REASON_MODEL_MISSING;
    }

    if (known->second != NewerVisuals::NUM_REASONS) {
        LeftOut(known->second, name.id, known->second == NewerVisuals::REASON_MODEL_KIND ? "the model of row" : "the file of the model of row");
        return {};
    }

    return file;
}

// ---- The rule of the end.

bool OneShot(const SpellVisualEventRow& row) {
    return row.endEvent == Event::EVENT_NONE || row.endEvent == Event::EVENT_ONE_SHOT;
}

/// The moment that closes the one an event starts at; 0 when nothing does.
uint32_t Closing(uint32_t start) {
    switch (start) {
        case Event::EVENT_PRECAST_START:
            return Event::EVENT_PRECAST_END;
        case Event::EVENT_TRAVEL_START:
            return Event::EVENT_TRAVEL_END;
        case Event::EVENT_AURA_START:
            return Event::EVENT_AURA_END;
        case Event::EVENT_AREA_START:
            return Event::EVENT_AREA_END;
        case Event::EVENT_CHANNEL_START:
            return Event::EVENT_CHANNEL_END;
        default:
            return Event::EVENT_NONE;
    }
}

/**
 * The rule of the end (NewerVisuals.h): whether what the row started ends at this moment.
 *
 * @param loopedSound   it is a sound that loops, which has no end of its own
 * @param failed        the moment is the end of a cast that failed
 */
bool Ends(const SpellVisualEventRow& row, uint32_t event, bool loopedSound, bool failed) {
    if (row.endEvent == event) {
        return true;
    }

    if (Closing(row.startEvent) != event) {
        return false;
    }

    return failed || (OneShot(row) && loopedSound);
}

// ---- The rule of whom and how often (NewerVisuals.h).

bool OfAura(uint32_t event) {
    return event == Event::EVENT_AURA_START || event == Event::EVENT_AURA_END;
}

/// Whether the kit has an effect of a type the client plays. An effect on a surface counts before anything draws it: it runs, and the row is its.
bool Shows(int32_t kitId) {
    const std::span<const SpellVisualKitEffectRow* const> effects = EffectsOf(static_cast<uint32_t>(kitId));
    return std::any_of(effects.begin(), effects.end(), [](const SpellVisualKitEffectRow* effect) {
        const SpellProceduralEffectRow* procedure = effect->effectType == SpellVisualKitEffectRow::TYPE_PROCEDURE ? g_table<SpellProceduralEffectRow>.Find(effect->effect) : nullptr;
        return (procedure && (NewerProcedures::Plays(*procedure) || NewerChains::IsChain(*procedure))) || (effect->effectType == SpellVisualKitEffectRow::TYPE_BEAM && g_table<BeamEffectRow>.Find(effect->effect)) || MaterialEffects::Plays(effect->effectType, effect->effect) || effect->effectType == SpellVisualKitEffectRow::TYPE_MODEL_ATTACH || effect->effectType == SpellVisualKitEffectRow::TYPE_SOUND || effect->effectType == SpellVisualKitEffectRow::TYPE_ANIMATION
            || (effect->effectType == SpellVisualKitEffectRow::TYPE_UNIT_SOUND && KitSounds::Plays(effect->effect));
    });
}

bool ForTarget(const SpellVisualEventRow& row) {
    return row.targetType == SpellVisualEventRow::TARGET_TARGET || row.targetType == SpellVisualEventRow::TARGET_TARGET_NOT_CASTER;
}

/// Whether the visual starts a row at this moment for the target, or one for the caster that shows something.
bool HasRowFor(const SpellVisualRow& visual, uint32_t event, bool target) {
    const std::span<const SpellVisualEventRow* const> rows = EventsOf(visual);
    return std::any_of(rows.begin(), rows.end(), [&](const SpellVisualEventRow* row) {
        return row->startEvent == event && (target ? ForTarget(*row) : row->targetType == SpellVisualEventRow::TARGET_CASTER && Shows(row->kitId));
    });
}

/**
 * Whom a row is for. A channel shows on the one who channels: its rows say "target", and hold the animations of a
 * channel and the models of the hands. Only a visual with a row of the channel for the caster would mean another.
 */
int32_t TargetTypeOf(const SpellVisualRow& visual, const SpellVisualEventRow& row) {
    if (row.startEvent == Event::EVENT_CHANNEL_START && row.targetType == SpellVisualEventRow::TARGET_TARGET && !HasRowFor(visual, row.startEvent, false)) {
        return SpellVisualEventRow::TARGET_CASTER;
    }

    return row.targetType;
}

/**
 * The moment whose rows a channel shows: its own or, when the visual has none for a channel, the one of the cast. Such a
 * visual was made for a spell that is cast, and holds in those rows what the caster shows while it works.
 */
uint32_t ChannelEventOf(const SpellVisualRow& visual) {
    const std::span<const SpellVisualEventRow* const> rows = EventsOf(visual);
    const auto has = [&](uint32_t event) { return std::any_of(rows.begin(), rows.end(), [&](const SpellVisualEventRow* row) { return row->startEvent == event; }); };
    return !has(Event::EVENT_CHANNEL_START) && has(Event::EVENT_PRECAST_START) ? Event::EVENT_PRECAST_START : Event::EVENT_CHANNEL_START;
}

bool Concerns(const NewerVisuals::Moment& moment, const SpellVisualEventRow& row) {
    if (row.targetType == SpellVisualEventRow::TARGET_AREA || row.targetType == SpellVisualEventRow::TARGET_MISSILE_DESTINATION) {
        return moment.ofCast;
    }

    if (ForTarget(row) && !moment.target && TargetTypeOf(*moment.visual, row) != SpellVisualEventRow::TARGET_CASTER) {
        return false;
    }

    if (moment.event != Event::EVENT_IMPACT && !OfAura(moment.event)) {
        return true;
    }

    const bool self = moment.target && moment.target == moment.caster;

    if (row.targetType == SpellVisualEventRow::TARGET_CASTER) {
        return OfAura(moment.event) || HasRowFor(*moment.visual, moment.event, true) ? self : moment.ofCast;
    }

    return row.targetType != SpellVisualEventRow::TARGET_TARGET || !self || !HasRowFor(*moment.visual, moment.event, false);
}

/// Who alone ends what the row starts: the caster of the spell. An aura is of its bearer, whoever gave it.
WOWGUID OwnerOf(const SpellVisualEventRow& row, WOWGUID caster) {
    return OfAura(row.startEvent) ? WOWGUID() : caster;
}

/// The same for an effect that shows: a chain of an aura is of who gave the aura.
WOWGUID OwnerOf(const CEffect& effect, WOWGUID caster) {
    return effect.m_newerChains ? caster : OwnerOf(*effect.m_newerEvent, caster);
}

/// A time of a row or of a flight in milliseconds: 0 when it is no time, an hour at most.
uint32_t Milliseconds(float seconds) {
    return seconds > 0.0f ? static_cast<uint32_t>(std::min(seconds, 3600.0f) * 1000.0f) : 0;
}

// ---- Objects.

CGObject_C* ObjectOf(WOWGUID guid) {
    return guid ? ClntObjMgrObjectPtr(guid, TYPE_OBJECT, __FILE__, __LINE__) : nullptr;
}

Unit UnitOf(CGObject_C* object) {
    return object && (object->m_obj->m_type & TYPE_UNIT) ? Unit::From(object) : nullptr;
}

/// An area: its object updates no effect, so its effects are among those no object holds.
bool IsArea(const CGObject_C* object) {
    return (object->m_obj->m_type & TYPE_DYNAMICOBJECT) != 0;
}

float FacingOf(CGObject_C* object) {
    Unit unit = UnitOf(object);
    return unit ? Units::GetSmoothFacing(unit) : object->GetFacing();
}

RunningNewerVisuals* BoxOf(CGObject_C* object, bool make) {
    if (!object || !object->m_entity) {
        return nullptr;
    }

    RunningNewerVisuals* box = static_cast<RunningNewerVisuals*>(Ecs::BoxOf(object->m_entity, Ecs::BOX_NEWER_VISUALS));

    if (!box && make) {
        box = new RunningNewerVisuals();

        if (!Ecs::BoxAttach(object->m_entity, Ecs::BOX_NEWER_VISUALS, box)) {
            delete box;
            return nullptr;
        }

        s_active.push_back(object->m_obj->m_guid.m_guid);
    }

    return box;
}

/// The channel of this spell the unit is in or, when `over`, the one it still has to leave; null when there is none.
const RunningNewerVisuals::Channel* ChannelOf(CGObject_C* unit, uint32_t spellId, bool over = false) {
    const RunningNewerVisuals* box = BoxOf(unit, false);

    if (!box) {
        return nullptr;
    }

    const auto found = std::ranges::find_if(box->channels, [&](const RunningNewerVisuals::Channel& channel) { return channel.spellId == spellId && channel.over == over; });
    return found != box->channels.end() ? &*found : nullptr;
}

/// Whether the unit channels this spell now by the rows of its cast (ChannelEventOf).
bool ChannelsAsCast(CGObject_C* unit, const SpellVisualRow& visual, uint32_t spellId) {
    const RunningNewerVisuals::Channel* const channel = ChannelOf(unit, spellId);
    return channel && channel->visual == &visual && ChannelEventOf(visual) == Event::EVENT_PRECAST_START;
}

/// Where an event plays: the object that holds its effects, and the place when it is not on the body.
struct Where {
    CGObject_C* holder = nullptr;
    bool inWorld = false;
    C3Vector place;
    WOWGUID transport{};
};

bool Resolve(const NewerVisuals::Moment& moment, const SpellVisualEventRow& row, Where& where, bool count) {
    CGObject_C* caster = ObjectOf(moment.caster);
    CGObject_C* target = ObjectOf(moment.target);

    switch (TargetTypeOf(*moment.visual, row)) {
        case SpellVisualEventRow::TARGET_CASTER:
            where.holder = caster;
            break;

        case SpellVisualEventRow::TARGET_TARGET:
            where.holder = target;
            break;

        case SpellVisualEventRow::TARGET_TARGET_NOT_CASTER:
            if (target && target == caster) {
                return false;
            }

            where.holder = target;
            break;

        case SpellVisualEventRow::TARGET_AREA:
        case SpellVisualEventRow::TARGET_MISSILE_DESTINATION:
            where.holder = caster ? caster : target;
            where.inWorld = true;
            where.transport = moment.transport;

            if (moment.hasPlace) {
                where.place = moment.place;
            } else if (target) {
                where.place = target->GetPosition();
            } else if (caster) {
                where.place = caster->GetPosition();
            }

            break;

        default:
            if (count) {
                LeftOut(NewerVisuals::REASON_TARGET_KIND, static_cast<uint32_t>(row.targetType), "the kind of target");
            }

            return false;
    }

    if (!where.holder) {
        if (count) {
            s_counts.leftOut[NewerVisuals::REASON_NO_OBJECT]++;
        }

        return false;
    }

    return true;
}

/**
 * Who keeps the effect of a row on another object than itself: the caster, for what its cast, its channel or its
 * missile holds on its target until it ends them. Once the caster is gone a model and a sound end by themselves
 * (CEffect), a tint and an opacity with the unit that shows them (NewerProcedures::EndLeft). An area keeps all it starts.
 *
 * @param endless  it has no end of its own: a row that plays once holds it too, until what started it is over (Ends)
 */
WOWGUID StarterOf(const NewerVisuals::Moment& moment, const SpellVisualEventRow& row, const Where& where, bool endless) {
    if (IsArea(where.holder)) {
        return where.holder->m_obj->m_guid;
    }

    const bool held = row.startEvent == Event::EVENT_PRECAST_START || row.startEvent == Event::EVENT_CHANNEL_START || row.startEvent == Event::EVENT_TRAVEL_START;

    if (!held || (OneShot(row) && !endless) || !moment.caster || where.holder->m_obj->m_guid == moment.caster) {
        return WOWGUID();
    }

    return moment.caster;
}

// ---- The effects of a kit.

bool Animation(int32_t id) {
    return id > 0 && Animations::Find(id);
}

/// What an animation row asks of the unit; without id: nothing.
struct Asked {
    AskedAnim opening;    ///< played once
    AskedAnim held;       ///< played after it, for as long as what asks for it lasts
    AskedAnim closing;    ///< played once when that ends
    uint32_t kitId = 0;   ///< the kit whose segments lead from the opening to the held one: a chain plays them (UnitAnimKits.h)
    bool cut = false;     ///< something of the kit comes after a segment whose end is not known, and is not played
    bool noBones = false; ///< the bones the held one moves are not in the data
    bool beside = false;  ///< segments of the kit start by themselves, beside those that follow one another, and are not played
    bool noEnd = false;   ///< a pose that is not held for as long as something lasts, and whose end is not known
};

/// An animation a row names itself: played as it is, on the whole body unless it is made to be split.
AskedAnim Plain(int32_t id) {
    AskedAnim anim;

    if (Animation(id)) {
        anim.id = static_cast<uint32_t>(id);
        anim.whole = !IsUpperBodyAnim(anim.id);
        anim.ranged = Animations::RangedWeaponsOf(anim.id);
    }

    return anim;
}

/// @param lasts  for what lasts: a cast, a channel, an aura. Of what is played once, `held` is the first segment of a kit, and
///               kitId is there when others follow it.
Asked AskedBy(const SpellVisualAnimRow& row, bool lasts) {
    Asked asked;
    asked.opening = Plain(row.initialAnimId);
    asked.held = Plain(row.loopAnimId);
    asked.opening.ranged = asked.held.ranged = asked.opening.ranged | asked.held.ranged;
    const AnimKits::Segments segments = AnimKits::Of(row.animKitId);

    if (asked.opening.id || asked.held.id || segments.empty() || !Animation(segments[0]->animId)) {
        return asked;
    }

    const AnimKitSegmentRow& first = *segments[0];
    const AnimKits::Path path = AnimKits::PathOf(segments);
    const AnimKitSegmentRow& last = lasts ? *path.last : first;
    asked.held = UnitAnimKits::AskedOf(last);
    asked.noBones = !UnitAnimKits::HasBones(last);
    asked.cut = path.cut;
    asked.beside = path.beside;

    if (!lasts) {
        // The one before it is held to the end of the kit, and what is played once does not say when that is.
        asked.cut = path.cut || path.closing;

        // The last one is played to its end, and a pose has none: it goes on from its place.
        asked.noEnd = UnitAnimKits::AskedOf(*path.last).speed == AskedAnim::POSE && (path.rests || path.count == 1);

        if (asked.held.speed == AskedAnim::POSE) {
            asked.held.speed = 1.0f;
        }

        if (path.count > 1) {
            asked.kitId = row.animKitId;
        }

        return asked;
    }

    asked.closing = path.closing ? UnitAnimKits::AskedOf(*path.closing) : AskedAnim();

    if (path.count > 1) {
        // Without anything to rest on, the kit ends, or goes round, before what asks for it does.
        asked.kitId = row.animKitId;
        asked.opening = UnitAnimKits::AskedOf(first);
        asked.held = path.rests ? asked.held : AskedAnim();
    } else if (last.endCondition == AnimKitSegmentRow::END_WITH_ANIMATION && last.loopToSegment == AnimKitSegmentRow::NO_SEGMENT) {
        // The kit is over at the end of its animation: who is knocked down falls once, who rises rises once, and the unit then
        // goes on as usual.
        asked.opening = asked.held;
        asked.held = AskedAnim();
    }

    return asked;
}

/// Adds what a kit asks for what lasts: the first animation to hold has it, and what opens it is of the same row or of one
/// before.
void AddAsked(uint32_t kitId, Asked& asked) {
    for (const SpellVisualKitEffectRow* effect : EffectsOf(kitId)) {
        const SpellVisualAnimRow* row = effect->effectType == SpellVisualKitEffectRow::TYPE_ANIMATION ? g_table<SpellVisualAnimRow>.Find(effect->effect) : nullptr;

        if (!row || asked.held.id) {
            continue;
        }

        const Asked more = AskedBy(*row, true);
        asked.held = more.held;
        asked.closing = more.closing;

        if (!asked.opening.id) {
            asked.opening = more.opening;
            asked.kitId = more.kitId;
        }
    }
}

/// Gives one of the two an `Asked` has; false when it is not asked.
bool Give(const AskedAnim& asked, AskedAnim* anim) {
    if (asked.id) {
        *anim = asked;
    }

    return asked.id != 0;
}

/// What a cast, a channel or an aura asks, once all its rows are read.
Asked Lasting(Asked asked) {
    // One that opens itself is simply held.
    if (asked.opening == asked.held) {
        asked.opening = AskedAnim();
    }

    asked.opening.lasts = asked.held.lasts = true;
    return asked;
}

/// What a visual asks of the unit that casts it or, not `casting`, that channels it.
Asked AskedByCast(const SpellVisualRow* visual, bool casting) {
    Asked asked;

    if (!visual) {
        return asked;
    }

    const uint32_t start = casting ? static_cast<uint32_t>(Event::EVENT_PRECAST_START) : ChannelEventOf(*visual);

    for (const SpellVisualEventRow* row : EventsOf(*visual)) {
        if (row->startEvent == start && TargetTypeOf(*visual, *row) == SpellVisualEventRow::TARGET_CASTER) {
            AddAsked(static_cast<uint32_t>(row->kitId), asked);
        }
    }

    return Lasting(asked);
}

/// What the unit shows of a spell it channels now, or the choice of its last cast.
const SpellVisualRow* OfChannel(Unit unit, const SpellRec& spell) {
    const RunningNewerVisuals::Channel* const channel = ChannelOf(unit.Object(), static_cast<uint32_t>(spell.m_ID));
    return channel ? channel->visual : ChosenVisuals::OfCast(unit->m_obj->m_guid, spell);
}

/// What a spell asks of the unit that casts it or, not `casting`, that channels it.
Asked AskedOfCaster(Unit unit, const SpellRec* spell, bool casting) {
    if (!spell) {
        return {};
    }

    return AskedByCast(casting ? ChosenVisuals::OfCast(unit->m_obj->m_guid, *spell) : OfChannel(unit, *spell), casting);
}

using Chain = RunningNewerVisuals::Chain;

/// The same while the unit does what asks for it: the chain says what plays until it rests.
Asked InChain(Unit unit, Asked asked, Chain::Of of, uint32_t spellId) {
    if (asked.kitId) {
        RunningNewerVisuals* const box = BoxOf(unit.Object(), false);
        const Chain* const chain = box ? UnitAnimKits::Find(box->chains, of, spellId) : nullptr;
        asked.opening = AskedAnim();
        asked.held = chain ? UnitAnimKits::Now(*chain) : asked.held;
    }

    return asked;
}

/// Starts the chain of a kit that `asked` leads by; false when it has none.
bool BeginChain(Unit unit, const Asked& asked, Chain::Of of, uint32_t spellId, bool opens, bool keeps = false) {
    RunningNewerVisuals* const box = asked.kitId ? BoxOf(unit.Object(), true) : nullptr;

    if (box) {
        UnitAnimKits::Begin(unit, box->chains, of, spellId, asked.kitId, opens, keeps);
    }

    return box != nullptr;
}

/// What asked for the kit is over: its chain is dropped, or the kit closes when the chain had come to its rest already.
///
/// @param[out] closes  the unit plays the closing one
/// @return             the animation the chain had the unit in, 0 for none
uint32_t EndChain(Unit unit, const Asked& asked, Chain::Of of, uint32_t spellId, bool* closes = nullptr) {
    RunningNewerVisuals* const box = BoxOf(unit.Object(), false);
    uint32_t shown = 0;
    bool ran = false;

    if (box) {
        std::erase_if(box->chains, [&](const Chain& chain) {
            const bool is = chain.of == of && chain.spellId == spellId;
            shown = is && chain.shownId ? chain.shownId : shown;
            ran = ran || is;
            return is;
        });
    }

    const bool closing = !ran && UnitAnimKits::Close(unit, asked.held, asked.closing);

    if (closes) {
        *closes = closing;
    }

    return shown;
}

/// The unit leaves what something that is over had it in, unless a chain asks for it.
void LeaveAnim(Unit unit, uint32_t anim) {
    const RunningNewerVisuals* const box = BoxOf(unit.Object(), false);
    UnitAnimKits::Leave(unit, box ? box->chains : UnitAnimKits::Chains(), anim);
}

/// The end of a cast or of a channel: the unit leaves what it still plays of it. True when it plays the closing one.
bool LeaveHeld(Unit unit, const Asked& asked, Chain::Of of, uint32_t spellId) {
    bool closes = false;
    const uint32_t shown = EndChain(unit, asked, of, spellId, &closes);

    for (const uint32_t anim : { asked.opening.id, asked.held.id, shown }) {
        LeaveAnim(unit, anim);
    }

    return closes;
}

/// After the opening of an area's model: it is held, or opens again and again when it has nothing to hold.
void AreaEffectHandler(CM2Model* model, uint32_t boneId, uint32_t sequenceId, int32_t interrupted, uint32_t time, uint64_t param) {
    const auto next = model->HasSequence(ANIM_EFFECT_HOLD) ? &CGObject_C::AuraEffectHandler : &CGObject_C::LoopEffectHandler;
    next(model, boneId, sequenceId, interrupted, time, param);
}

C3Vector PointOf(CGObject_C* object, int32_t attachment, const float* offset);
bool PlacedBy(CGObject_C* object, uint32_t positionerId, const float* offset, C3Vector& point, int32_t* attachment = nullptr);

/// The model of a row, by its file or made from what the row names; false when it cannot be shown, which is counted.
bool GiveModel(const SpellVisualEffectNameRow& name, NewerModel& what) {
    if (!EffectModels::IsNamed(name)) {
        what.file = FileOf(name);
        return !what.file.IsEmpty();
    }

    what.model = EffectModels::Create(name, &what.size);

    if (!what.model) {
        LeftOut(NewerVisuals::REASON_MODEL_KIND, name.id, "the model of row");
    }

    return what.model != nullptr;
}

/// The ground under a place, or the place itself when there is none near.
C3Vector OnGround(const C3Vector& place) {
    // As far down as a missile that follows the ground looks for it.
    const C3Vector above(place.x, place.y, place.z + 1.0f);
    const C3Vector below(place.x, place.y, place.z - 20.0f);
    C3Vector hit;
    float share = 1.0f;
    return World::Intersect(above, below, &hit, &share, WORLD_QUERY_M2_COLLISION | WORLD_QUERY_WMO_COLLISION | WORLD_QUERY_TERRAIN, nullptr) ? hit : place;
}

/// The cover the row of a model gives to that model alone.
void CoverModel(const CEffect& effect, const SpellVisualEffectNameRow& name) {
    if (!name.dissolveEffectId || !effect.m_model) {
        return;
    }

    if (MaterialEffects::StartOnModel(effect, name.dissolveEffectId) == MaterialEffects::Answer::Started) {
        s_counts.surfaces++;
    } else {
        LeftOut(NewerVisuals::REASON_SURFACE, name.id, "the cover of model row");
    }
}

void ShowModel(const NewerVisuals::Moment& moment, const SpellVisualEventRow& row, const SpellVisualKitModelAttachRow& attach, float seen, const Where& where) {
    const SpellVisualEffectNameRow* name = g_table<SpellVisualEffectNameRow>.Find(attach.effectNameId);

    if (!name) {
        LeftOut(NewerVisuals::REASON_ROW_MISSING, attach.effectNameId, "the model row");
        return;
    }

    NewerModel what;
    what.event = &row;
    what.attach = &attach;
    what.drawn = KitVariation::DrawPlacement(attach);
    what.name = name;
    what.seen = seen;
    what.spellId = moment.spellId;
    what.starter = StarterOf(moment, row, where, false);
    what.caster = OwnerOf(row, moment.caster);
    Unit unit = UnitOf(where.holder);

    if (OneShot(row)) {
        what.callback = &CGObject_C::EffectOnceHandler;
        what.flags = CEffect::EFFECT_FLAGS::EFFECT_CALLBACK_LIFETIME;
    } else if (row.startEvent == Event::EVENT_AURA_START) {
        what.callback = &CGObject_C::AuraEffectHandler;
        what.flags = CEffect::EFFECT_FLAGS::EFFECT_PERSIST_ON_PARTIAL_CLEAR;
    } else if (row.startEvent == Event::EVENT_AREA_START) {
        what.callback = &AreaEffectHandler;
        what.flags = CEffect::EFFECT_FLAGS::EFFECT_NONE;
    } else {
        what.callback = &CGObject_C::LoopEffectHandler;
        what.flags = row.startEvent == Event::EVENT_PRECAST_START ? CEffect::EFFECT_FLAGS::EFFECT_PRECAST : CEffect::EFFECT_FLAGS::EFFECT_NONE;
    }

    // The attachment is a byte in the file: 255 and -1 both say "none", the place where the object stands.
    const bool none = attach.attachmentId < 0 || attach.attachmentId == 255;

    if (!where.inWorld && !none) {
        CM2Model* model = where.holder->m_worldModel;

        if (model && model->IsLoaded(0, 0) && !model->HasAttachment(static_cast<uint32_t>(attach.attachmentId))) {
            LeftOut(NewerVisuals::REASON_ATTACHMENT, static_cast<uint32_t>(attach.attachmentId), "the attachment");
            return;
        }
    }

    // Only a model without an attachment of its own on a person is moved: at a place of the world it stays there.
    Positioners::Place place = Positioners::Of(attach.positionerId);

    if (place.byEvent && row.startEvent == Event::EVENT_IMPACT && moment.visual && !where.inWorld && where.holder->m_obj->m_guid == moment.target) {
        // Where the missile reached the one it struck, or where the visual says one would.
        int32_t reached = moment.missile ? moment.missile->destinationAttachment : moment.visual->missileDestinationAttachment;
        C3Vector point;

        if (moment.missile && PlacedBy(where.holder, moment.missile->impactPositionerId, moment.missile->impactOffset, point, &reached)) {
            place.offset = place.offset + Positioners::Of(moment.missile->impactPositionerId).offset;
        }

        place.from = reached == 255 ? -1 : reached;

        if (const float scale = place.still ? 1.0f : where.holder->GetScale(); moment.missile && scale > 0.0f) {
            // To the left there, to the right in the row of a model, which has the size of the unit.
            const float* const offset = moment.missile->impactOffset;
            place.offset = place.offset + C3Vector(offset[0], -offset[1], offset[2]) * (1.0f / scale);
        }
    } else if (place.byEvent) {
        // The place of any other event is where it shows without a positioner: what lasts goes with the unit.
        place = {};
    }

    const bool onGround = place.onGround && none && unit && !where.inWorld;

    if (attach.positionerId && !where.inWorld && (none ? !place.IsRead() && !onGround : place.from != attach.attachmentId)) {
        s_counts.withoutPositioner++;
    }

    if (!where.inWorld && none) {
        what.drawn.offset = what.drawn.offset + place.offset;
    }

    // At the feet it stands without a positioner too.
    if (where.inWorld || !none || !unit || (place.from == MODEL_ATTACHMENT_ID::ATTACH_UNITEFFECT_BASE && place.to < 0 && !place.onChild)) {
        place = {};
    } else if (const auto has = [&](int32_t id) { return id < 0 || unit->m_worldModel->HasAttachment(static_cast<uint32_t>(id)); };
               place.IsRead() && unit->m_worldModel && unit->m_worldModel->IsLoaded(0, 0) && (!has(place.from) || !has(place.to))) {
        LeftOut(NewerVisuals::REASON_ATTACHMENT, static_cast<uint32_t>(has(place.from) ? place.to : place.from), "the attachment of the positioner");
        place = {};
    }

    if (!GiveModel(*name, what)) {
        return;
    }

    CEffect* effect = new (SMemAlloc(sizeof(CEffect), __FILE__, __LINE__, 0)) CEffect();

    if (where.inWorld) {
        effect->AddNewerInWorld(where.holder, what, where.place, FacingOf(where.holder), where.transport);
    } else if (place.IsRead() && !place.still) {
        what.place = place;
        effect->AddNewerAttached(where.holder, what, place.from);
    } else if (none) {
        C3Vector position = where.holder->GetRawPosition();

        if (place.IsRead()) {
            const float nowhere[3] = {};
            position = PointOf(where.holder, place.from, nowhere);
            position = place.to >= 0 ? position + (PointOf(where.holder, place.to, nowhere) - position) * place.share : position;
        }

        WOWGUID transport{};
        transport.m_guid = where.holder->GetTransportGUID();
        what.flags |= CEffect::EFFECT_FLAGS::EFFECT_SCALE_TO_TARGET;

        if (onGround && !transport) {
            position = OnGround(position);
        }

        if (unit && !OneShot(row) && !place.still && !onGround) {
            what.flags |= CEffect::EFFECT_FLAGS::EFFECT_FOLLOW_SOURCE_POSITION;
        }

        effect->AddNewerInWorld(where.holder, what, position, FacingOf(where.holder), transport);
    } else {
        effect->AddNewerAttached(where.holder, what, attach.attachmentId);
    }

    CoverModel(*effect, *name);

    if (IsArea(where.holder)) {
        effect->MoveToOrphanList();
    }

    effect->Release();
    s_counts.models++;
}

/// Whether there is the sound a newer row names. Without newer sounds there is none: a 3.3.5 one of the same number may be another.
bool HasSound(uint32_t soundId) {
    return !g_table<SoundKitRow>.NewerRows().empty() && SI2::SoundKitExists(static_cast<int32_t>(soundId));
}

void PlaySound(const NewerVisuals::Moment& moment, const SpellVisualEventRow& row, uint32_t soundId, const Where& where) {
    if (!HasSound(soundId)) {
        LeftOut(NewerVisuals::REASON_SOUND_MISSING, soundId, "the sound");
        return;
    }

    const bool looping = SI2::IsSoundKitLooping(static_cast<int32_t>(soundId)) != 0;

    if (looping && OneShot(row) && !Closing(row.startEvent)) {
        LeftOut(NewerVisuals::REASON_SOUND_NO_END, soundId, "the looped sound");
        return;
    }

    CEffect* effect = new (SMemAlloc(sizeof(CEffect), __FILE__, __LINE__, 0)) CEffect();
    effect->m_newerEvent = &row;
    effect->m_newerStarter = StarterOf(moment, row, where, looping);
    effect->m_newerCaster = OwnerOf(row, moment.caster);

    if (looping) {
        effect->m_flags |= CEffect::EFFECT_FLAGS::EFFECT_SOUND_LOOPING;
    }

    if (row.startEvent == Event::EVENT_PRECAST_START) {
        effect->m_flags |= CEffect::EFFECT_FLAGS::EFFECT_PRECAST;
    }

    effect->AddSoundEffect(static_cast<int32_t>(soundId), 0, static_cast<int32_t>(moment.spellId), where.inWorld ? &where.place : nullptr, where.holder, 0);

    if (IsArea(where.holder)) {
        effect->MoveToOrphanList();
    }

    effect->Release();
    s_counts.sounds++;
}

Asked AskedByAura(Unit unit, const SpellVisualRow& visual, uint32_t spellId, WOWGUID caster);

/// The animations of a row that starts with an aura are held while the aura lasts, unless the row says "one shot".
bool HeldByAura(const SpellVisualEventRow& row) {
    return row.startEvent == Event::EVENT_AURA_START && !OneShot(row);
}

void PlayAnimation(const NewerVisuals::Moment& moment, const SpellVisualEventRow& row, uint32_t animId, const Where& where) {
    const SpellVisualAnimRow* anim = g_table<SpellVisualAnimRow>.Find(animId);

    if (!anim) {
        LeftOut(NewerVisuals::REASON_ROW_MISSING, animId, "the animation row");
        return;
    }

    Unit unit = where.inWorld ? nullptr : UnitOf(where.holder);

    // The one of an emote is chosen with the emote.
    if (!unit || moment.ofEmote) {
        return;
    }

    // The animation that opens another (initialAnimId) is played before the one a cast or a channel holds, and alone when
    // the row has no other. Of a row that is played once, the other is played and what opens it is not.
    const Asked asked = AskedBy(*anim, row.startEvent == Event::EVENT_PRECAST_START || row.startEvent == Event::EVENT_CHANNEL_START || HeldByAura(row));

    if (asked.cut) {
        LeftOut(NewerVisuals::REASON_ANIMATION_NEXT, animId, "what follows in the kit of animation row");
    }

    if (asked.noBones) {
        LeftOut(NewerVisuals::REASON_ANIMATION_BONES, animId, "the bones of the kit of animation row");
    }

    if (asked.beside) {
        LeftOut(NewerVisuals::REASON_ANIMATION_BESIDE, animId, "what starts by itself in the kit of animation row");
    }

    if (asked.noEnd) {
        LeftOut(NewerVisuals::REASON_ANIMATION_POSE, animId, "the pose of animation row");
    }

    if (!asked.held.id && !asked.opening.id) {
        const bool kit = anim->animKitId && AnimKits::Of(anim->animKitId).empty();
        LeftOut(kit ? NewerVisuals::REASON_ANIMATION_KIT : NewerVisuals::REASON_ANIMATION, animId, "the animation of row");
        return;
    }

    const bool channels = moment.visual && ChannelsAsCast(unit.Object(), *moment.visual, moment.spellId);

    switch (channels && row.startEvent == Event::EVENT_PRECAST_START ? static_cast<uint32_t>(Event::EVENT_CHANNEL_START) : row.startEvent) {
        case Event::EVENT_PRECAST_START: {
            if (unit->m_obj->m_guid != moment.caster) {
                return;
            }

            // The unit asks OpeningAnim and CastingAnim for them while it casts. A spell without cast time goes to the
            // animation of its cast at once.
            Units::SetCastingAnim(unit, true);
            const SpellRec* spell = g_table<SpellRec>.Find(static_cast<int32_t>(moment.spellId));
            const bool lasts = spell && Units::GetSpellCastingTime(unit, spell) > 0;
            const Asked whole = lasts ? AskedOfCaster(unit, spell, true) : Asked();
            Units::SetPrecastStartAnim(unit, whole.kitId ? 0 : whole.opening.id);

            if (lasts && !BeginChain(unit, whole, Chain::CAST, moment.spellId, true)) {
                Units::UpdateBaseAnimation(unit, ANIM_PLAY_FLAGS::PLAY_NONE, ANIM_SELECTION_FLAGS::ALL);
            }

            break;
        }

        case Event::EVENT_CHANNEL_START: {
            // The same while it channels.
            const SpellRec* spell = unit->m_obj->m_guid == moment.caster ? g_table<SpellRec>.Find(static_cast<int32_t>(moment.spellId)) : nullptr;
            const Asked whole = spell ? AskedOfCaster(unit, spell, false) : Asked();
            Units::SetPrecastStartAnim(unit, whole.kitId ? 0 : whole.opening.id);

            if (!BeginChain(unit, whole, Chain::CHANNEL, moment.spellId, true)) {
                Units::UpdateBaseAnimation(unit, ANIM_PLAY_FLAGS::PLAY_NONE, ANIM_SELECTION_FLAGS::ALL);
            }

            break;
        }

        case Event::EVENT_AURA_START:
            if (HeldByAura(row)) {
                if (asked.kitId && moment.visual) {
                    if (const Asked whole = AskedByAura(unit, *moment.visual, moment.spellId, moment.caster); whole.kitId == asked.kitId && BeginChain(unit, whole, Chain::AURA, moment.spellId, moment.auraComes)) {
                        break;
                    }
                }

                // The unit asks AuraAnim for them while it has the aura.
                uint32_t& opening = unit.State().m_animation.m_openingAura;
                const uint32_t before = opening;
                const bool opens = moment.auraComes && asked.opening.id && Units::ModelHasAnim(unit, asked.opening.id);

                if (opens) {
                    opening = moment.spellId;
                }

                Units::UpdateAuraAnimation(unit);

                // One that cannot play now, on a mount, in a cast, in a swing, is not played later.
                if (const auto& started = unit.State().m_animation.m_started; opens && std::none_of(std::begin(started), std::end(started), [&](const StartedAnim& anim) { return anim.lasts && anim.asked == asked.opening.id; })) {
                    opening = before;
                }

                break;
            }

            [[fallthrough]];

        default:
            // Of a kit whose animations follow one another a unit goes through one at a time, whatever spell it is of.
            if (const bool keeps = row.startEvent == Event::EVENT_CAST; !BeginChain(unit, asked, Chain::ONCE, 0, true, keeps)) {
                Units::PlayAnimationOfVisual(unit, asked.held.id ? asked.held : asked.opening, keeps);
            }

            break;
    }

    s_counts.animations++;
}

/// Shakes the camera of the player around the object of an event or its place, wherever the one who sees it stands.
void MoveCamera(uint32_t effectId, const Where& where, WOWGUID caster) {
    if (g_table<CameraEffectRow>.Rows().empty()) {
        LeftOut(NewerVisuals::REASON_EFFECT_TABLE, SpellVisualKitEffectRow::TYPE_CAMERA, "the type of effect");
        return;
    }

    C3Vector place = where.inWorld ? where.place : where.holder->GetPosition();
    C44Matrix transport;

    if (where.inWorld && where.transport && MovementGetTransportMtxSafe(where.transport, &transport)) {
        place = place * transport;
    }

    const CameraEffects::Played played = CameraEffects::Play(effectId, place, caster);
    s_counts.shakes += played.started;

    if (!played.known) {
        LeftOut(NewerVisuals::REASON_ROW_MISSING, effectId, "the effect of the camera");
    } else if (played.leftOut) {
        LeftOut(NewerVisuals::REASON_CAMERA, effectId, "a part of effect");
    }
}

/// The tables the data does not have, by the type of effect that names a row of them.
const char* MissingTable(uint32_t type) {
    switch (type) {
        case SpellVisualKitEffectRow::TYPE_CAMERA_2:
        case SpellVisualKitEffectRow::TYPE_EMISSION:
        case SpellVisualKitEffectRow::TYPE_OUTLINE:
        case SpellVisualKitEffectRow::TYPE_CLIENT_SCENE:
        case SpellVisualKitEffectRow::TYPE_CLONE:
        case SpellVisualKitEffectRow::TYPE_GRADIENT:
        case SpellVisualKitEffectRow::TYPE_BARRAGE:
        case SpellVisualKitEffectRow::TYPE_ROPE:
        case SpellVisualKitEffectRow::TYPE_SCREEN:
            return "the type of effect";
        default:
            return nullptr;
    }
}

/// @param kit  what plays for the kit of the event, once the delay of a start is over
bool PutOff(const NewerVisuals::Moment& moment, const SpellVisualEventRow& row, const SpellVisualKitModelAttachRow* only, const Played& kit, uint32_t delayMs, bool end) {
    CGObject_C* holder = OfAura(row.startEvent) ? nullptr : ObjectOf(moment.caster);

    if (!holder) {
        holder = ObjectOf(moment.target);
    }

    RunningNewerVisuals* box = BoxOf(holder, true);

    if (!box) {
        return false;
    }

    RunningNewerVisuals::Later later;
    later.due = OsGetAsyncTimeMs() + delayMs;
    later.end = end;
    later.visual = moment.visual;
    later.event = &row;
    later.attach = only;
    later.kit = kit;
    later.spellId = moment.spellId;
    later.caster = moment.caster;
    later.target = moment.target;
    later.struck = moment.struck;
    later.missile = moment.missile;
    later.hasPlace = moment.hasPlace;
    later.place = moment.place;
    later.transport = moment.transport;
    box->later.push_back(later);
    s_counts.later++;
    return true;
}

void EndEffect(CGObject_C* holder, CEffect* effect) {
    if (effect->m_flags & CEffect::EFFECT_FLAGS::EFFECT_SOUND_ONLY) {
        SI2::StopSound(&effect->m_soundKitObject, 0, 0.3f, 1);
        effect->MoveToDestroyList();
    } else if (effect->m_newerChains || (effect->m_flags & CEffect::EFFECT_FLAGS::EFFECT_FREEZE_ANIMATION)) {
        effect->MoveToDestroyList();
    } else {
        MaterialEffects::EndOnModel(*effect);

        // The model plays its own end, if it has one, and goes: from here it ends by itself, and is not ended again.
        if (!NewerAnimations::End(*effect)) {
            holder->OnSpellEffectClear(effect);
        }

        effect->m_newerEvent = nullptr;
        effect->m_newerStarter = WOWGUID();
        effect->m_flags |= CEffect::EFFECT_FLAGS::EFFECT_CALLBACK_LIFETIME;
    }

    s_counts.ended++;
}

/// Ends at once what this row started for the spell of this caster on the object: before the row starts again.
void Drop(CGObject_C* holder, const SpellVisualEventRow& row, uint32_t spellId, WOWGUID caster) {
    AreaModels::End(holder->m_obj->m_guid, [&](const AreaModels::Origin& origin) { return origin.event == &row && origin.spellId == spellId && origin.caster == OwnerOf(row, caster); });

    for (CEffect* effect = holder->m_effectList; effect;) {
        CEffect* next = effect->m_next;

        if (effect->m_newerEvent == &row && effect->m_spellId == spellId && effect->m_newerCaster == OwnerOf(*effect, caster) && !(effect->m_flags & CEffect::EFFECT_FLAGS::EFFECT_DESTROY_PENDING)) {
            if (effect->m_flags & CEffect::EFFECT_FLAGS::EFFECT_SOUND_ONLY) {
                SI2::StopSound(&effect->m_soundKitObject, 1, 0.0f, 1);
            }

            effect->MoveToDestroyList();
        }

        effect = next;
    }
}

/// Ends what else this row started: the tints, the opacities and what is on the surface. A row that starts the same kit again takes its own
/// back by itself; this is for one that starts less of it or another kit, which no row does as long as everything is seen.
void DropOther(CGObject_C* holder, const SpellVisualEventRow& row, uint32_t spellId, WOWGUID caster) {
    const WOWGUID owner = OwnerOf(row, caster);

    if (Unit unit = UnitOf(holder)) {
        NewerProcedures::End(unit, [&](const CEffect& effect) { return effect.m_newerEvent == &row && effect.m_spellId == spellId && effect.m_newerCaster == owner; });
    }

    MaterialEffects::End(holder, [&](const MaterialEffects::Origin& origin, bool) { return origin.event == &row && origin.spellId == spellId && origin.caster == owner; });
}

void PlaySoundsOfChain(const NewerVisuals::Moment& moment, const SpellVisualEventRow& row, uint32_t chainId, const Where& where) {
    for (const uint32_t soundId : NewerChains::SoundsOf(chainId)) {
        PlaySound(moment, row, soundId, where);
    }
}

/// Ties the caster of the spell to others with a chain, which the object of the event holds, and plays its sounds.
void PlayChain(const NewerVisuals::Moment& moment, const SpellVisualEventRow& row, NewerChains::Asked asked, const Played& kit, const Where& where) {
    // Of one that is left out the sounds stay, where it would have shown.
    if (kit.IsLeftOut()) {
        PlaySoundsOfChain(moment, row, asked.chainId, where);
        return;
    }

    asked.seen = kit.seen;
    // What nothing would end has the time of its own rows.
    asked.lasts = asked.lasts && (!OneShot(row) || Closing(row.startEvent));
    CEffect* effect = new (SMemAlloc(sizeof(CEffect), __FILE__, __LINE__, 0)) CEffect();

    if (NewerChains::Show(*effect, asked, OsGetAsyncTimeMs())) {
        effect->m_newerEvent = &row;
        effect->m_newerStarter = StarterOf(moment, row, where, asked.lasts);
        effect->m_newerCaster = moment.caster;
        effect->m_spellId = moment.spellId;
        effect->m_sourceGuid = where.holder->m_obj->m_guid;
        // There is no model of its own to wait for.
        effect->m_flags |= CEffect::EFFECT_FLAGS::EFFECT_POST_INITIALIZED;
        effect->LinkTo(&where.holder->m_effectList);
        effect->m_refCount++;

        if (!asked.lasts) {
            effect->m_flags |= CEffect::EFFECT_FLAGS::EFFECT_CALLBACK_LIFETIME;
        }

        if (row.startEvent == Event::EVENT_PRECAST_START) {
            effect->m_flags |= CEffect::EFFECT_FLAGS::EFFECT_PRECAST;
        }

        if (IsArea(where.holder)) {
            effect->MoveToOrphanList();
        }

        PlaySoundsOfChain(moment, row, asked.chainId, where);
        s_counts.chains++;
    } else {
        LeftOut(NewerVisuals::REASON_CHAIN, asked.chainId, "the chain");
    }

    effect->Release();
}

/// Whether the procedure of a kit draws a chain.
bool IsChain(const SpellVisualKitEffectRow& effect) {
    const SpellProceduralEffectRow* procedure = effect.effectType == SpellVisualKitEffectRow::TYPE_PROCEDURE ? g_table<SpellProceduralEffectRow>.Find(effect.effect) : nullptr;
    return procedure && NewerChains::IsChain(*procedure);
}

/// Shows what an effect of a kit does to the surface of the unit the event is on.
void ShowOnSurface(const NewerVisuals::Moment& moment, const SpellVisualEventRow& row, uint32_t effectType, uint32_t rowId, float seen, const Where& where) {
    if (where.inWorld || !UnitOf(where.holder)) {
        LeftOut(NewerVisuals::REASON_SURFACE, effectType, "not on a unit, the type of effect");
        return;
    }

    MaterialEffects::Origin origin;
    origin.event = &row;
    origin.spellId = moment.spellId;
    origin.caster = OwnerOf(row, moment.caster);
    origin.starter = StarterOf(moment, row, where, true);
    origin.isEnded = !OneShot(row) || Closing(row.startEvent);
    origin.seen = seen;

    switch (MaterialEffects::Start(where.holder, effectType, rowId, origin)) {
        case MaterialEffects::Answer::Started:
            s_counts.surfaces++;
            break;
        case MaterialEffects::Answer::NoTable:
            LeftOut(NewerVisuals::REASON_EFFECT_TABLE, effectType, "the type of effect");
            break;
        case MaterialEffects::Answer::NoRow:
            LeftOut(NewerVisuals::REASON_ROW_MISSING, rowId, "the row of an effect on a surface");
            break;
        case MaterialEffects::Answer::NoEnd:
            LeftOut(NewerVisuals::REASON_SURFACE, rowId, "without an end, the row");
            break;
        case MaterialEffects::Answer::NoPicture:
            LeftOut(NewerVisuals::REASON_SURFACE, rowId, "without its pictures, the row");
            break;
    }
}

/// How far around its place the spell reaches: that of the area on the ground, or the widest of its effects.
float RadiusOf(const NewerVisuals::Moment& moment, const Where& where) {
    if (const DynamicObject area = DynamicObject::From(where.holder)) {
        return area.Fields().m_radius;
    }

    const SpellRec* const spell = g_table<SpellRec>.Find(static_cast<int32_t>(moment.spellId));
    const Unit caster = UnitOf(ObjectOf(moment.caster));

    if (!spell) {
        return 0.0f;
    }

    const float level = caster ? static_cast<float>(static_cast<int32_t>(caster.Fields().unitFieldLevel)) : 0.0f;
    float radius = 0.0f;

    for (uint32_t effect = 0; effect < spell->Effects().size(); effect++) {
        if (const SpellRadiusRec* const row = spell->RadiusRow(effect)) {
            radius = std::max(radius, row->m_radius + level * row->m_radiusPerLevel);
        }
    }

    int32_t flat = 0;
    int32_t percent = 0;

    // The client knows what changes the spells of its own player alone.
    if (radius > 0.0f && caster && moment.caster == ClntObjMgrGetActivePlayer() && Spell_C_GetSpellModifiers(spell, SPELLMOD_RADIUS, flat, percent)) {
        radius = (radius + static_cast<float>(flat)) * static_cast<float>(percent) * SPELL_PERCENT_TO_FRACTION;
    }

    return radius;
}

/// Lets the models of one row come down over the circle the spell reaches.
void ShowOverArea(const NewerVisuals::Moment& moment, const SpellVisualEventRow& row, uint32_t rowId, float seen, const Where& where) {
    const SpellVisualKitAreaModelRow* const model = g_table<SpellVisualKitAreaModelRow>.Find(rowId);

    if (!model) {
        LeftOut(NewerVisuals::REASON_ROW_MISSING, rowId, "the row of models over an area");
        return;
    }

    AreaModels::Asked asked;
    asked.file = FileKey(model->modelFile);

    if (asked.file.IsEmpty() || !SFile::FileExists(asked.file)) {
        LeftOut(NewerVisuals::REASON_MODEL_MISSING, model->modelFile, "over an area, the model file");
        return;
    }

    const auto sane = [](float value, float most) { return std::isfinite(value) ? std::clamp(value, 0.0f, most) : 0.0f; };
    asked.place = where.place;
    asked.transport = where.transport;
    asked.radius = sane(RadiusOf(moment, where), 100.0f);
    asked.facing = FacingOf(where.holder);
    asked.scale = model->scale > 0.0f ? sane(model->scale, 100.0f) : 1.0f;
    asked.seen = seen;
    asked.rate = sane(model->rate, 10000.0f);
    asked.spacing = sane(model->spacing, 1000.0f);
    asked.lifeMs = model->life;
    asked.lasts = !OneShot(row);
    asked.origin.event = &row;
    asked.origin.spellId = moment.spellId;
    asked.origin.caster = OwnerOf(row, moment.caster);
    asked.origin.holder = where.holder->m_obj->m_guid;

    if (AreaModels::Start(asked)) {
        s_counts.rains++;
    } else {
        LeftOut(NewerVisuals::REASON_PROCEDURE, SPELL_VISUAL_CHAR_PROC_BLIZZARD, "without an end, the kind of procedure");
    }
}

/// Shows a procedure of a kit on the unit the event is on. One at a place has no unit. Of a kit that is less visible only the chains and the
/// light over the body are: the trails of the weapons, the tints, the flashes and the opacity of the unit keep their full strength.
///
/// @param chains  what plays for its chains (PlayKit): one that is of another kit does not start here
void PlayProcedure(const NewerVisuals::Moment& moment, const SpellVisualEventRow& row, uint32_t procedureId, const Played& kit, const Played& chains, const Where& where) {
    const SpellProceduralEffectRow* procedure = g_table<SpellProceduralEffectRow>.Find(procedureId);
    Unit unit = where.inWorld ? nullptr : UnitOf(where.holder);

    if (!procedure) {
        LeftOut(NewerVisuals::REASON_ROW_MISSING, procedureId, "the procedure row");
    } else if (NewerChains::IsChain(*procedure)) {
        if (chains.rowId == kit.rowId) {
            PlayChain(moment, row, NewerChains::OfProcedure(moment, *procedure, where.inWorld), chains, where);
        }
    } else if (kit.IsLeftOut()) {
        return;
    } else if (procedure->type == SPELL_VISUAL_CHAR_PROC_BLIZZARD && where.inWorld) {
        // Up to two rows; a value that names none is no whole number above 0.
        for (const float value : { procedure->value[0], procedure->value[1] }) {
            if (value >= 1.0f && value < 1.0e6f) {
                ShowOverArea(moment, row, static_cast<uint32_t>(value), kit.seen, where);
            }
        }
    } else if (MaterialEffects::Plays(SpellVisualKitEffectRow::TYPE_PROCEDURE, procedureId)) {
        ShowOnSurface(moment, row, SpellVisualKitEffectRow::TYPE_PROCEDURE, procedureId, kit.seen, where);
    } else if (!unit || !NewerProcedures::Plays(*procedure)) {
        LeftOut(NewerVisuals::REASON_PROCEDURE, procedure->type, unit ? "the kind of procedure" : "at a place, the kind of procedure");
    } else if (NewerProcedures::Lasts(*procedure) && OneShot(row) && !Closing(row.startEvent)) {
        LeftOut(NewerVisuals::REASON_PROCEDURE, procedure->type, "without an end, the kind of procedure");
    } else {
        UnitProcedure shown;
        shown.event = &row;
        shown.caster = OwnerOf(row, moment.caster);
        shown.starter = NewerProcedures::Lasts(*procedure) ? StarterOf(moment, row, where, true) : WOWGUID();
        NewerProcedures::Show(unit, g_table<SpellRec>.Find(static_cast<int32_t>(moment.spellId)), *procedure, shown);
        s_counts.procedures++;
    }
}

/// What an event starts when nobody asked for fewer effects.
Played KitOf(const SpellVisualEventRow& row) {
    return { static_cast<uint32_t>(row.kitId) };
}

/// Whether an effect is something to see: a kit that is left out keeps its sounds and the animation of its unit. A chain and the procedures
/// say so themselves.
bool IsSeen(uint32_t effectType) {
    switch (effectType) {
        case SpellVisualKitEffectRow::TYPE_SOUND:
        case SpellVisualKitEffectRow::TYPE_UNIT_SOUND:
        case SpellVisualKitEffectRow::TYPE_ANIMATION:
        case SpellVisualKitEffectRow::TYPE_BEAM:
        case SpellVisualKitEffectRow::TYPE_PROCEDURE:
            return false;
        default:
            return true;
    }
}

/**
 * Plays the kit of an event on what Resolve found.
 *
 * All it starts is of the row of the event, whichever kit plays: the end finds it by that row. The animations are always those of the kit of
 * the event. A cast, a channel and an aura read them from it for as long as they last, and would not know of another.
 *
 * @param only    this model of the kit alone, after its own delay; null: the whole kit, whose delayed models are put off
 * @param kit     what plays for the kit of the event
 * @param chains  the same for its chains, which are of the caster alone even where the unit shows the rest once for several
 */
void PlayKit(const NewerVisuals::Moment& moment, const SpellVisualEventRow& row, const SpellVisualKitModelAttachRow* only, const Played& kit, const Played& chains, const Where& where) {
    if (only) {
        ShowModel(moment, row, *only, kit.seen, where);
        return;
    }

    if (!g_table<SpellVisualKitRow>.Find(kit.rowId)) {
        LeftOut(NewerVisuals::REASON_KIT_MISSING, kit.rowId, "the kit");
        return;
    }

    const std::span<const SpellVisualKitEffectRow* const> effects = EffectsOf(kit.rowId);
    const bool isOther = kit.rowId != static_cast<uint32_t>(row.kitId);
    const bool hasItsChains = chains.rowId == kit.rowId;

    if (effects.empty() && !isOther) {
        s_counts.leftOut[NewerVisuals::REASON_KIT_EMPTY]++;
        return;
    }

    if (!OneShot(row)) {
        Drop(where.holder, row, moment.spellId, moment.caster);

        if (!SpellDensity::IsEverything()) {
            DropOther(where.holder, row, moment.spellId, moment.caster);
        }
    }

    s_counts.events++;

    for (const SpellVisualKitEffectRow* effect : effects) {
        if (kit.IsLeftOut() && IsSeen(effect->effectType)) {
            continue;
        }

        switch (effect->effectType) {
            case SpellVisualKitEffectRow::TYPE_MODEL_ATTACH: {
                const SpellVisualKitModelAttachRow* attach = g_table<SpellVisualKitModelAttachRow>.Find(effect->effect);

                if (!attach) {
                    LeftOut(NewerVisuals::REASON_ROW_MISSING, effect->effect, "the row of a model on a kit");
                } else if (!Milliseconds(attach->startDelay) || !PutOff(moment, row, attach, kit, Milliseconds(attach->startDelay), false)) {
                    ShowModel(moment, row, *attach, kit.seen, where);
                }

                break;
            }

            case SpellVisualKitEffectRow::TYPE_SOUND:
                PlaySound(moment, row, effect->effect, where);
                break;

            case SpellVisualKitEffectRow::TYPE_ANIMATION:
                if (!isOther) {
                    PlayAnimation(moment, row, effect->effect, where);
                }

                break;

            case SpellVisualKitEffectRow::TYPE_CAMERA:
                MoveCamera(effect->effect, where, moment.caster);
                break;

            case SpellVisualKitEffectRow::TYPE_SHADOWY:
            case SpellVisualKitEffectRow::TYPE_DISSOLVE:
            case SpellVisualKitEffectRow::TYPE_EDGE_GLOW:
                ShowOnSurface(moment, row, effect->effectType, effect->effect, kit.seen, where);
                break;

            case SpellVisualKitEffectRow::TYPE_UNIT_SOUND:
                if (!KitSounds::Play(where.inWorld ? nullptr : UnitOf(where.holder), effect->effect)) {
                    LeftOut(NewerVisuals::REASON_SOUND_MISSING, effect->effect, "the kind of sound of a unit");
                }

                break;

            case SpellVisualKitEffectRow::TYPE_BEAM:
                if (hasItsChains) {
                    PlayChain(moment, row, NewerChains::OfBeam(moment, effect->effect, where.inWorld), chains, where);
                }

                break;

            case SpellVisualKitEffectRow::TYPE_PROCEDURE:
                break; // below: they come after the animation, as those of a 3.3.5 kit

            default:
                if (MissingTable(effect->effectType)) {
                    LeftOut(NewerVisuals::REASON_EFFECT_TABLE, effect->effectType, MissingTable(effect->effectType));
                } else {
                    LeftOut(NewerVisuals::REASON_EFFECT_TYPE, effect->effectType, "the type of effect");
                }

                break;
        }
    }

    for (const SpellVisualKitEffectRow* effect : isOther ? EffectsOf(static_cast<uint32_t>(row.kitId)) : std::span<const SpellVisualKitEffectRow* const>()) {
        if (effect->effectType == SpellVisualKitEffectRow::TYPE_ANIMATION) {
            PlayAnimation(moment, row, effect->effect, where);
        }
    }

    for (const SpellVisualKitEffectRow* effect : effects) {
        if (effect->effectType == SpellVisualKitEffectRow::TYPE_PROCEDURE) {
            PlayProcedure(moment, row, effect->effect, kit, chains, where);
        }
    }

    for (const SpellVisualKitEffectRow* effect : hasItsChains ? std::span<const SpellVisualKitEffectRow* const>() : EffectsOf(chains.rowId)) {
        if (IsChain(*effect)) {
            PlayProcedure(moment, row, effect->effect, chains, chains, where);
        } else if (effect->effectType == SpellVisualKitEffectRow::TYPE_BEAM) {
            PlayChain(moment, row, NewerChains::OfBeam(moment, effect->effect, where.inWorld), chains, where);
        }
    }
}

/// Who gave the unit the auras of this spell that it shows.
std::vector<WOWGUID> GiversOf(Unit unit, uint32_t spellId) {
    std::vector<WOWGUID> givers;

    for (uint32_t index = 0; index < Units::GetAuraCount(unit); index++) {
        if (unit.State().m_auras->m_handItemSpellIds[index] == spellId) {
            const WOWGUID creator = unit.State().m_auras->m_shownCreators[index];
            givers.push_back(creator ? creator : unit->m_obj->m_guid);
        }
    }

    return givers;
}

/// What plays for the kit of an event once the time has come, from the answer for the caster alone. A unit shows an aura once for all who gave
/// it: that of another of the group must not take away one's own, a stranger's or a creature's. Once these are gone, what shows stays whole
/// until the aura ends or starts again.
Played SharedOf(const NewerVisuals::Moment& moment, const SpellVisualEventRow& row, const Played& kit) {
    const Played whole = KitOf(row);

    if (row.startEvent != Event::EVENT_AURA_START || (kit.rowId == whole.rowId && kit.seen == whole.seen)) {
        return kit;
    }

    const Unit bearer = UnitOf(ObjectOf(moment.target));
    return bearer ? SpellDensity::Shared(whole.rowId, kit, GiversOf(bearer, moment.spellId), ClntObjMgrGetActivePlayer()) : kit;
}

void StartRow(const NewerVisuals::Moment& moment, const SpellVisualEventRow& row, const SpellVisualKitModelAttachRow* only, const Played& kit) {
    const Played shown = SharedOf(moment, row, kit);

    // The kit has started again since, whole, and has put off this model for itself.
    if (only && (shown.rowId != kit.rowId || shown.seen != kit.seen)) {
        return;
    }

    Where where;

    if (Resolve(moment, row, where, true)) {
        PlayKit(moment, row, only, shown, kit, where);
    }
}

bool IsLoopedSound(const CEffect& effect) {
    return (effect.m_flags & CEffect::EFFECT_FLAGS::EFFECT_SOUND_ONLY) && (effect.m_flags & CEffect::EFFECT_FLAGS::EFFECT_SOUND_LOOPING);
}

/// Whether it has no end of its own: a sound that loops, a chain that lasts, the look of an item, a pose that is held.
bool IsEndless(const CEffect& effect) {
    return IsLoopedSound(effect) || (effect.m_newerChains && effect.m_newerChains->Lasts()) || (effect.m_flags & (CEffect::EFFECT_FLAGS::EFFECT_ITEM_VISUAL | CEffect::EFFECT_FLAGS::EFFECT_FREEZE_ANIMATION));
}

/// Ends on the object the effects of the spell of this caster the test picks.
template <class Test>
void EndOn(CGObject_C* holder, uint32_t spellId, WOWGUID caster, const Test& test) {
    if (!holder) {
        return;
    }

    const auto isOver = [&](const CEffect& effect, bool endless) {
        return effect.m_newerEvent && effect.m_spellId == spellId && effect.m_newerCaster == OwnerOf(effect, caster) && !(effect.m_flags & CEffect::EFFECT_FLAGS::EFFECT_DESTROY_PENDING)
            && test(*effect.m_newerEvent, endless);
    };

    for (CEffect* effect = holder->m_effectList; effect;) {
        CEffect* next = effect->m_next;

        if (isOver(*effect, IsEndless(*effect))) {
            EndEffect(holder, effect);
        }

        effect = next;
    }

    if (Unit unit = UnitOf(holder)) {
        // A tint and an opacity have no end of their own either.
        NewerProcedures::End(unit, [&](const CEffect& effect) { return isOver(effect, true); });
    }

    const auto isOf = [&](const auto& origin) { return origin.spellId == spellId && origin.caster == OwnerOf(*origin.event, caster); };
    s_counts.ended += MaterialEffects::End(holder, [&](const MaterialEffects::Origin& origin, bool endless) { return isOf(origin) && test(*origin.event, endless); });
    // The strokes of a trail end by themselves.
    s_counts.ended += NewerTrails::End(holder->m_obj->m_guid, [&](const NewerTrails::Origin& origin) { return isOf(origin) && test(*origin.event, false); });
    s_counts.ended += AreaModels::End(holder->m_obj->m_guid, [&](const AreaModels::Origin& origin) { return isOf(origin) && test(*origin.event, false); });
}

/// Of an aura the unit has of another caster too, ends the chains to the caster whose aura goes.
void EndChainsOfAura(CGObject_C* bearer, const SpellVisualRow& visual, uint32_t spellId, WOWGUID caster) {
    for (CEffect* effect = bearer->m_effectList; effect;) {
        CEffect* next = effect->m_next;

        if (effect->m_newerChains && effect->m_newerEvent && effect->m_spellId == spellId && effect->m_newerCaster == caster && effect->m_newerEvent->visualId == visual.id && Ends(*effect->m_newerEvent, Event::EVENT_AURA_END, IsEndless(*effect), false)) {
            EndEffect(bearer, effect);
        }

        effect = next;
    }
}

/// Whether the unit still shows an aura of this spell that this caster gave.
bool HasAuraOf(Unit unit, uint32_t spellId, WOWGUID caster) {
    const std::vector<WOWGUID> givers = GiversOf(unit, spellId);
    return std::find(givers.begin(), givers.end(), caster) != givers.end();
}

/// Of an aura the unit has of another caster too, forgets what waited to start for the caster whose aura goes.
void ForgetWaitingOfAura(CGObject_C* bearer, const SpellVisualRow& visual, uint32_t spellId, WOWGUID caster) {
    if (RunningNewerVisuals* box = BoxOf(bearer, false)) {
        std::erase_if(box->later, [&](const RunningNewerVisuals::Later& later) {
            return !later.end && later.spellId == spellId && later.visual == &visual && later.caster == caster && Ends(*later.event, Event::EVENT_AURA_END, true, false);
        });
    }
}

/// The objects a moment can end something on: the caster and the target, the bearer alone for an aura.
struct Holders {
    CGObject_C* caster;
    CGObject_C* target;

    explicit Holders(const NewerVisuals::Moment& moment)
        : caster(OfAura(moment.event) ? nullptr : ObjectOf(moment.caster)), target(ObjectOf(moment.target)) {
        if (this->target == this->caster) {
            this->target = nullptr;
        }
    }
};

// ---- Missiles.

C3Vector Turned(const float* offset, float facing) {
    float s;
    float c;
    CMath::sincos_(facing, &s, &c);
    return { offset[0] * c - offset[1] * s, offset[0] * s + offset[1] * c, offset[2] };
}

C3Vector PointOf(CGObject_C* object, int32_t attachment, const float* offset) {
    C3Vector point = object->GetPosition();
    CM2Model* model = object->m_worldModel;

    if (attachment >= 0 && attachment != 255 && model && model->IsLoaded(0, 0) && model->HasAttachment(static_cast<uint32_t>(attachment))) {
        point = model->GetAttachmentPosition(static_cast<uint32_t>(attachment));
    }

    return point + Turned(offset, FacingOf(object));
}

/// What a positioner of a missile says of an object: the place, and the attachment it is on or from. False when it is not read or names an
/// attachment the model lacks: the row then says the place without it.
bool PlacedBy(CGObject_C* object, uint32_t positionerId, const float* offset, C3Vector& point, int32_t* attachment) {
    const Positioners::Place place = Positioners::Of(positionerId);
    CM2Model* const model = object->m_worldModel;
    const auto has = [&](int32_t id) { return id < 0 || (model && model->IsLoaded(0, 0) && model->HasAttachment(static_cast<uint32_t>(id))); };

    if (!place.onGround && (!place.IsRead() || place.onChild || !has(place.from) || !has(place.to))) {
        return false;
    }

    const float nowhere[3] = {};
    const float scale = object->GetScale();
    // To the left in the row of a missile, to the right in that of a positioner, which has the size of the unit.
    const float whole[3] = { offset[0] + place.offset.x * scale, offset[1] - place.offset.y * scale, offset[2] + place.offset.z * scale };
    point = PointOf(object, place.from, nowhere);
    point = place.onGround ? OnGround(point) : place.to >= 0 ? point + (PointOf(object, place.to, nowhere) - point) * place.share : point;
    point = point + Turned(whole, FacingOf(object));

    if (attachment) {
        *attachment = place.from;
    }

    return true;
}

/// Where a missile is on the one it strikes; without a row, where that one stands.
C3Vector LandsOn(CGObject_C* target, const SpellVisualMissileRow* missile) {
    const float none[3] = {};
    C3Vector point;

    if (!missile) {
        return PointOf(target, -1, none);
    }

    return PlacedBy(target, missile->impactPositionerId, missile->impactOffset, point) ? point : PointOf(target, missile->destinationAttachment, missile->impactOffset);
}

CEffect* Tagged(CGObject_C* holder, uint32_t tag) {
    for (CEffect* effect = holder->m_effectList; effect; effect = effect->m_next) {
        if (effect->m_newerTag == tag && !(effect->m_flags & CEffect::EFFECT_FLAGS::EFFECT_DESTROY_PENDING)) {
            return effect;
        }
    }

    return nullptr;
}

float Heading(const C3Vector& from, const C3Vector& to) {
    return (to.x == from.x && to.y == from.y) ? 0.0f : atan2f(to.y - from.y, to.x - from.x);
}

void Arrive(CGObject_C* caster, const RunningNewerVisuals::Flight& flight);
void Launch(Unit caster, const SpellVisualRow& visual, const SpellRec& spell, const RunningNewerVisuals::Flight& plan);

/// Whether the model of the row is something the caster has, not a file.
bool OfCaster(const SpellVisualEffectNameRow& name) {
    return name.type >= SpellVisualEffectNameRow::TYPE_MAIN_HAND && name.type <= SpellVisualEffectNameRow::TYPE_RANGED_WORN;
}

/**
 * The model of a missile that is something the caster has, null when it has none. As for the older missiles, a disarmed
 * creature still throws its weapon, and a player disarmed of a hand has nothing in it.
 *
 * @param size  the size it has in the hand of the caster
 */
CM2Model* ModelOfCaster(Unit caster, const SpellVisualEffectNameRow& name, const RunningNewerVisuals::Flight& flight, float* size) {
    switch (name.type) {
        case SpellVisualEffectNameRow::TYPE_MAIN_HAND:
            return Units::CreateItemModel(caster, VIRTUAL_MONSTER_SLOT_MAINHAND, size);
        case SpellVisualEffectNameRow::TYPE_OFF_HAND:
            return Units::CreateItemModel(caster, VIRTUAL_MONSTER_SLOT_OFFHAND, size);
        case SpellVisualEffectNameRow::TYPE_RANGED:
            return Units::CreateItemModel(caster, VIRTUAL_MONSTER_SLOT_RANGED, size);
        case SpellVisualEffectNameRow::TYPE_MAIN_HAND_WORN:
            return NewerMissiles::WornWeapon(caster, VIRTUAL_MONSTER_SLOT_MAINHAND, size);
        case SpellVisualEffectNameRow::TYPE_OFF_HAND_WORN:
            return NewerMissiles::WornWeapon(caster, VIRTUAL_MONSTER_SLOT_OFFHAND, size);
        case SpellVisualEffectNameRow::TYPE_RANGED_WORN:
            return NewerMissiles::WornWeapon(caster, VIRTUAL_MONSTER_SLOT_RANGED, size);
        default:
            return flight.ammoDisplayId ? Units::CreateItemModel(caster, flight.ammoDisplayId, flight.ammoInventoryType, nullptr) : nullptr;
    }
}

/// The attachment of the caster a missile hangs on while it is held.
int32_t HeldAt(CGObject_C* caster, const SpellVisualRow& visual, const SpellVisualMissileRow& missile) {
    int32_t attachment = -1;
    C3Vector point;
    PlacedBy(caster, missile.castPositionerId, missile.castOffset, point, &attachment);
    return attachment >= 0 ? attachment : missile.attachment >= 0 ? missile.attachment : visual.missileAttachment;
}

/// Where a missile is on the caster.
C3Vector LeavesFrom(CGObject_C* caster, const SpellVisualRow& visual, const SpellVisualMissileRow* missile) {
    const float none[3] = {};
    C3Vector point;

    if (!missile) {
        return PointOf(caster, -1, none);
    }

    return PlacedBy(caster, missile->castPositionerId, missile->castOffset, point) ? point : PointOf(caster, missile->attachment >= 0 ? missile->attachment : visual.missileAttachment, missile->castOffset);
}

/// Whether the missile flies from the target to the caster.
bool ComesBack(const RunningNewerVisuals::Flight& flight) {
    return flight.missile && (flight.missile->flags & SpellVisualMissileRow::FLAG_COMES_BACK);
}

/// Where it starts, and where it ends.
const C3Vector& StartOf(const RunningNewerVisuals::Flight& flight) {
    return ComesBack(flight) ? flight.to : flight.from;
}

const C3Vector& EndOf(const RunningNewerVisuals::Flight& flight) {
    return ComesBack(flight) ? flight.from : flight.to;
}

/// The row that plays for one of a set.
const SpellVisualMissileRow* RowOf(const SpellVisualMissileRow& missile, const Played& played) {
    return played.rowId == missile.id ? &missile : g_table<SpellVisualMissileRow>.Find(played.rowId);
}

/// The caster shows the missiles of the visual while it casts.
void HoldMissiles(Unit caster, const SpellVisualRow& visual, uint32_t spellId) {
    for (const SpellVisualMissileRow* own : MissilesOf(visual.missileSetId)) {
        const Played played = SpellDensity::OfMissile(*own, caster->m_obj->m_guid);

        if (played.IsLeftOut()) {
            continue;
        }

        const SpellVisualMissileRow* missile = RowOf(*own, played);
        const SpellVisualEffectNameRow* name = g_table<SpellVisualEffectNameRow>.Find(missile->effectNameId);
        std::shared_ptr<CM2Model> model = name && !OfCaster(*name) && !EffectModels::IsNamed(*name) ? NewerMissiles::Hold(caster, HeldAt(caster.Object(), visual, *missile), *name, FileOf(*name), played.seen) : nullptr;

        if (RunningNewerVisuals* box = model ? BoxOf(caster.Object(), true) : nullptr) {
            box->held.push_back({ spellId, missile, std::move(model) });
        }
    }
}

/// How many missiles a row sends: its motion may fly several at once, each its own way.
int32_t CountOf(const SpellVisualMissileRow* missile) {
    return missile && missile->missileMotionId ? MissileMotions::CountOf(static_cast<int32_t>(missile->missileMotionId)) : 1;
}

/// The effect that shows the model of a missile that leaves, for the caller to release; null when it cannot be shown, which is counted.
CEffect* ShowMissileModel(Unit caster, RunningNewerVisuals::Flight& flight) {
    const SpellVisualEffectNameRow* name = g_table<SpellVisualEffectNameRow>.Find(flight.missile->effectNameId);

    if (!name) {
        LeftOut(NewerVisuals::REASON_MISSILE_MODEL, flight.missile->effectNameId, "the model row of a missile");
        return nullptr;
    }

    NewerModel what;

    if (OfCaster(*name)) {
        what.model = ModelOfCaster(caster, *name, flight, &what.size);

        if (!what.model) {
            LeftOut(NewerVisuals::REASON_MISSILE_MODEL, name->id, "what the caster does not have, of the model row");
            return nullptr;
        }
    } else if (what.model = NewerMissiles::LetGo(flight.held); !what.model && !GiveModel(*name, what)) {
        s_counts.leftOut[NewerVisuals::REASON_MISSILE_MODEL]++;
        return nullptr;
    }

    what.name = name;
    what.seen = flight.seen;
    what.spellId = flight.spellId;
    what.callback = &CGObject_C::LoopEffectHandler;
    what.tag = flight.tag = s_nextTag++;

    if (!s_nextTag) {
        s_nextTag = 1;
    }

    CEffect* effect = new (SMemAlloc(sizeof(CEffect), __FILE__, __LINE__, 0)) CEffect();
    effect->AddNewerInWorld(caster.Object(), what, StartOf(flight), Heading(StartOf(flight), EndOf(flight)), WOWGUID());
    CoverModel(*effect, *name);
    s_counts.missiles++;
    return effect;
}

/**
 * Sends a missile that leaves: its model, its sound and the path it flies. One that is left out has the two others all the same: the script of
 * its motion may change its speed, and it arrives when it would have.
 *
 * @param index  which of the `count` missiles of its motion it is
 */
void ShowMissile(Unit caster, RunningNewerVisuals::Flight& flight, int32_t index, int32_t count) {
    const SpellVisualMissileRow& missile = *flight.missile;
    CEffect* const effect = flight.seen > 0.0f ? ShowMissileModel(caster, flight) : nullptr;

    if (!effect && flight.seen > 0.0f) {
        return;
    }

    const int32_t soundId = static_cast<int32_t>(missile.soundId);
    const bool sounds = soundId && HasSound(missile.soundId);
    const bool overGround = (missile.flags & SpellVisualMissileRow::FLAG_FOLLOWS_GROUND) != 0;

    if (missile.missileMotionId || sounds || overGround) {
        flight.led = std::make_shared<CMissile>();
        CMissile& led = *flight.led;
        led.m_caster = caster->m_obj->m_guid;
        led.m_targetGuid = ComesBack(flight) ? led.m_caster : flight.target;
        led.m_spellID = flight.spellId;
        led.m_speed = led.m_baseSpeed = (flight.to - flight.from).Mag() * 1000.0f / static_cast<float>(flight.duration);
        led.m_missileIndex = index;
        led.m_missileCount = count;
        led.m_soundKitID = sounds ? soundId : 0;

        if (effect) {
            led.m_scale = effect->NewerScale(1.0f, 1.0f);
            led.m_model = effect->m_model;
        }

        if (led.m_model) {
            led.m_model->m_refCount++;
        }

        led.SetGround(missile.followGroundHeight, missile.followGroundDropSpeed, static_cast<int32_t>(missile.followGroundApproach), missile.flags);
        led.StartLed(StartOf(flight), EndOf(flight), static_cast<int32_t>(missile.missileMotionId));

        const C44Matrix placed = led.MoveLed(EndOf(flight), 0.0f);

        if (effect && led.HasPath()) {
            effect->MoveInWorld(placed);
        }

        if (missile.missileMotionId && !led.HasMotion()) {
            s_counts.withoutMotion++;
        }
    }

    if (effect) {
        effect->Release();
    }

    if (sounds) {
        s_counts.sounds++;
    } else if (soundId) {
        LeftOut(NewerVisuals::REASON_SOUND_MISSING, missile.soundId, "the sound of a missile");
    }
}

/// How much of its way a missile has flown, 1 at its end.
float DoneOf(const RunningNewerVisuals::Flight& flight, uint32_t now) {
    return MissileMotions::DoneOf(now - flight.start, flight.ahead, flight.duration, flight.led && flight.led->HasNewerMotion());
}

/**
 * Sends the missiles of the visual from the caster, or from the target they bounce off, to one target, or to the place
 * when there is none. A missile flies at the speed of the spell, towards where its target is now. Without a box to keep
 * the flight in, and for a spell without speed, it arrives at once.
 *
 * @param plan  what the flight does for the cast, whom it follows, whom it strikes, the place when it follows nobody, and where it
 *              bounces off
 */
void Launch(Unit caster, const SpellVisualRow& visual, const SpellRec& spell, const RunningNewerVisuals::Flight& plan) {
    const std::span<const SpellVisualMissileRow* const> missiles = MissilesOf(visual.missileSetId);
    CGObject_C* target = ObjectOf(plan.target);
    RunningNewerVisuals* box = BoxOf(caster.Object(), true);
    const uint32_t now = OsGetAsyncTimeMs();

    for (size_t index = 0; index < std::max<size_t>(missiles.size(), 1); index++) {
        const SpellVisualMissileRow* const own = missiles.empty() ? nullptr : missiles[index];
        const Played played = own ? SpellDensity::OfMissile(*own, caster->m_obj->m_guid) : Played();
        const SpellVisualMissileRow* const missile = own ? RowOf(*own, played) : nullptr;
        RunningNewerVisuals::Flight flight = plan;
        flight.visual = &visual;
        flight.missile = missile;
        flight.seen = played.seen;
        flight.spellId = static_cast<uint32_t>(spell.m_ID);

        if (!flight.goesOn) {
            flight.from = LeavesFrom(caster.Object(), visual, missile);
        }

        // The caster still holds one that is left out only since: it goes with the end of the cast.
        if (missile && box && !flight.goesOn && !ComesBack(flight) && !played.IsLeftOut()) {
            flight.held = NewerMissiles::Take(*box, flight.spellId, *missile, flight.from);
        }

        if (target) {
            flight.to = LandsOn(target, missile);
        }

        flight.start = flight.last = now;
        flight.duration = spell.m_speed > 0.0f ? Milliseconds((flight.to - flight.from).Mag() / spell.m_speed) : 0;
        flight.leads = index == 0;

        const int32_t count = CountOf(missile);

        if (missile && box && flight.duration) {
            // The others of the same motion only fly beside the first.
            for (int32_t other = 1; other < count; other++) {
                RunningNewerVisuals::Flight beside = flight;
                beside.leads = false;
                beside.held.reset();
                ShowMissile(caster, beside, other, count);
                box->flights.push_back(std::move(beside));
            }

            ShowMissile(caster, flight, 0, count);
        }

        if (flight.leads && flight.flightOfCast) {
            NewerVisuals::Moment moment;
            moment.visual = &visual;
            moment.spellId = flight.spellId;
            moment.event = Event::EVENT_TRAVEL_START;
            moment.caster = caster->m_obj->m_guid;
            moment.target = flight.target;
            moment.hasPlace = true;
            moment.place = flight.to;
            NewerVisuals::Start(moment);
        }

        if (box && flight.duration) {
            box->flights.push_back(std::move(flight));
        } else {
            Arrive(caster.Object(), flight);
        }
    }
}

/// The spell flew to a target it missed: what the client says of it then, as when a 3.3.5 missile arrives. For a spell
/// without speed the packet of the cast said it.
void Missed(CGObject_C* caster, uint32_t spellId, const Struck& struck) {
    Unit target = UnitOf(ObjectOf(struck.guid));
    const SpellRec* spell = g_table<SpellRec>.Find(static_cast<int32_t>(spellId));

    if (!target || !spell || spell->m_speed == 0.0f) {
        return;
    }

    const MISS_REASON reason = static_cast<MISS_REASON>(struck.reason);

    if (!(spell->m_attributes & SPELL_ATTR0::SPELL_ATTR0_DO_NOT_LOG)) {
        Units::AddWorldText(target, caster->m_obj->m_guid, reason, spell, false);
        CGGameUI::ShowSpellMissFeedback(struck.guid, reason);
        UnitCombatLogSpellMissed(caster->m_obj->m_guid, struck.guid, spell->m_ID, reason, false, false, 0);
    }

    Units::PlayCombatSpellMissEffects(target, static_cast<uint32_t>(reason), caster->m_obj->m_guid);
}

void Arrive(CGObject_C* caster, const RunningNewerVisuals::Flight& flight) {
    if (flight.tag) {
        if (CEffect* model = Tagged(caster, flight.tag)) {
            caster->OnSpellEffectClear(model);
        }
    }

    if (!flight.leads) {
        return;
    }

    NewerVisuals::Moment moment;
    moment.visual = flight.visual;
    moment.spellId = flight.spellId;
    moment.caster = caster->m_obj->m_guid;
    moment.target = flight.target;
    moment.hasPlace = true;
    moment.place = flight.to;
    const SpellRec* const spell = g_table<SpellRec>.Find(static_cast<int32_t>(flight.spellId));

    if (flight.flightOfCast) {
        moment.event = Event::EVENT_TRAVEL_END;
        NewerVisuals::End(moment);
        NewerVisuals::Start(moment);
    }

    moment.event = Event::EVENT_IMPACT;
    moment.missile = flight.missile;
    moment.ofCast = flight.impactOfCast;

    if (!flight.target) {
        // The impact at the place, once, then the one on each of those who were hit there.
        NewerVisuals::End(moment);
        NewerVisuals::Start(moment);
        moment.ofCast = false;
    }

    for (const Struck& struck : flight.struck) {
        // An impact on a target that is gone has nobody to show on; the one at the place still shows.
        moment.target = struck.guid;
        moment.hasPlace = !ObjectOf(struck.guid);
        NewerVisuals::End(moment);

        if (struck.missed) {
            Missed(caster, flight.spellId, struck);
        }

        if (struck.reflected) {
            moment.target = moment.caster;
        }

        if (!struck.missed || struck.reflected) {
            NewerVisuals::Start(moment);
        }
    }

    // It goes past those who are gone since, as a 3.3.5 missile does.
    const auto next = std::ranges::find_if(flight.next, [](const Struck& one) { return ObjectOf(one.guid) != nullptr; });

    if (next != flight.next.end() && spell) {
        RunningNewerVisuals::Flight plan;
        const bool impact = !next->missed || next->reflected;
        plan.impactOfCast = impact && flight.impactLeft;
        plan.impactLeft = !impact && flight.impactLeft;
        plan.goesOn = true;
        plan.from = plan.to = flight.to;
        plan.target = next->guid;
        plan.struck = { *next };
        plan.next.assign(next + 1, flight.next.end());
        plan.ammoDisplayId = flight.ammoDisplayId;
        plan.ammoInventoryType = flight.ammoInventoryType;
        Launch(Unit::From(caster), *flight.visual, *spell, plan);
    }
}

NewerVisuals::Moment MomentOf(const SpellVisualRow* visual, uint32_t spellId, uint32_t event, WOWGUID caster, WOWGUID target) {
    NewerVisuals::Moment moment;
    moment.visual = visual;
    moment.spellId = spellId;
    moment.event = event;
    moment.caster = caster;
    moment.target = target;
    return moment;
}

// ---- Emotes.

/// The kit of an emote starts and ends as what an aura shows: on the unit, until it is ended.
const SpellVisualEventRow& EmoteEvent(uint32_t kitId) {
    SpellVisualEventRow& row = s_emoteEvents[kitId];
    row.kitId = static_cast<int32_t>(kitId);
    row.startEvent = Event::EVENT_AURA_START;
    row.endEvent = Event::EVENT_AURA_END;
    row.targetType = SpellVisualEventRow::TARGET_TARGET;
    return row;
}

/// Nobody casts an emote: it is always whole.
void StartOfEmote(CGObject_C* holder, const SpellVisualEventRow& row, const SpellVisualKitModelAttachRow* only) {
    NewerVisuals::Moment moment = MomentOf(nullptr, 0, Event::EVENT_AURA_START, holder->m_obj->m_guid, holder->m_obj->m_guid);
    moment.ofEmote = true;
    Where where;
    where.holder = holder;
    PlayKit(moment, row, only, KitOf(row), KitOf(row), where);
}

void EndOfEmote(CGObject_C* holder, const SpellVisualEventRow& row) {
    EndOn(holder, 0, WOWGUID(), [&row](const SpellVisualEventRow& started, bool) { return &started == &row; });

    if (RunningNewerVisuals* box = BoxOf(holder, false)) {
        std::erase_if(box->later, [&row](const RunningNewerVisuals::Later& later) { return later.event == &row; });
    }
}

const SpellVisualRow* OfCast(Unit caster, int32_t spellId) {
    const SpellRec* spell = spellId > 0 ? g_table<SpellRec>.Find(spellId) : nullptr;
    return spell ? ChosenVisuals::OfCast(caster->m_obj->m_guid, *spell) : nullptr;
}

/// What the aura in this place of the unit's list asks of the unit.
Asked AskedOfAura(Unit unit, uint32_t index) {
    Asked asked;
    const uint32_t spellId = unit.State().m_auras->m_handItemSpellIds[index];
    const SpellRec* spell = spellId ? g_table<SpellRec>.Find(static_cast<int32_t>(spellId)) : nullptr;

    if (!spell) {
        return asked;
    }

    const WOWGUID shown = unit.State().m_auras->m_shownCreators[index];
    const WOWGUID creator = shown ? shown : unit->m_obj->m_guid;
    const SpellVisualRow* visual = ChosenVisuals::OfAura(unit->m_obj->m_guid, *spell, creator);
    return visual ? InChain(unit, AskedByAura(unit, *visual, spellId, creator), Chain::AURA, spellId) : asked;
}

/// What an aura of this spell asks of the unit by its rows, whether the unit still has it or not.
Asked AskedByAura(Unit unit, const SpellVisualRow& visual, uint32_t spellId, WOWGUID caster) {
    Asked asked;
    const NewerVisuals::Moment moment = MomentOf(&visual, spellId, Event::EVENT_AURA_START, caster, unit->m_obj->m_guid);

    for (const SpellVisualEventRow* row : EventsOf(visual)) {
        Where where;

        if (HeldByAura(*row) && Concerns(moment, *row) && Resolve(moment, *row, where, false) && !where.inWorld && where.holder == unit.Object()) {
            AddAsked(static_cast<uint32_t>(row->kitId), asked);
        }
    }

    return Lasting(asked);
}

} // namespace

const char* NewerVisuals::ReasonName(Reason reason) {
    static const char* const NAMES[NUM_REASONS] = {
        "an event on a kind of target that is not known",
        "the object of an event is not there",
        "an event names a kit the table does not have",
        "a kit without any effect",
        "an effect of a type whose table the data does not have",
        "an effect of a type that is not known",
        "an effect names a row its table does not have",
        "the model of an item, of a look of creature or of what the caster has cannot be made",
        "the file of a model is not in the data",
        "the model of the object lacks the attachment",
        "a sound the data does not have",
        "a looped sound that nothing would end",
        "an animation the client does not have",
        "a kit of animations the data does not have",
        "an animation after another of its kit whose end is not known",
        "the bones a kit of animations moves",
        "an animation of a kit that starts by itself beside the others",
        "a pose whose end is not known",
        "a procedure",
        "a chain with nobody and no place to go to, or without a file",
        "a part of an effect of the camera whose numbers are not understood",
        "a missile without a model that can be shown",
        "an effect on the surface of a model",
    };
    return reason < NUM_REASONS ? NAMES[reason] : "";
}

const NewerVisuals::Counts& NewerVisuals::Counted() {
    return s_counts;
}

std::string NewerVisuals::Describe() {
    std::string text;
    char line[160];
    const auto add = [&](const char* what, uint32_t count) {
        if (count) {
            snprintf(line, sizeof(line), "%s: %u\n", what, count);
            text += line;
        }
    };
    add("kits started", s_counts.events);
    add("models shown", s_counts.models);
    add("sounds played", s_counts.sounds);
    add("chains shown", s_counts.chains);
    add("models over an area shown", s_counts.rains);
    add("animations played", s_counts.animations);
    add("shakes of the camera", s_counts.shakes);
    add("procedures shown", s_counts.procedures);
    add("effects on surfaces shown", s_counts.surfaces);
    add("missiles sent", s_counts.missiles);
    add("effects ended by a moment", s_counts.ended);
    add("starts and ends put off", s_counts.later);
    add("models placed without their positioner", s_counts.withoutPositioner);
    add("missiles flown without their motion", s_counts.withoutMotion);

    for (uint32_t reason = 0; reason < NUM_REASONS; reason++) {
        snprintf(line, sizeof(line), "left out, %s", ReasonName(static_cast<Reason>(reason)));
        add(line, s_counts.leftOut[reason]);
    }

    return text;
}

const SpellVisualRow* NewerVisuals::Find(int32_t visualId) {
    return visualId > 0 ? g_table<SpellVisualRow>.Find(static_cast<uint32_t>(visualId)) : nullptr;
}

bool NewerVisuals::ShowsLessBlood(const SpellRec& spell) {
    return ViolenceGetLevel() < VIOLENCELEVEL_HIGH && spell.m_spellVisualID[1];
}

const SpellVisualRow* NewerVisuals::Of(const SpellRec* spell) {
    return spell ? Find(spell->m_spellVisualID[ShowsLessBlood(*spell) ? 1 : 0]) : nullptr;
}

bool NewerVisuals::Plays(const SpellRec* spell) {
    return Of(spell) || (spell && !ShowsLessBlood(*spell) && std::ranges::any_of(spell->VisualChoices(), [](const SpellVisualChoice& choice) { return Find(choice.visual) != nullptr; }));
}

/// How long an event waits before its kit plays: its own delay, then that of the kit, drawn here once.
static uint32_t DelayOf(const SpellVisualEventRow& row, const Played& played) {
    const SpellVisualKitRow* kit = g_table<SpellVisualKitRow>.Find(played.rowId);
    return static_cast<uint32_t>(std::max(row.startMinOffsetMs, 0)) + (kit ? KitVariation::DrawDelay(*kit) : 0);
}

void NewerVisuals::Start(const Moment& moment) {
    if (!moment.visual) {
        return;
    }

    for (const SpellVisualEventRow* row : EventsOf(*moment.visual)) {
        if (row->startEvent != moment.event || !Concerns(moment, *row)) {
            continue;
        }

        const Played kit = SpellDensity::OfKit(static_cast<uint32_t>(row->kitId), moment.caster);

        if (const uint32_t delay = DelayOf(*row, kit); delay && PutOff(moment, *row, nullptr, kit, delay, false)) {
            continue;
        }

        StartRow(moment, *row, nullptr, kit);
    }
}

void NewerVisuals::End(const Moment& moment) {
    if (!moment.visual) {
        return;
    }

    const SpellVisualRow* visual = moment.visual;
    const Holders holders(moment);
    std::vector<const SpellVisualEventRow*> delayed;

    // An end that has its own delay comes later, for its row alone.
    for (const SpellVisualEventRow* row : EventsOf(*visual)) {
        if (row->endEvent == moment.event && row->endMinOffsetMs > 0 && !moment.failed && PutOff(moment, *row, nullptr, Played(), static_cast<uint32_t>(row->endMinOffsetMs), true)) {
            delayed.push_back(row);
        }
    }

    for (CGObject_C* holder : { holders.caster, holders.target }) {
        EndOn(holder, moment.spellId, moment.caster, [&](const SpellVisualEventRow& row, bool loopedSound) {
            return row.visualId == visual->id && std::find(delayed.begin(), delayed.end(), &row) == delayed.end() && Ends(row, moment.event, loopedSound, moment.failed);
        });

        // What waited to start and would end now never starts.
        if (RunningNewerVisuals* box = BoxOf(holder, false)) {
            std::erase_if(box->later, [&](const RunningNewerVisuals::Later& later) {
                return !later.end && later.spellId == moment.spellId && later.visual == visual && OwnerOf(*later.event, later.caster) == OwnerOf(*later.event, moment.caster) && Ends(*later.event, moment.event, true, moment.failed);
            });
        }
    }
}

void NewerVisuals::PrecastStart(Unit caster, const SpellRec* spell, WOWGUID target) {
    // A unit holds the missiles of one cast at a time.
    if (RunningNewerVisuals* box = BoxOf(caster.Object(), false)) {
        box->held.clear();
        // The chain of this cast takes over what the one before it showed, or the unit leaves it (UnitAnimKits::Update).
        for (Chain& chain : box->chains) {
            chain.gone = chain.gone || chain.of == Chain::CAST;
        }
    }

    if (const SpellVisualRow* visual = ChosenVisuals::StartCast(caster->m_obj->m_guid, *spell)) {
        const uint32_t spellId = static_cast<uint32_t>(spell->m_ID);
        Start(MomentOf(visual, spellId, Event::EVENT_PRECAST_START, caster->m_obj->m_guid, target));

        if (visual->flags & SpellVisualRow::FLAG_HOLDS_MISSILE) {
            HoldMissiles(caster, *visual, spellId);
        }
    }
}

void NewerVisuals::PrecastEnd(Unit caster, int32_t spellId, WOWGUID target, bool failed) {
    const SpellRec* spell = g_table<SpellRec>.Find(spellId);
    const SpellVisualRow* visual = OfCast(caster, spellId);

    if (!visual) {
        return;
    }

    if (failed) {
        ChosenVisuals::Failed(caster->m_obj->m_guid, *spell);
    }

    Moment moment = MomentOf(visual, static_cast<uint32_t>(spellId), Event::EVENT_PRECAST_END, caster->m_obj->m_guid, target);
    moment.failed = failed;

    // What the channel of the same spell shows by these rows ends with the channel.
    if (!ChannelsAsCast(caster.Object(), *visual, moment.spellId)) {
        End(moment);
    }

    if (!failed) {
        Start(moment);
    }

    if (RunningNewerVisuals* box = BoxOf(caster.Object(), false)) {
        NewerMissiles::EndHold(*box, moment.spellId, failed);
    }

    const Asked asked = AskedOfCaster(caster, spell, true);

    if (asked.held.id || asked.opening.id) {
        // What it held may be on the torso of who runs, or its file on its way.
        const bool channels = (asked.kitId || asked.closing.id) && ChannelsAsCast(caster.Object(), *visual, moment.spellId);

        if (channels || !LeaveHeld(caster, asked, Chain::CAST, moment.spellId)) {
            Units::UpdateBaseAnimation(caster, ANIM_PLAY_FLAGS::PLAY_NONE, ANIM_SELECTION_FLAGS::ALL);
        }
    }
}

void NewerVisuals::Go(Unit caster, const SpellRec* spell, const GoTargets& targets) {
    const SpellVisualRow* visual = ChosenVisuals::Go(caster->m_obj->m_guid, *spell);

    if (!visual) {
        return;
    }

    // Whom the client does not know has no part in it.
    std::vector<Struck> struck;

    for (uint32_t index = 0; index < targets.hitCount; index++) {
        if (ObjectOf(targets.hits[index])) {
            struck.push_back({ targets.hits[index] });
        }
    }

    for (uint32_t index = 0; index < targets.missCount; index++) {
        if (ObjectOf(targets.misses[index])) {
            const bool reflected = targets.missReasons[index] == MISS_REFLECTED && !targets.reflectResults[index] && !(spell->m_attributesExG & SPELL_ATTR7::SPELL_ATTR7_REFLECTION_ONLY_DEFENDS);
            struck.push_back({ targets.misses[index], true, reflected, targets.missReasons[index] });
        }
    }

    if (targets.missesFirst) {
        std::ranges::stable_partition(struck, &Struck::missed);
    }

    const uint32_t spellId = static_cast<uint32_t>(spell->m_ID);
    Moment cast = MomentOf(visual, spellId, Event::EVENT_CAST, caster->m_obj->m_guid, struck.empty() ? WOWGUID() : struck[0].guid);

    for (const Struck& one : struck) {
        cast.struck.push_back(one.guid);
    }

    cast.hasPlace = targets.hasPlace;
    cast.place = targets.place;
    cast.transport = targets.transport;
    End(cast);
    Start(cast);

    RunningNewerVisuals::Flight flight;
    flight.flightOfCast = true;
    flight.ammoDisplayId = targets.ammoDisplayId;
    flight.ammoInventoryType = targets.ammoInventoryType;

    if (targets.hasPlace) {
        // One flight to the place, and there the impact on all those who were hit.
        flight.to = targets.place;
        flight.impactOfCast = true;
        flight.struck = std::move(struck);
        Launch(caster, *visual, *spell, flight);
        return;
    }

    if (struck.empty()) {
        // Nothing was hit and nothing flies: what waited for the impact ends here.
        cast.event = Event::EVENT_IMPACT;
        End(cast);
        return;
    }

    // One goes from each to the next. Where nothing flies, all are reached at once.
    const bool bounces = (spell->m_attributesExD & SPELL_ATTR4::SPELL_ATTR4_BOUNCY_CHAIN_MISSILES) && spell->m_speed > 0.0f && !MissilesOf(visual->missileSetId).empty();
    bool impactOfCast = true;

    for (const Struck& one : struck) {
        const bool impact = !one.missed || one.reflected;
        flight.target = one.guid;
        flight.struck = { one };
        flight.impactOfCast = impact && impactOfCast;

        if (bounces) {
            flight.next.assign(struck.begin() + 1, struck.end());
            flight.impactLeft = !impact;
            Launch(caster, *visual, *spell, flight);
            break;
        }

        Launch(caster, *visual, *spell, flight);
        flight.flightOfCast = false;
        impactOfCast = impactOfCast && !impact;
    }
}

void NewerVisuals::AuraStart(Unit unit, const SpellRec* spell, WOWGUID caster, bool comes) {
    const WOWGUID bearer = unit->m_obj->m_guid;
    caster = caster ? caster : bearer;

    if (const SpellVisualRow* visual = ChosenVisuals::OfAura(bearer, *spell, caster)) {
        Moment moment = MomentOf(visual, static_cast<uint32_t>(spell->m_ID), Event::EVENT_AURA_START, caster, bearer);
        moment.auraComes = comes;
        Start(moment);
    }
}

void NewerVisuals::AuraEnd(Unit unit, const SpellRec* spell, WOWGUID caster, bool last) {
    const WOWGUID bearer = unit->m_obj->m_guid;
    caster = caster ? caster : bearer;

    if (const SpellVisualRow* visual = ChosenVisuals::OfAura(bearer, *spell, caster)) {
        const Moment moment = MomentOf(visual, static_cast<uint32_t>(spell->m_ID), Event::EVENT_AURA_END, caster, bearer);
        const std::vector<WOWGUID> others = GiversOf(unit, moment.spellId);
        // An aura of another caster may show another visual: what this one shows then ends with it.
        last = last || std::ranges::none_of(others, [&](WOWGUID other) { return ChosenVisuals::OfAura(bearer, *spell, other) == visual; });

        if (last) {
            End(moment);
        } else if (!HasAuraOf(unit, moment.spellId, moment.caster)) {
            EndChainsOfAura(unit.Object(), *visual, moment.spellId, moment.caster);
            ForgetWaitingOfAura(unit.Object(), *visual, moment.spellId, moment.caster);
        }

        Start(moment);

        if (last) {
            LeaveAnim(unit, EndChain(unit, AskedByAura(unit, *visual, moment.spellId, moment.caster), Chain::AURA, moment.spellId));
        }
    }

    if (last || !HasAuraOf(unit, static_cast<uint32_t>(spell->m_ID), caster)) {
        ChosenVisuals::EndAura(bearer, *spell, caster);
    }
}

void NewerVisuals::ChannelStart(Unit caster, const SpellRec* spell, WOWGUID target) {
    const SpellVisualRow* visual = OfChannel(caster, *spell);

    if (!visual) {
        return;
    }

    const uint32_t spellId = static_cast<uint32_t>(spell->m_ID);

    if (RunningNewerVisuals* box = BoxOf(caster.Object(), true)) {
        std::erase_if(box->channels, [&](const RunningNewerVisuals::Channel& channel) { return channel.spellId == spellId && !channel.over; });
        box->channels.push_back({ spellId, target, visual });
    }

    Start(MomentOf(visual, spellId, ChannelEventOf(*visual), caster->m_obj->m_guid, target));
}

void NewerVisuals::EndHeld(Unit unit, const SpellRec* spell, bool casting) {
    RunningNewerVisuals* const box = BoxOf(unit.Object(), false);
    const uint32_t spellId = static_cast<uint32_t>(spell->m_ID);
    const Chain::Of of = casting ? Chain::CAST : Chain::CHANNEL;
    const RunningNewerVisuals::Channel* const left = casting ? nullptr : ChannelOf(unit.Object(), spellId, true);
    Asked asked = left ? AskedByCast(left->visual, false) : AskedOfCaster(unit, spell, casting);

    if (left) {
        std::erase_if(box->channels, [](const RunningNewerVisuals::Channel& channel) { return channel.over; });
    }

    // The same spell again: its chain took over what the one before it showed.
    if (box && UnitAnimKits::Find(box->chains, of, spellId)) {
        std::erase_if(box->chains, [&](const Chain& chain) { return chain.gone && chain.of == of; });
        return;
    }

    // Another channel goes on: nothing closes.
    if (!casting && unit.Fields().unitChannelSpell) {
        asked.closing = AskedAnim();
    }

    LeaveHeld(unit, asked, of, spellId);
}

void NewerVisuals::ChannelEnd(Unit caster, int32_t spellId) {
    const SpellRec* const spell = spellId > 0 ? g_table<SpellRec>.Find(spellId) : nullptr;
    const SpellVisualRow* visual = spell ? OfChannel(caster, *spell) : nullptr;

    if (!visual) {
        return;
    }

    // The unit no longer says whom it channelled on: the box kept it.
    WOWGUID target{};

    if (RunningNewerVisuals* box = BoxOf(caster.Object(), false)) {
        for (RunningNewerVisuals::Channel& channel : box->channels) {
            if (channel.spellId == static_cast<uint32_t>(spellId) && !channel.over) {
                target = channel.target;
                channel.over = true;
            }
        }

        // The unit leaves what it shows once the next channel, if there is one, has started: EndHeld.
        if (Chain* const chain = UnitAnimKits::Find(box->chains, Chain::CHANNEL, static_cast<uint32_t>(spellId))) {
            chain->gone = true;
        }
    }

    const WOWGUID self = caster->m_obj->m_guid;
    Moment moment = MomentOf(visual, static_cast<uint32_t>(spellId), Event::EVENT_CHANNEL_END, self, target);
    End(moment);
    Start(moment);
    // Its aura on the caster went with it, unsaid.
    ChosenVisuals::EndAura(self, *spell, self);

    if (ChannelEventOf(*visual) == Event::EVENT_PRECAST_START) {
        // The rows that open at the end of the cast showed at that end already.
        moment.event = Event::EVENT_PRECAST_END;
        End(moment);
    }
}

void NewerVisuals::AreaStart(CGObject_C* area, const SpellRec* spell) {
    const WOWGUID caster = DynamicObject::From(area).Fields().m_caster;
    // The choice goes with the area: its caster may never come into sight, and then never leave it.
    const SpellVisualRow* visual = ChosenVisuals::OfAura(area->m_obj->m_guid, *spell, caster);

    if (!visual) {
        return;
    }

    if (EffectsOn(area, false)) {
        return;
    }

    Moment moment = MomentOf(visual, static_cast<uint32_t>(spell->m_ID), Event::EVENT_AREA_START, area->m_obj->m_guid, WOWGUID());
    moment.hasPlace = true;
    moment.place = area->GetPosition();
    Start(moment);
}

void NewerVisuals::AreaEnd(CGObject_C* area) {
    Gone(area);

    for (CEffect* effect = CEffect::FirstOrphan(); effect;) {
        CEffect* next = effect->m_next;

        if (effect->m_newerStarter == area->m_obj->m_guid) {
            if (effect->m_newerEvent && (!OneShot(*effect->m_newerEvent) || IsEndless(*effect))) {
                EndEffect(area, effect);
            } else {
                // It ends by itself, without the area.
                effect->m_newerStarter = WOWGUID();
            }
        }

        effect = next;
    }
}

bool NewerVisuals::CastingAnim(Unit unit, const SpellRec* spell, bool casting, AskedAnim* anim) {
    return Give(InChain(unit, AskedOfCaster(unit, spell, casting), casting ? Chain::CAST : Chain::CHANNEL, spell ? static_cast<uint32_t>(spell->m_ID) : 0).held, anim);
}

void NewerVisuals::AnimEnded(Unit unit, uint32_t sequenceId) {
    if (RunningNewerVisuals* const box = BoxOf(unit.Object(), false)) {
        UnitAnimKits::Ended(unit, box->chains, sequenceId);
    }
}

bool NewerVisuals::OpeningAnim(Unit unit, const SpellRec* spell, bool casting, AskedAnim* anim) {
    return Give(AskedOfCaster(unit, spell, casting).opening, anim);
}

bool NewerVisuals::AuraAnim(Unit unit, AskedAnim* anim) {
    if (g_table<SpellVisualAnimRow>.Rows().empty()) {
        return false;
    }

    for (uint32_t index = Units::GetAuraCount(unit); index-- > 0;) {
        const Asked asked = AskedOfAura(unit, index);
        const bool opens = asked.opening.id && unit.State().m_animation.m_openingAura == unit.State().m_auras->m_handItemSpellIds[index];

        const AskedAnim& now = opens ? asked.opening : asked.held;

        if (now.id && Units::ModelHasAnim(unit, now.id)) {
            *anim = now;
            return true;
        }
    }

    return false;
}

bool NewerVisuals::Asks(Unit unit, uint32_t sequenceId) {
    if (g_table<SpellVisualAnimRow>.Rows().empty()) {
        return false;
    }

    const auto is = [&](const Asked& asked) {
        const AnimKits::Segments segments = AnimKits::Of(asked.kitId);
        return (asked.opening.id && Units::IsPlayOf(unit, sequenceId, asked.opening.id)) || (asked.held.id && Units::IsPlayOf(unit, sequenceId, asked.held.id))
            || std::any_of(segments.begin(), segments.end(), [&](const AnimKitSegmentRow* row) { return row->animId > 0 && Units::IsPlayOf(unit, sequenceId, static_cast<uint32_t>(row->animId)); });
    };

    const SpellRec* const cast = g_table<SpellRec>.Find(unit.State().m_spells.m_castSpellId);

    if (const SpellRec* const spell = cast ? cast : g_table<SpellRec>.Find(unit.Fields().unitChannelSpell); spell && is(AskedOfCaster(unit, spell, cast != nullptr))) {
        return true;
    }

    for (uint32_t index = 0; index < Units::GetAuraCount(unit); index++) {
        if (is(AskedOfAura(unit, index))) {
            return true;
        }
    }

    return false;
}

RunningNewerVisuals::Emotes NewerVisuals::EmotesOf(Unit unit) {
    const RunningNewerVisuals* box = BoxOf(unit.Object(), false);
    return box ? box->emotes : RunningNewerVisuals::Emotes();
}

void NewerVisuals::ShowEmotes(Unit unit, const RunningNewerVisuals::Emotes& wanted) {
    CGObject_C* holder = unit.Object();
    RunningNewerVisuals* box = BoxOf(holder, !wanted.Nothing());

    if (!box) {
        return;
    }

    const RunningNewerVisuals::Emotes before = box->emotes;
    const bool again = before.model != wanted.model;
    box->emotes = wanted;

    for (const uint32_t kitId : { before.held, before.once == before.held ? 0 : before.once }) {
        if (kitId && (again || !wanted.Shows(kitId))) {
            EndOfEmote(holder, EmoteEvent(kitId));
        }
    }

    for (const uint32_t kitId : { wanted.held, wanted.once == wanted.held ? 0 : wanted.once }) {
        if (kitId && (again || !before.Shows(kitId))) {
            StartOfEmote(holder, EmoteEvent(kitId), nullptr);
        }
    }
}

bool NewerVisuals::KitAnim(uint32_t kitId, uint32_t* anim) {
    for (const SpellVisualKitEffectRow* effect : EffectsOf(kitId)) {
        const SpellVisualAnimRow* row = effect->effectType == SpellVisualKitEffectRow::TYPE_ANIMATION ? g_table<SpellVisualAnimRow>.Find(effect->effect) : nullptr;

        if (const uint32_t held = row ? AskedBy(*row, false).held.id : 0) {
            *anim = held;
            return true;
        }
    }

    return false;
}

void NewerVisuals::Tick() {
    if (s_active.empty()) {
        return;
    }

    const uint32_t now = OsGetAsyncTimeMs();
    std::vector<RunningNewerVisuals::Later> due;
    std::vector<RunningNewerVisuals::Flight> arrived;

    // What is done below may give a box to another object: the list grows at its end while it is walked.
    for (size_t index = 0; index < s_active.size();) {
        WOWGUID guid{};
        guid.m_guid = s_active[index];
        CGObject_C* holder = ObjectOf(guid);
        RunningNewerVisuals* box = BoxOf(holder, false);

        if (!box) {
            s_active.erase(s_active.begin() + static_cast<ptrdiff_t>(index));
            continue;
        }

        if (!box->chains.empty()) {
            if (Unit unit = UnitOf(holder)) {
                UnitAnimKits::Update(unit, box->chains);
            }
        }

        due.clear();
        arrived.clear();
        std::erase_if(box->held, [](const RunningNewerVisuals::Held& held) { return held.castOver; });
        std::erase_if(box->later, [&](const RunningNewerVisuals::Later& later) {
            if (static_cast<int32_t>(now - later.due) < 0) {
                return false;
            }

            due.push_back(later);
            return true;
        });

        for (RunningNewerVisuals::Flight& flight : box->flights) {
            if (CGObject_C* target = ObjectOf(flight.target)) {
                flight.to = LandsOn(target, flight.missile);
            }

            if (ComesBack(flight) && !flight.goesOn) {
                flight.from = LeavesFrom(holder, *flight.visual, flight.missile);
            }

            const float done = DoneOf(flight, now);
            CEffect* model = flight.tag ? Tagged(holder, flight.tag) : nullptr;
            bool onPath = false;

            if (flight.led) {
                const C44Matrix placed = flight.led->MoveLed(EndOf(flight), done);
                onPath = flight.led->HasPath();

                if (model && onPath) {
                    model->MoveInWorld(placed);
                }

                // The speed its script gives it counts from the next frame.
                flight.ahead += static_cast<float>(now - flight.last) * (flight.led->SpeedRate() - 1.0f);
                flight.last = now;
            }

            if (model && !onPath) {
                model->MoveInWorld(StartOf(flight) + (EndOf(flight) - StartOf(flight)) * done, Heading(StartOf(flight), EndOf(flight)));
            }

            flight.over = done >= 1.0f;

            if (flight.over) {
                arrived.push_back(flight);
            }
        }

        std::erase_if(box->flights, [](const RunningNewerVisuals::Flight& flight) { return flight.over; });

        for (const RunningNewerVisuals::Later& later : due) {
            if (!later.visual) {
                StartOfEmote(holder, *later.event, later.attach);
                continue;
            }

            Moment moment = MomentOf(later.visual, later.spellId, later.end ? later.event->endEvent : later.event->startEvent, later.caster, later.target);
            moment.struck = later.struck;
            moment.missile = later.missile;
            moment.hasPlace = later.hasPlace;
            moment.place = later.place;
            moment.transport = later.transport;

            if (later.end) {
                const Holders holders(moment);

                for (CGObject_C* on : { holders.caster, holders.target }) {
                    EndOn(on, later.spellId, later.caster, [&](const SpellVisualEventRow& row, bool) { return &row == later.event; });
                }
            } else {
                StartRow(moment, *later.event, later.attach, later.kit);
            }
        }

        for (const RunningNewerVisuals::Flight& flight : arrived) {
            Arrive(holder, flight);
        }

        // The box may have been given more to do just above.
        box = BoxOf(holder, false);

        if (box && box->HoldsNone()) {
            Ecs::BoxRelease(holder->m_entity, Ecs::BOX_NEWER_VISUALS);
            s_active.erase(s_active.begin() + static_cast<ptrdiff_t>(index));
            continue;
        }

        index++;
    }
}

void NewerVisuals::Gone(CGObject_C* object) {
    MaterialEffects::Gone(object);
    ChosenVisuals::Gone(object->m_obj->m_guid);
    AreaModels::End(object->m_obj->m_guid, [](const AreaModels::Origin&) { return true; });

    if (object->m_entity && Ecs::BoxOf(object->m_entity, Ecs::BOX_NEWER_VISUALS)) {
        Ecs::BoxRelease(object->m_entity, Ecs::BOX_NEWER_VISUALS);
        std::erase(s_active, object->m_obj->m_guid.m_guid);
    }
}

uint32_t NewerVisuals::EffectsOn(const CGObject_C* object, bool lasting) {
    uint32_t count = 0;
    const bool area = IsArea(object);

    for (const CEffect* effect = area ? CEffect::FirstOrphan() : object->m_effectList; effect; effect = effect->m_next) {
        if (!(effect->m_newerEvent || effect->m_newerName) || (effect->m_flags & CEffect::EFFECT_FLAGS::EFFECT_DESTROY_PENDING) || (area && effect->m_newerStarter != object->m_obj->m_guid)) {
            continue;
        }

        // A sound that does not loop ends with its file, a model of a one shot event with its animation.
        const bool sound = (effect->m_flags & CEffect::EFFECT_FLAGS::EFFECT_SOUND_ONLY) != 0;
        const bool ends = sound ? !IsLoopedSound(*effect) : (effect->m_flags & CEffect::EFFECT_FLAGS::EFFECT_CALLBACK_LIFETIME) != 0;

        if (!lasting || !ends) {
            count++;
        }
    }

    return count;
}

uint32_t NewerVisuals::Waiting() {
    return static_cast<uint32_t>(s_active.size());
}
