#include "game/spells/UnitAnimKits.h"

#include <algorithm>
#include <cmath>
#include "engine/models/M2Model.h"
#include "game/data/Tables.h"
#include "game/data/db2/AnimationRows.h"
#include "game/data/db2/Animations.h"
#include "game/entities/movement/Movement_C.h"
#include "game/entities/units/Types.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitAnimationKinds.h"
#include "game/entities/units/UnitAuras.h"
#include "game/entities/units/UnitCast.h"
#include "game/entities/units/UnitFrame.h"
#include "game/entities/units/UnitKeyBones.h"
#include "game/entities/units/UnitMotion.h"
#include "game/entities/units/UnitMount.h"
#include "game/entities/units/UnitWeapons.h"
#include "game/world/time/FrameTime.h"

namespace {

using namespace UnitAnimKits;
using Segment = AnimKitSegmentRow;

/// The rows of a configuration of bones.
std::span<const AnimKitBonesRow* const> BonesOf(uint32_t configId) {
    static std::vector<const AnimKitBonesRow*> s_bones;
    static const AnimKitBonesRow* s_madeFor = nullptr;
    const std::span<const AnimKitBonesRow> rows = g_table<AnimKitBonesRow>.Rows();

    if (s_madeFor != rows.data()) {
        s_madeFor = rows.data();
        s_bones.clear();
        s_bones.reserve(rows.size());

        for (const AnimKitBonesRow& row : rows) {
            s_bones.push_back(&row);
        }

        std::stable_sort(s_bones.begin(), s_bones.end(), [](const AnimKitBonesRow* left, const AnimKitBonesRow* right) { return left->configId < right->configId; });
    }

    const auto first = std::lower_bound(s_bones.begin(), s_bones.end(), configId, [](const AnimKitBonesRow* row, uint32_t id) { return row->configId < id; });
    const auto last = std::find_if(first, s_bones.end(), [&](const AnimKitBonesRow* row) { return row->configId != configId; });
    return { s_bones.data() + (first - s_bones.begin()), static_cast<size_t>(last - first) };
}

bool IsPose(const Segment& segment) {
    return std::fabs(segment.speed) < AskedAnim::POSE;
}

/// Whether the unit is in this animation of the chain.
bool IsIn(Unit unit, const Chain& chain, uint32_t anim) {
    return Units::IsHeldIn(unit, anim, chain.of == Chain::ONCE);
}

/// The stand, and what the data does not have: the unit is asked for nothing, and no end of an animation can be waited for.
bool AsksNothing(const Segment& segment) {
    return !AskedOf(segment).id;
}

bool IsReady(Unit unit) {
    return unit->m_worldModel && unit->m_worldModel->IsLoaded(0, 0) && (unit->m_modelFlags & OBJECT_MODEL_FLAGS::OBJECT_MODEL_FLAG_POST_INITED);
}

/// How long the unit takes for the animation of a segment; 0 when its model does not have it.
uint32_t LengthOf(Unit unit, const Segment& segment) {
    if (segment.animId < 0 || !unit->m_worldModel || !Units::ModelHasAnim(unit, static_cast<uint32_t>(segment.animId))) {
        return 0;
    }

    M2SequenceInfo info;
    info.Clear();
    unit->m_worldModel->GetSequenceInfo(unit->m_worldModel->ResolveSequenceFallback(Units::FormOf(unit, static_cast<uint32_t>(segment.animId))), 0, info);
    return info.m_duration;
}

/// Whether the cast, the channel or the aura of the chain is still there.
bool IsAsked(Unit unit, const Chain& chain) {
    switch (chain.of) {
        case Chain::CAST:
            return static_cast<uint32_t>(unit.State().m_spells.m_castSpellId) == chain.spellId;
        case Chain::CHANNEL:
            return static_cast<uint32_t>(unit.Fields().unitChannelSpell) == chain.spellId;
        case Chain::ONCE:
            return true;
        case Chain::AURA:
            break;
    }

    for (uint32_t index = 0; index < Units::GetAuraCount(unit); index++) {
        if (unit.State().m_auras->m_handItemSpellIds[index] == chain.spellId) {
            return true;
        }
    }

    return false;
}

/// Whether a kit that is played once is at its last segment, which then plays to the end of its animation by itself.
bool IsLastOfOnce(const Chain& chain, AnimKits::Segments segments) {
    const Segment& segment = *chain.segment;
    return chain.of == Chain::ONCE && segment.endCondition == Segment::END_WITH_ANIMATION && chain.plays <= 1 && !IsPose(segment) && !AnimKits::After(segment, segments);
}

void Start(Chain& chain, uint32_t at) {
    const Segment& segment = *chain.segment;
    const AnimKits::Segments segments = AnimKits::Of(chain.kitId);
    chain.waits = false;
    chain.changed = true;
    chain.seen = false;
    chain.started = at;
    chain.plays = segment.endCondition == Segment::END_WITH_ANIMATION ? std::max(segment.endConditionParam, 1u) : 1;
    chain.over = AnimKits::Rests(segment, segments) || IsLastOfOnce(chain, segments);
    std::erase_if(chain.starts, [&](const auto& start) { return start.first == segment.orderIndex; });
    chain.starts.emplace_back(segment.orderIndex, at);
}

void Enter(Chain& chain, const Segment& segment, uint32_t at, uint32_t delay) {
    chain.segment = &segment;

    if (delay) {
        chain.waits = true;
        chain.changed = true;
        chain.started = at + delay;
    } else {
        Start(chain, at);
    }
}

/// The segment is over: on to the next one. False when the chain stays: it would go round without anything seen, and without
/// any time.
bool Advance(Chain& chain, uint32_t at) {
    const AnimKits::Segments segments = AnimKits::Of(chain.kitId);

    if (const Segment* const next = AnimKits::After(*chain.segment, segments)) {
        Enter(chain, *next, at, next->startConditionDelay);
    } else if (const Segment* const loop = chain.of == Chain::ONCE ? nullptr : AnimKits::LoopOf(*chain.segment, segments)) {
        if (!chain.moved) {
            return false;
        }

        chain.moved = false;
        Enter(chain, *loop, at, 0);
    } else {
        chain.segment = nullptr;
        chain.over = true;
        chain.changed = true;
    }

    return true;
}

/// Whether the segment ends at a time, and when.
bool EndsAt(Unit unit, const Chain& chain, uint32_t* time) {
    const Segment& segment = *chain.segment;

    switch (segment.endCondition) {
        case Segment::END_AFTER_KIT_START:
            *time = chain.kitStart + segment.endConditionDelay;
            break;

        case Segment::END_AFTER_ITS_START:
            *time = chain.started + segment.endConditionDelay;
            break;

        case Segment::END_AFTER_START_OF: {
            const auto named = std::find_if(chain.starts.begin(), chain.starts.end(), [&](const auto& start) { return start.first == segment.endConditionParam; });

            if (named == chain.starts.end()) {
                return false;
            }

            *time = named->second + segment.endConditionDelay;
            break;
        }

        default:
            if (!IsReady(unit)) {
                return false;
            }

            if (IsPose(segment)) {
                *time = chain.started + LengthOf(unit, segment);
            } else if (AsksNothing(segment)) {
                *time = chain.started + static_cast<uint32_t>(static_cast<float>(LengthOf(unit, segment)) / std::fabs(segment.speed)) * chain.plays;
            } else {
                return false;
            }

            break;
    }

    // Not before it started.
    if (static_cast<int32_t>(*time - chain.started) < 0) {
        *time = chain.started;
    }

    return true;
}

/// Whether the unit has left the animation of a segment that ends with it, or cannot come to it.
bool IsPassed(Unit unit, Chain& chain) {
    if (chain.segment->endCondition != Segment::END_WITH_ANIMATION || IsPose(*chain.segment) || !IsReady(unit)) {
        return false;
    }

    if (IsIn(unit, chain, static_cast<uint32_t>(chain.segment->animId))) {
        chain.seen = true;
        return false;
    }

    chain.moved = chain.moved || chain.seen;

    if (chain.seen || chain.of == Chain::AURA || chain.of == Chain::ONCE) {
        return true;
    }

    return Units::Mount(unit).m_model || !Units::ModelHasAnim(unit, static_cast<uint32_t>(chain.segment->animId));
}

/// Whether the unit does something else than what a kit that is played once has it do: it died, casts, has a swing to do, or is
/// in another animation than when the kit last had it do something. Who only stands or goes came to the end of an animation before
/// the time of its segment.
bool IsTaken(Unit unit, Chain& chain) {
    if (chain.of != Chain::ONCE) {
        return false;
    }

    if (Units::IsDeadOrAttachmentDying(unit)) {
        return true;
    }

    const UnitSpells& spells = unit.State().m_spells;

    if (spells.m_castSpellId && (spells.m_castSpellId != chain.castId || spells.m_castCount != chain.castCount)) {
        return true;
    }

    chain.castId = spells.m_castSpellId;
    const int32_t swing = unit.State().m_animation.m_meleeAttackAnimId;

    if (!chain.paused && swing != INVALID_ANIMATION && swing != chain.swing) {
        return true;
    }

    if (chain.changed || (chain.shownId && IsIn(unit, chain, chain.shownId))) {
        return false;
    }

    const uint32_t action = Units::GetCurrentTorsoAnimId(unit);

    if (action == ANIM_STAND || IsLocomotionAnimId(action) || IsWeaponReadyAnim(action) || Units::IsWoundAnim(static_cast<int32_t>(action))) {
        chain.met = INVALID_ANIMATION;
        return false;
    }

    return action != chain.met;
}

/// What the unit does once told of a segment: IsTaken compares with it.
void Meet(Unit unit, Chain& chain) {
    chain.seen = chain.shownId && IsIn(unit, chain, chain.shownId);
    chain.met = chain.seen ? static_cast<uint32_t>(INVALID_ANIMATION) : Units::GetCurrentTorsoAnimId(unit);
    chain.swing = unit.State().m_animation.m_meleeAttackAnimId;
}

/// The animation of a cast that went is not kept any more, when it is this one.
bool LetGo(Unit unit, uint32_t anim) {
    int32_t& kept = unit.State().m_animation.m_specialIdleAnim;

    if (!anim || kept == INVALID_ANIMATION || kept != static_cast<int32_t>(Units::WeaponForm(unit, anim))) {
        return false;
    }

    kept = INVALID_ANIMATION;
    return true;
}

/// The unit goes on without the rest of a kit that is played once.
void Drop(Unit unit, Chains& chains, size_t index) {
    const uint32_t shown = chains[index].shownId;
    const bool kept = chains[index].keeps;
    chains.erase(chains.begin() + static_cast<ptrdiff_t>(index));
    const bool frees = kept && LetGo(unit, shown);

    if (shown && Units::IsHeldIn(unit, shown, true)) {
        Units::EndHeldAnimation(unit, shown, true);
    } else if (frees && !Units::IsDeadOrAttachmentDying(unit)) {
        // The cast that came could not have the unit while the other was kept.
        Units::UpdateBaseAnimation(unit, ANIM_PLAY_FLAGS::PLAY_NONE, ANIM_SELECTION_FLAGS::ALL);
    }
}

/// Puts the times of the kit off by how long its segment has waited for a swing.
void PutOff(Chain& chain, uint32_t now) {
    const uint32_t waited = now - chain.pausedAt;
    chain.pausedAt = now;
    chain.kitStart += waited;
    chain.started += waited;

    for (auto& start : chain.starts) {
        start.second += waited;
    }
}

void Run(Unit unit, Chain& chain, uint32_t now) {
    const size_t most = AnimKits::Of(chain.kitId).size();

    for (size_t passed = 0; !chain.over && !chain.stays; passed++) {
        const bool late = passed > most;

        if (chain.waits) {
            if (static_cast<int32_t>(now - chain.started) < 0) {
                return;
            }

            Start(chain, chain.started);
            continue;
        }

        if (uint32_t end; EndsAt(unit, chain, &end)) {
            if (static_cast<int32_t>(now - end) < 0) {
                return;
            }

            // Rounds nobody saw, while the client stood still, are not all gone through.
            if (late) {
                chain.started = now;
                return;
            }

            chain.moved = chain.moved || end != chain.started;
            chain.stays = !Advance(chain, end);
            continue;
        }

        if (chain.changed || late || !IsPassed(unit, chain) || !Advance(chain, now)) {
            return;
        }
    }
}

/// The unit leaves what a chain that is gone had it in, or goes on with it as the cast or the channel of now asks.
void LeaveToCast(Unit unit, const Chains& chains, uint32_t shown, const AskedAnim& was) {
    uint32_t anim = 0;
    AskedAnim next;

    if (!shown || !Units::GetSpellVisualKitAnim(unit, &anim, nullptr, &next) || next.id != shown) {
        Leave(unit, chains, shown);
    } else if (next.speed != was.speed) {
        Units::PlayAgain(unit, shown, next);
    }
}

/// Tell, for a kit that is played once: nothing asks for its animations again, each is played. The last one is the unit's own
/// from there: the kit is dropped.
void TellOnce(Unit unit, Chains& chains, size_t index) {
    const bool last = chains[index].over;
    AskedAnim now = Now(chains[index]);
    now.lasts = false;
    now.ofKit = !last;

    if (!IsReady(unit)) {
        // As for one that has no kit, the model plays it when it is there.
        if (last) {
            Units::PlayAnimationOfVisual(unit, now, chains[index].keeps);
            chains.erase(chains.begin() + static_cast<ptrdiff_t>(index));
        }

        return;
    }

    if (now.id) {
        Units::DrawRangedWeapon(unit, now.ranged);

        // A model without it goes on with what it does, and does not stand for it.
        if (!Units::ModelHasAnim(unit, now.id)) {
            now = AskedAnim();
        } else if (Units::MustLetSwingEnd(unit, now.id)) {
            Chain& waiting = chains[index];
            waiting.pausedAt = waiting.paused ? waiting.pausedAt : FrameTime::s_curTimeMs;
            waiting.paused = true;
            return;
        }
    }

    const uint32_t before = chains[index].shownId;
    const bool keeps = chains[index].keeps;
    chains[index].paused = false;
    chains[index].changed = false;
    chains[index].shownId = now.id;

    if (last) {
        // A pose has no end: it goes on from its place.
        now.speed = now.speed == AskedAnim::POSE ? 1.0f : now.speed;
        chains.erase(chains.begin() + static_cast<ptrdiff_t>(index));
    }

    if (now.id && Units::IsHeldIn(unit, before, true) && Units::FormOf(unit, now.id) == Units::FormOf(unit, before)) {
        Units::PlayAgain(unit, before, now, true);
    } else {
        if (now.id) {
            Units::PlayAnimationOfVisual(unit, now, keeps);
        } else if (keeps) {
            LetGo(unit, before);
        }

        if (before != now.id) {
            Units::EndHeldAnimation(unit, before, true);
        }
    }

    if (!last) {
        Meet(unit, chains[index]);
    }
}

/// The unit shows what the chain asks now. One that is over is dropped first: the rows say what is held from here.
void Tell(Unit unit, Chains& chains, size_t index) {
    if (chains[index].of == Chain::ONCE) {
        TellOnce(unit, chains, index);
        return;
    }

    Chain& chain = chains[index];
    const AskedAnim now = Now(chain);
    const uint32_t before = chain.shownId;
    const bool ofAura = chain.of == Chain::AURA;
    chain.changed = false;
    chain.shownId = now.id;

    if (chain.over) {
        chains.erase(chains.begin() + static_cast<ptrdiff_t>(index));
    }

    if (before && now.id && Units::IsHeldIn(unit, before) && Units::FormOf(unit, now.id) == Units::FormOf(unit, before)) {
        Units::PlayAgain(unit, before, now);
        return;
    }

    if (before) {
        Units::EndHeldAnimation(unit, before);
    }

    if (ofAura) {
        Units::UpdateAuraAnimation(unit);
    } else {
        Units::UpdateBaseAnimation(unit, ANIM_PLAY_FLAGS::PLAY_NONE, ANIM_SELECTION_FLAGS::ALL);
    }
}

} // namespace

AskedAnim UnitAnimKits::AskedOf(const AnimKitSegmentRow& segment) {
    AskedAnim anim;

    if (segment.animId <= 0 || !Animations::Find(static_cast<uint32_t>(segment.animId))) {
        return anim;
    }

    // It takes the whole body when it moves the full body alone, and leaves the legs when it moves other bones alone. One that
    // has the full body and a part of it moves each with a rank of its own: there, and where the bones are not known, the
    // animation says it, as for one a row names itself.
    anim.id = static_cast<uint32_t>(segment.animId);
    anim.whole = !IsUpperBodyAnim(anim.id);
    anim.time = segment.startTime;
    anim.speed = IsPose(segment) ? AskedAnim::POSE : segment.speed;

    // One of the kit says for all of it which weapon it is made with: an attack alone goes by the one in hand.
    for (const AnimKitSegmentRow* const other : AnimKits::Of(segment.kitId)) {
        anim.ranged |= other->animId > 0 ? Animations::RangedWeaponsOf(static_cast<uint32_t>(other->animId)) : Animations::RANGED_NONE;
    }

    const std::span<const AnimKitBonesRow* const> bones = BonesOf(segment.configId);
    const auto full = std::count_if(bones.begin(), bones.end(), [](const AnimKitBonesRow* row) { return row->boneSet == AnimKitBonesRow::FULL_BODY; });

    if (!bones.empty() && (!full || full == static_cast<ptrdiff_t>(bones.size()))) {
        anim.whole = full != 0;
    }

    return anim;
}

bool UnitAnimKits::HasBones(const AnimKitSegmentRow& segment) {
    return !BonesOf(segment.configId).empty();
}

UnitAnimKits::Chain* UnitAnimKits::Find(Chains& chains, Chain::Of of, uint32_t spellId) {
    const auto found = std::find_if(chains.begin(), chains.end(), [&](const Chain& chain) { return !chain.gone && chain.of == of && chain.spellId == spellId; });
    return found != chains.end() ? &*found : nullptr;
}

AskedAnim UnitAnimKits::Now(const Chain& chain) {
    AskedAnim anim;

    if (chain.segment && !chain.waits) {
        anim = AskedOf(*chain.segment);
        anim.lasts = true;
    }

    return anim;
}

void UnitAnimKits::Begin(Unit unit, Chains& chains, Chain::Of of, uint32_t spellId, uint32_t kitId, bool opens, bool keeps) {
    const AnimKits::Segments segments = AnimKits::Of(kitId);
    const AnimKits::Path path = AnimKits::PathOf(segments);
    const uint32_t now = FrameTime::s_curTimeMs;
    Chain chain;
    chain.of = of;
    chain.spellId = spellId;
    chain.kitId = kitId;
    chain.kitStart = now;
    chain.keeps = keeps;
    chain.castId = unit.State().m_spells.m_castSpellId;
    chain.castCount = unit.State().m_spells.m_castCount;

    if (const Chain* const before = Find(chains, of, spellId)) {
        // Another row of the same moment asks for the kit too.
        if (before->kitId == kitId && before->kitStart == now) {
            return;
        }

        chain.shownId = before->shownId;
        std::erase_if(chains, [before](const Chain& other) { return &other == before; });
    }

    // What the cast or the channel before this one left goes over into it.
    for (Chain& left : chains) {
        if (left.gone && left.of == of && left.shownId) {
            chain.shownId = left.shownId;
            left.shownId = 0;
        }
    }

    const Segment* const first = opens ? path.last ? segments[0] : nullptr : path.last && !path.rests ? AnimKits::LoopOf(*path.last, segments) : nullptr;

    if (first) {
        Enter(chain, *first, now, opens ? first->startConditionDelay : 0);
    } else {
        chain.over = true;
    }

    chains.push_back(std::move(chain));
    Tell(unit, chains, chains.size() - 1);
}

void UnitAnimKits::Leave(Unit unit, const Chains& chains, uint32_t anim) {
    if (anim && std::none_of(chains.begin(), chains.end(), [&](const Chain& chain) { return !chain.gone && Now(chain).id == anim; })) {
        Units::EndHeldAnimation(unit, anim);
    }
}

void UnitAnimKits::Ended(Unit unit, Chains& chains, uint32_t sequenceId) {
    const uint32_t now = FrameTime::s_curTimeMs;

    for (Chain& chain : chains) {
        if (chain.gone || chain.over || chain.waits || chain.changed || chain.started == now || !chain.segment || IsPose(*chain.segment)) {
            continue;
        }

        // Until its time, what is asked again at each end of its animation is not of a kit that is played once.
        const bool again = chain.segment->endCondition != Segment::END_WITH_ANIMATION;

        if (again && chain.of != Chain::ONCE) {
            continue;
        }

        const uint32_t anim = static_cast<uint32_t>(chain.segment->animId);

        if (!IsIn(unit, chain, anim) || !Units::IsPlayOf(unit, sequenceId, anim)) {
            continue;
        }

        chain.moved = true;

        if (again) {
            chain.changed = true;
        } else if (chain.plays > 1) {
            chain.plays--;
            chain.changed = true;
        } else {
            Advance(chain, now);
        }
    }
}

void UnitAnimKits::Update(Unit unit, Chains& chains) {
    const uint32_t now = FrameTime::s_curTimeMs;

    for (size_t index = 0; index < chains.size();) {
        if (chains[index].gone || !IsAsked(unit, chains[index])) {
            const uint32_t shown = chains[index].shownId;
            const AskedAnim was = Now(chains[index]);
            chains.erase(chains.begin() + static_cast<ptrdiff_t>(index));
            LeaveToCast(unit, chains, shown, was);
            continue;
        }

        if (IsTaken(unit, chains[index])) {
            Drop(unit, chains, index);
            continue;
        }

        if (chains[index].paused) {
            PutOff(chains[index], now);
        } else {
            Run(unit, chains[index], now);
        }

        const size_t before = chains.size();

        if (chains[index].changed) {
            Tell(unit, chains, index);
        }

        index += chains.size() == before;
    }
}

bool UnitAnimKits::Close(Unit unit, const AskedAnim& held, const AskedAnim& closing) {
    // A pose has no end.
    if (!held.id || !closing.id || closing.speed == AskedAnim::POSE || !IsReady(unit) || !Units::IsHeldIn(unit, held.id) || !Units::ModelHasAnim(unit, closing.id)) {
        return false;
    }

    if (Units::Mount(unit).m_model || Units::IsDeadOrAttachmentDying(unit) || unit.State().m_animation.m_specialIdleAnim != INVALID_ANIMATION) {
        return false;
    }

    // Who goes already goes on with the legs.
    if (closing.whole && (unit.State().m_movement->m_flags & MOVEMENTFLAG_HORIZONTAL_MOVE_MASK)) {
        return false;
    }

    if (Units::FormOf(unit, held.id) == Units::FormOf(unit, closing.id)) {
        Units::PlayAgain(unit, held.id, closing);
    } else {
        Units::PlayBaseAnimation(unit, closing.id, ANIM_PLAY_FLAGS::PLAY_NONE, &closing);
    }

    const auto& started = unit.State().m_animation.m_started;

    if (std::none_of(std::begin(started), std::end(started), [&](const StartedAnim& anim) { return anim.asked == closing.id && !anim.lasts; })) {
        return false;
    }

    // Kept to its end, as the animation of a cast that went is.
    unit.State().m_animation.m_specialIdleAnim = static_cast<int32_t>(Units::WeaponForm(unit, closing.id));
    return true;
}
