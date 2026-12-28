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
#include "game/data/dbc/DBClient.h"
#include "game/data/records/SpellRec.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/units/Types.h"
#include "game/entities/units/UnitAnimation.h"
#include "game/entities/units/UnitAnimationKinds.h"
#include "game/entities/units/UnitAuras.h"
#include "game/entities/units/UnitFight.h"
#include "game/entities/units/UnitFrame.h"
#include "game/entities/units/UnitMount.h"
#include "game/entities/units/UnitState.h"
#include "game/entities/units/Units.h"
#include "game/spells/SpellEnums.h"

/// The place for what is about to be played: a free one, else the oldest whose animation is no longer on the body.
static size_t PlaceFor(Unit unit) {
    const auto& replaced = unit.State().m_animation.m_replaced;
    CM2Model* model = unit->m_worldModel;
    const bool loaded = model && model->IsLoaded(0, 0);
    const int32_t split = unit.State().m_animation.m_splitBone;
    const uint32_t base = loaded ? model->GetBoneSequenceId(M2_KEY_BONE_NONE) : INVALID_ANIMATION;
    const uint32_t torso = loaded && split != -1 ? model->GetBoneSequenceId(split) : INVALID_ANIMATION;
    size_t place = std::size(replaced) - 1;

    for (size_t i = std::size(replaced); i-- > 0;) {
        if (replaced[i].played == INVALID_ANIMATION) {
            return i;
        }

        if (replaced[place].played == base || replaced[place].played == torso) {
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
            SpellRec spell;

            if (!aura.m_spellId || !g_spellDB.GetRecord(aura.m_spellId, &spell)) {
                continue;
            }

            for (int32_t effect = 0; effect < NUM_SPELL_EFFECTS; effect++) {
                if ((aura.m_flags & (1 << effect)) && spell.m_effectAura[effect] == SPELL_AURA_ANIM_REPLACEMENT_SET) {
                    sets.push_back(static_cast<uint32_t>(spell.m_effectMiscValue[effect]));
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
    for (const ReplacedAnim& replaced : unit.State().m_animation.m_replaced) {
        if (replaced.played == played) {
            return replaced.source;
        }
    }

    return played;
}

uint32_t Units::TakeAnimAsIs(Unit unit, uint32_t anim) {
    for (ReplacedAnim& replaced : unit.State().m_animation.m_replaced) {
        if (replaced.played == anim) {
            replaced = ReplacedAnim();
        }
    }

    return anim;
}

/// From now on this one is played in place of the other, or for itself.
static void Remember(Unit unit, uint32_t played, uint32_t anim) {
    Units::TakeAnimAsIs(unit, played);

    if (played != anim && Units::ReplacementOf(unit, anim) != anim) {
        auto& replaced = unit.State().m_animation.m_replaced;
        ReplacedAnim* const place = std::begin(replaced) + PlaceFor(unit);
        std::move_backward(std::begin(replaced), place, place + 1);
        replaced[0] = { played, anim };
    }
}

uint32_t Units::TakeAnim(Unit unit, uint32_t anim, CM2Model* model) {
    const uint32_t played = Units::ResolveAnimForModel(unit, anim, model);

    if (Units::IsOwnBody(unit, model)) {
        Remember(unit, played, anim);
    }

    return played;
}

uint32_t Units::TakeReplacement(Unit unit, uint32_t anim) {
    const uint32_t other = Units::ReplacementOf(unit, anim);
    const uint32_t played = other == anim ? anim : unit->m_worldModel->ResolveSequenceFallback(other);
    Remember(unit, played, anim);
    return played;
}

bool Units::IsPlayedInOldWay(Unit unit, uint32_t played) {
    const uint32_t source = Units::SourceOf(unit, played);
    return (source != played || Units::ReplacementOf(unit, played) != played) && Units::ResolveAnimForModel(unit, source, unit->m_worldModel) != played;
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

    if (goesOn && Units::ResolveAnimForModel(unit, chosen, model) != playing) {
        Units::UpdateBaseAnimation(unit, ANIM_PLAY_FLAGS::PLAY_NONE, ANIM_SELECTION_FLAGS::ALL);
    }
}
