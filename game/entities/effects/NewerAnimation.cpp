#include "game/entities/effects/NewerAnimation.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <unordered_map>
#include <vector>
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "game/data/Tables.h"
#include "game/data/db2/AnimationRows.h"
#include "game/data/db2/SpellVisualRows.h"
#include "game/entities/effects/Effect_C.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/units/UnitAnimation.h"
#include "game/entities/units/UnitAnimationKinds.h"
#include "game/spells/AnimKits.h"

namespace {

using Segment = AnimKitSegmentRow;

/// The three animations a row names, as the segments of a kit.
struct Named {
    std::vector<Segment> rows;
    std::vector<const Segment*> segments;
};

Segment& Add(Named& named, int32_t anim) {
    Segment segment;
    segment.orderIndex = static_cast<uint32_t>(named.rows.size());
    segment.animId = anim;
    segment.startCondition = named.rows.empty() ? 0 : Segment::START_AFTER_SEGMENT;
    segment.startConditionParam = named.rows.empty() ? 0 : segment.orderIndex - 1;
    segment.endCondition = Segment::END_WITH_ANIMATION;
    named.rows.push_back(segment);
    return named.rows.back();
}

AnimKits::Segments NamedBy(const SpellVisualKitModelAttachRow& attach) {
    static std::unordered_map<uint32_t, Named> s_named;
    static const SpellVisualKitModelAttachRow* s_madeFor = nullptr;

    if (attach.startAnimId < 0 && attach.animId < 0) {
        return {};
    }

    if (s_madeFor != g_table<SpellVisualKitModelAttachRow>.Rows().data()) {
        s_madeFor = g_table<SpellVisualKitModelAttachRow>.Rows().data();
        s_named.clear();
    }

    Named& named = s_named[attach.id];

    if (named.rows.empty()) {
        named.rows.reserve(3);

        if (attach.startAnimId >= 0) {
            Add(named, attach.startAnimId);
        }

        // One that is held and ends with the same animation has no other than its end.
        if (attach.animId >= 0 && attach.animId != attach.endAnimId) {
            Add(named, attach.animId).endCondition = Segment::END_WITH_KIT;
        } else if (attach.animId < 0) {
            named.rows.back().endCondition = Segment::END_WITH_KIT;
        }

        if (attach.endAnimId >= 0) {
            Add(named, attach.endAnimId);
        }

        for (const Segment& row : named.rows) {
            named.segments.push_back(&row);
        }
    }

    return named.segments;
}

AnimKits::Segments SegmentsOf(const CEffect& effect) {
    if (!effect.m_newerAttach) {
        return {};
    }

    const AnimKits::Segments kit = AnimKits::Of(effect.m_newerAttach->animKitId);
    return kit.empty() ? NamedBy(*effect.m_newerAttach) : kit;
}

/// An effect that plays once, or the end of one that lasted.
bool Once(const CEffect& effect) {
    return effect.m_newerAnimation.ends || (effect.m_flags & CEffect::EFFECT_FLAGS::EFFECT_CALLBACK_LIFETIME);
}

bool IsPose(const Segment& segment) {
    return std::fabs(segment.speed) < AskedAnim::POSE;
}

/// Whether what plays is the animation of the segment, or the one the model has in its place.
bool IsPlayOf(CM2Model& model, uint32_t sequenceId, const Segment& segment) {
    const uint32_t asked = static_cast<uint32_t>(segment.animId);
    return sequenceId == asked || sequenceId == model.ResolveSequenceFallback(asked);
}

uint32_t LengthOf(CM2Model& model, const Segment& segment) {
    M2SequenceInfo info;
    info.Clear();
    model.GetSequenceInfo(model.ResolveSequenceFallback(static_cast<uint32_t>(segment.animId)), 0, info);
    return info.m_duration;
}

void Play(CEffect& effect, const Segment& segment, bool fromItsTime) {
    AskedAnim asked;
    asked.id = static_cast<uint32_t>(segment.animId);
    asked.time = fromItsTime ? segment.startTime : 0;
    asked.speed = IsPose(segment) ? AskedAnim::POSE : segment.speed;
    CM2Model* model = effect.m_model;
    model->SetBoneSequence(M2_KEY_BONE_NONE, asked.id, M2_RANDOM_VARIATION, Units::StartOf(model, model->ResolveSequenceFallback(asked.id), asked), asked.speed, 1, 1);
}

void Enter(CEffect& effect, const Segment& segment) {
    NewerAnimation& state = effect.m_newerAnimation;
    state.segment = &segment;
    state.started = effect.m_model->m_scene->m_time;
    state.plays = segment.endCondition == Segment::END_WITH_ANIMATION ? std::max(segment.endConditionParam, 1u) : 1;
    Play(effect, segment, true);
}

/// Whether the segment ends at a time, and when.
bool EndsAt(const CEffect& effect, uint32_t* time) {
    const NewerAnimation& state = effect.m_newerAnimation;
    const Segment& segment = *state.segment;

    switch (segment.endCondition) {
        case Segment::END_AFTER_KIT_START:
            *time = state.kitStart + segment.endConditionDelay;
            return true;

        case Segment::END_AFTER_ITS_START:
            *time = state.started + segment.endConditionDelay;
            return true;

        case Segment::END_AFTER_START_OF:
            // Of itself, in the data. The start of another is not kept.
            if (segment.endConditionParam == segment.orderIndex) {
                *time = state.started + segment.endConditionDelay;
                return true;
            }

            [[fallthrough]];

        default:
            // A pose of what plays once is held for as long as its animation is.
            *time = state.started + (IsPose(segment) ? LengthOf(*effect.m_model, segment) : 0);
            return IsPose(segment) && Once(effect);
    }
}

/// A segment of the kit that starts by itself at a time, and has not yet.
const Segment* Waiting(const CEffect& effect) {
    const NewerAnimation& state = effect.m_newerAnimation;

    for (const Segment* next : SegmentsOf(effect)) {
        if (next->startCondition == Segment::START_WITH_KIT && next->startConditionDelay && !state.ends && (!state.segment || next->orderIndex > state.segment->orderIndex)) {
            return next;
        }
    }

    return nullptr;
}

/// The kit has nothing more to play. The effect may be gone after this.
void Over(CEffect& effect) {
    NewerAnimation& state = effect.m_newerAnimation;
    CM2Model* model = effect.m_model;

    if (state.ends || state.segment->animId == static_cast<int32_t>(ANIM_EFFECT_DECAY)) {
        state.runs = false;

        // Cut at a time too: what loops would start again before the last particles are gone.
        if (!IsPose(*state.segment)) {
            model->HoldSequenceEnd(M2_KEY_BONE_NONE);
        }

        effect.MoveToDestroyList();
        return;
    }

    if (Once(effect) || model->HasSequence(ANIM_EFFECT_HOLD)) {
        // It decays or holds as any other, unless it is one that loops.
        if (state.usual && state.usual != &CGObject_C::LoopEffectHandler) {
            state.runs = false;
            model->SetSequenceCallback(state.usual, std::bit_cast<uintptr_t>(&effect));
            state.usual(model, M2_KEY_BONE_NONE, static_cast<uint32_t>(state.segment->animId), 0, model->m_scene->m_time, std::bit_cast<uintptr_t>(&effect));
            return;
        }
    }

    // One that lasts and has nothing to hold goes on with its last animation, at the speed the kit gives it. Under an
    // aura, or cut at a time, one that does not loop stays at its end.
    if (state.usual != &CGObject_C::AuraEffectHandler && state.segment->endCondition == Segment::END_WITH_ANIMATION) {
        Enter(effect, *state.segment);
    } else {
        state.runs = false;
        model->SetSequenceCallback(nullptr, 0);
    }
}

void Next(CEffect& effect) {
    NewerAnimation& state = effect.m_newerAnimation;
    const Segment& segment = *state.segment;
    const AnimKits::Segments segments = SegmentsOf(effect);
    const Segment* next = AnimKits::After(segment, segments);

    // The model stands in for no animation it lacks: it goes on as it would without the segment. What follows one that
    // lasts as long as the kit waits for the end all the same.
    while (next && !effect.m_model->HasSequence(static_cast<uint32_t>(next->animId))) {
        next = next->endCondition == Segment::END_WITH_KIT && !Once(effect) ? nullptr : AnimKits::After(*next, segments);
    }

    if (!next && segment.loopToSegment != Segment::NO_SEGMENT && !Once(effect)) {
        const auto loop = std::find_if(segments.begin(), segments.end(), [&](const Segment* row) { return static_cast<int32_t>(row->orderIndex) == segment.loopToSegment; });
        next = loop != segments.end() ? *loop : nullptr;
    }

    if (next) {
        Enter(effect, *next);
    } else if (!Waiting(effect)) {
        Over(effect);
    }
}

void OnSequenceEnd(CM2Model*, uint32_t, uint32_t sequenceId, int32_t interrupted, uint32_t, uint64_t param) {
    CEffect* const effect = std::bit_cast<CEffect*>(static_cast<uintptr_t>(param));

    if (interrupted || !effect || !effect->m_model || !effect->m_newerAnimation.runs || !effect->m_newerAnimation.segment) {
        return;
    }

    NewerAnimation& state = effect->m_newerAnimation;
    const Segment& segment = *state.segment;
    uint32_t time;

    if (!IsPlayOf(*effect->m_model, sequenceId, segment) || EndsAt(*effect, &time)) {
        return;
    }

    if (segment.endCondition == Segment::END_WITH_KIT && !Once(*effect)) {
        Play(*effect, segment, false);
    } else if (state.plays > 1) {
        state.plays--;
        Play(*effect, segment, false);
    } else {
        Next(*effect);
    }
}

} // namespace

bool NewerAnimations::Start(CEffect& effect) {
    NewerAnimation& state = effect.m_newerAnimation;
    const AnimKits::Segments segments = SegmentsOf(effect);
    CM2Model* const model = effect.m_model;

    if (segments.empty() || !model) {
        return false;
    }

    for (const Segment* segment : segments) {
        if (segment->animId < 0 || ((segment->flags & Segment::NO_KIT_WITHOUT_ITS_ANIMATION) && !model->HasSequence(static_cast<uint32_t>(segment->animId)))) {
            return false;
        }
    }

    state.kitStart = model->m_scene->m_time;
    state.runs = true;
    model->SetSequenceCallback(&OnSequenceEnd, std::bit_cast<uintptr_t>(&effect));

    if (segments[0]->startConditionDelay) {
        // Until it starts the model stands.
        model->SetBoneSequence(M2_KEY_BONE_NONE, ANIM_EFFECT_STAND, M2_RANDOM_VARIATION, 0, 1.0f, 1, 1);
    } else {
        Enter(effect, *segments[0]);
    }

    return true;
}

void NewerAnimations::Update(CEffect& effect) {
    const NewerAnimation& state = effect.m_newerAnimation;

    if (!state.runs || !effect.m_model || (effect.m_flags & CEffect::EFFECT_FLAGS::EFFECT_DESTROY_PENDING)) {
        return;
    }

    const uint32_t now = effect.m_model->m_scene->m_time;

    if (const Segment* waiting = Waiting(effect); waiting && static_cast<int32_t>(now - state.kitStart - waiting->startConditionDelay) >= 0) {
        Enter(effect, *waiting);
        return;
    }

    uint32_t time;

    if (state.segment && EndsAt(effect, &time) && static_cast<int32_t>(now - time) >= 0) {
        Next(effect);
    }
}

bool NewerAnimations::End(CEffect& effect) {
    NewerAnimation& state = effect.m_newerAnimation;
    state.runs = false;

    if (!effect.m_model || !effect.m_model->IsLoaded(0, 0)) {
        return false;
    }

    const AnimKits::Segments segments = SegmentsOf(effect);

    for (const Segment* held : segments) {
        const Segment* const end = held->endCondition == Segment::END_WITH_KIT ? AnimKits::After(*held, segments) : nullptr;

        if (end && effect.m_model->HasSequence(static_cast<uint32_t>(end->animId))) {
            state.runs = true;
            state.ends = true;
            state.kitStart = effect.m_model->m_scene->m_time;
            effect.m_model->SetSequenceCallback(&OnSequenceEnd, std::bit_cast<uintptr_t>(&effect));
            Enter(effect, *end);
            return true;
        }
    }

    return false;
}
