#include "game/data/Tables.h"
#include "game/entities/units/UnitReplacedAnims.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <utility>
#include <vector>
#include "engine/models/M2Model.h"
#include "game/data/db2/AnimationReplacements.h"
#include "game/data/db2/Animations.h"
#include "game/data/records/SpellRec.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/units/Types.h"
#include "game/entities/units/UnitAnimation.h"
#include "game/entities/units/UnitAnimationKinds.h"
#include "game/entities/units/UnitAuras.h"
#include "game/entities/units/UnitFight.h"
#include "game/entities/units/UnitFrame.h"
#include "game/entities/units/UnitKeyBones.h"
#include "game/entities/units/UnitMount.h"
#include "game/entities/units/UnitState.h"
#include "game/entities/units/Units.h"
#include "game/spells/SpellEnums.h"

/// Whether the legs or the torso play this one.
static bool IsOnBody(Unit unit, uint32_t anim) {
    // A torso with nothing of its own has this id too.
    if (anim == INVALID_ANIMATION) {
        return false;
    }

    CM2Model* model = unit->m_worldModel;
    const int32_t split = unit.State().m_animation.m_splitBone;

    if (!model || !model->IsLoaded(0, 0)) {
        return false;
    }

    return model->GetBoneSequenceId(M2_KEY_BONE_NONE) == anim || (split != -1 && model->GetBoneSequenceId(split) == anim);
}

/// What the model plays when this one is asked of it.
static uint32_t OfModel(Unit unit, uint32_t anim) {
    CM2Model* model = unit->m_worldModel;
    return model && model->IsLoaded(0, 0) ? model->ResolveSequenceFallback(anim) : INVALID_ANIMATION;
}

/// The place for what is about to be played: a free one, else the oldest whose animation is no longer on the body.
static size_t PlaceFor(Unit unit) {
    const auto& replaced = unit.State().m_animation.m_replaced;
    size_t place = std::size(replaced) - 1;

    for (size_t i = std::size(replaced); i-- > 0;) {
        if (replaced[i].played == INVALID_ANIMATION) {
            return i;
        }

        if (IsOnBody(unit, replaced[place].played) || IsOnBody(unit, replaced[place].ofModel)) {
            place = i;
        }
    }

    return place;
}

bool Units::IsOwnBody(Unit unit, const CM2Model* model) {
    return model ? model == unit->m_worldModel : !Units::Mount(unit).m_model;
}

bool Units::UpdateReplacementSets(Unit unit) {
    std::vector<uint32_t> sets;

    if (Units::HasAuraEffect(unit, SPELL_AURA_ANIM_REPLACEMENT_SET)) {
        for (uint32_t i = 0; i < Units::GetAuraCount(unit); i++) {
            const AuraData& aura = Units::AuraAt(unit, i);
            const SpellRec* spell;

            if (!aura.m_spellId || !(spell = g_table<SpellRec>.Find(aura.m_spellId))) {
                continue;
            }

            for (int32_t effect = 0; effect < NUM_SPELL_EFFECTS; effect++) {
                if ((aura.m_flags & (1 << effect)) && spell->m_effectAura[effect] == SPELL_AURA_ANIM_REPLACEMENT_SET) {
                    sets.push_back(static_cast<uint32_t>(spell->m_effectMiscValue[effect]));
                }
            }
        }

        AnimationReplacements::Sort(sets);
    }

    std::vector<uint32_t>& known = unit.State().m_animation.m_replacementSets;

    if (sets == known) {
        return false;
    }

    known = std::move(sets);
    return true;
}

uint32_t Units::ReplacementOf(Unit unit, uint32_t anim) {
    const std::vector<uint32_t>& sets = unit.State().m_animation.m_replacementSets;

    if (sets.empty()) {
        return anim;
    }

    const uint32_t other = AnimationReplacements::Of(sets, anim);
    CM2Model* model = unit->m_worldModel;

    if (other == anim || !model || !model->IsLoaded(0, 0)) {
        return anim;
    }

    const uint32_t played = model->ResolveSequenceFallback(other);

    if (played == INVALID_ANIMATION) {
        return anim;
    }

    const auto stands = [](uint32_t id) { return Animations::BehaviorOf(id) == ANIM_STAND; };
    return stands(played) && !stands(other) && !stands(anim) ? anim : other;
}

uint32_t Units::SourceOf(Unit unit, uint32_t played) {
    if (played == INVALID_ANIMATION) {
        return played;
    }

    const auto& all = unit.State().m_animation.m_replaced;

    for (const ReplacedAnim& replaced : all) {
        if (replaced.played == played) {
            return replaced.source;
        }
    }

    for (const ReplacedAnim& replaced : all) {
        if (replaced.ofModel == played) {
            return replaced.source;
        }
    }

    return played;
}

/// From now on this one is played in place of `source`, or for itself when that is the same.
static void Remember(Unit unit, uint32_t played, uint32_t source) {
    if (played == INVALID_ANIMATION) {
        return;
    }

    auto& all = unit.State().m_animation.m_replaced;
    const uint32_t ofModel = OfModel(unit, played);
    const bool known = std::any_of(std::begin(all), std::end(all), [&](const ReplacedAnim& replaced) { return replaced.played == played; });
    const uint32_t before = Units::SourceOf(unit, played);

    // Several may give the same animation: a run after a landing goes on with it, and the model tells no end of the landing.
    if (before != source && (known || IsOnBody(unit, played))) {
        Units::EndUntold(unit, before);
    }

    // The body may play what the model has for this one already, for something else and under another id. That passes to the new source too.
    if (ofModel != played && IsOnBody(unit, ofModel)) {
        const uint32_t other = Units::SourceOf(unit, ofModel);

        if (other != source && other != before) {
            Units::EndUntold(unit, other);
        }
    }

    for (ReplacedAnim& replaced : all) {
        if (replaced.played == played) {
            replaced = ReplacedAnim();
        } else if (replaced.ofModel == played || replaced.ofModel == ofModel) {
            replaced.ofModel = INVALID_ANIMATION;
        }
    }

    if (played != source) {
        ReplacedAnim* const place = std::begin(all) + PlaceFor(unit);
        std::move_backward(std::begin(all), place, place + 1);
        all[0] = { played, ofModel, source };
    }
}

uint32_t Units::TakeAnimAsIs(Unit unit, uint32_t anim) {
    Remember(unit, anim, anim);
    return anim;
}

uint32_t Units::ActionOf(Unit unit, uint32_t anim, CM2Model* model) {
    const bool replaced = Units::IsOwnBody(unit, model) && Units::ReplacementOf(unit, anim) != anim;
    return replaced ? anim : Units::ResolveAnimForModel(unit, anim, model);
}

uint32_t Units::TakeAnim(Unit unit, uint32_t anim, CM2Model* model) {
    const uint32_t played = Units::ResolveAnimForModel(unit, anim, model);

    if (Units::IsOwnBody(unit, model)) {
        Remember(unit, played, Units::ActionOf(unit, anim, model));
    }

    return played;
}

uint32_t Units::TakeReplacement(Unit unit, uint32_t anim) {
    const uint32_t played = Units::ReplacementOf(unit, anim);
    Remember(unit, played, anim);
    return played;
}

/// Whether what the body plays is what it would play for this now.
static bool IsPlayedFor(Unit unit, uint32_t playing, uint32_t anim) {
    const uint32_t wanted = Units::ResolveAnimForModel(unit, anim, unit->m_worldModel);
    return playing == wanted || playing == OfModel(unit, wanted);
}

bool Units::IsPlayedInOldWay(Unit unit, uint32_t played) {
    const uint32_t source = Units::SourceOf(unit, played);
    return (source != played || Units::ReplacementOf(unit, played) != played) && !IsPlayedFor(unit, played, source);
}

bool Units::PoseGivesWayToSets(Unit unit, uint32_t held) {
    if (unit.State().m_animation.m_replacementSets.empty() || held == ANIM_STAND || Units::ReplacementOf(unit, ANIM_STAND) != held) {
        return false;
    }

    uint32_t way = ANIM_COUNT;
    return Units::ChooseMovementAnim(unit, ANIM_SELECTION_FLAGS::ALL, &way) && way != ANIM_COUNT && Units::ReplacementOf(unit, way) != way;
}

void Units::PlayReplacedAnims(Unit unit) {
    CM2Model* model = unit->m_worldModel;

    // Who dies or lies dead goes on, and a model still to be read has its first animation chosen when it is there.
    if (!model || !model->IsLoaded(0, 0) || Units::IsDeadOrAttachmentDying(unit)) {
        return;
    }

    const uint32_t playing = model->GetBoneSequenceId(M2_KEY_BONE_NONE);
    const uint32_t doing = Units::SourceOf(unit, playing);
    uint32_t playbackFlags = ANIM_PLAY_FLAGS::PLAY_NONE;
    const uint32_t chosen = Units::Mount(unit).m_model ? static_cast<uint32_t>(Units::Mount(unit).m_animBehaviorId) : Units::ChooseAnimation(unit, ANIM_SELECTION_FLAGS::ALL, &playbackFlags, nullptr);

    if (chosen == ANIM_COUNT || playing == INVALID_ANIMATION) {
        return;
    }

    // It does what it would choose now, in the way of before.
    const bool goesOn = GetAnimBehaviorId(chosen) == GetAnimBehaviorId(doing) || (IsLocomotionAnimId(chosen) && IsLocomotionAnimId(doing));

    if (goesOn && !IsPlayedFor(unit, playing, chosen)) {
        Units::UpdateBaseAnimation(unit, ANIM_PLAY_FLAGS::PLAY_NONE, ANIM_SELECTION_FLAGS::ALL);
    }
}
