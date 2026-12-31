#include "game/entities/units/UnitKeyBones.h"
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <new>
#include <windows.h>
#include "engine/math/C3Vector.h"
#include "engine/models/M2Model.h"
#include "engine/platform/TimeManager.h"
#include "engine/storm/storm.h"
#include "game/data/db2/Animations.h"
#include "game/data/db2/CreatureRows.h"
#include "game/data/records/CreatureSoundDataRec.h"
#include "game/data/records/VehicleSeatRec.h"
#include "game/entities/appearance/CharacterChoices.h"
#include "game/entities/effects/Effect_C.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/movement/Movement.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/objects/Types.h"
#include "game/entities/objects/WGUID.h"
#include "game/entities/players/Player.h"
#include "game/entities/players/PlayerStance.h"
#include "game/entities/players/PlayerState.h"
#include "game/entities/players/Players.h"
#include "game/entities/units/Types.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitAnimation.h"
#include "game/entities/units/UnitAnimationKinds.h"
#include "game/entities/units/UnitAppearance.h"
#include "game/entities/units/UnitCast.h"
#include "game/entities/units/UnitEffects.h"
#include "game/entities/units/UnitFight.h"
#include "game/entities/units/UnitFrame.h"
#include "game/entities/units/UnitInteraction.h"
#include "game/entities/units/UnitMotion.h"
#include "game/entities/units/UnitMount.h"
#include "game/entities/units/UnitNames.h"
#include "game/entities/units/UnitReplacedAnims.h"
#include "game/entities/units/UnitSound.h"
#include "game/entities/units/UnitState.h"
#include "game/entities/units/UnitTracking.h"
#include "game/entities/units/UnitWeapons.h"
#include "game/entities/units/Units.h"
#include "game/entities/vehicles/VehiclePassenger_C.h"
#include "game/entities/vehicles/Vehicle_C.h"
#include "game/extensions/Tables.h"
#include "game/network/connection/Types.h"
#include "game/sound/SoundInterface2.h"
#include "game/spells/NewerVisuals.h"
#include "game/spells/SpellVisuals.h"
#include "game/world/time/FrameTime.h"

int32_t Units::ApplyAttachmentAnimOverride(Unit unit, const M2BoneSequenceInfo* mount, const M2BoneSequenceInfo* base, const M2BoneSequenceInfo* torso, BOOL hasTorso, M2BoneSequenceInfo* mountOut, M2BoneSequenceInfo* baseOut, M2BoneSequenceInfo* torsoOut, int32_t* keepBase, int32_t* keepTorso) {
    const CEffect* effect = unit->m_effectList;

    while (effect && ((effect->m_flags & CEffect::EFFECT_FLAGS::EFFECT_MOUNT_AURA) || !effect->m_kitRec || effect->m_kitRec->m_animID <= 0 || !(effect->m_flags & CEffect::EFFECT_FLAGS::EFFECT_AURA_ANIMATION))) {
        effect = effect->m_next;
    }

    uint32_t anim;
    AskedAnim asked;

    if (effect) {
        anim = static_cast<uint32_t>(effect->m_kitRec->m_animID);
    } else if (base && Units::AuraHoldsBody(unit, &asked)) {
        anim = asked.id;
        Units::DrawRangedWeapon(unit, asked.ranged);
    } else {
        // The torso alone follows the base again when an aura of a newer visual holds the whole body.
        return 0;
    }

    const auto take = [&](const M2BoneSequenceInfo& playing, M2BoneSequenceInfo& out, CM2Model* model) {
        const bool raw = effect && (effect->m_flags & CEffect::EFFECT_FLAGS::EFFECT_RAW_ANIMATION_ID);
        out = playing;
        const uint32_t played = raw ? anim : Units::TakeAnim(unit, effect ? anim : Units::WeaponForm(unit, anim), model);

        if (raw && Units::IsOwnBody(unit, model)) {
            Units::TakeAnimAsIs(unit, played);
        }

        if (effect) {
            if (Units::SourceOf(unit, out.m_sequenceId) != anim) {
                out.m_time = 0;
            }
        } else if (out.m_sequenceId != played || std::fabs(out.m_speed) != std::fabs(asked.speed)) {
            out.m_time = Units::StartOf(model, played, asked);
            out.m_speed = asked.speed;
        }

        out.m_sequenceId = played;
        out.m_variationIndex = 0xFFFFFFFF;
    };

    if (mount && mountOut) {
        take(*mount, *mountOut, Units::Mount(unit).m_model);
    }

    if (base && baseOut) {
        take(*base, *baseOut, unit->m_worldModel);

        if (keepBase) {
            *keepBase = 0;
        }
    }

    if (hasTorso && torso && torsoOut) {
        take(*torso, *torsoOut, unit->m_worldModel);

        if (keepTorso) {
            *keepTorso = 0;
        }
    }

    return 1;
}

void Units::ProcessAnimationEvent(Unit unit, M2BoneSequenceInfo* slot, uint32_t currentAnim, int32_t torso, uint32_t previousAnim, int32_t blend, BOOL keepVariation, const AskedAnim* asked) {
    const uint32_t anim = Units::SourceOf(unit, slot->m_sequenceId);
    uint32_t playing = slot->m_sequenceId;
    bool casting = unit.Fields().unitChannelSpell || (unit.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_CASTING);

    if (unit.State().m_fight.m_combat.m_attacking.m_guid || casting || IsSpellCastOrPrecastAnim(previousAnim) || IsMeleeOrReadyAnim(previousAnim)) {
        if (IsWeaponReadyAnim(anim) || !anim) {
            slot->m_variationIndex = 0;
        }
    }

    if (IsDeadOrDyingAnim(anim) && !asked) {
        slot->m_speed = 1.0f;
    }

    if (!(unit.State().m_clientFlags & UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_POST_INIT_COMPLETE)) {
        blend = 0;
    }

    if (!keepVariation && playing != INVALID_ANIMATION && slot->m_variationIndex != M2_RANDOM_VARIATION) {
        M2SequenceInfo info;
        info.Clear();
        unit->m_worldModel->GetSequenceInfo(playing, 0, info);
        playing = slot->m_sequenceId;

        if (info.m_animId != slot->m_sequenceId) {
            slot->m_variationIndex = 0;
        }
    }

    uint32_t bone = torso ? unit.State().m_animation.m_splitBone : M2_KEY_BONE_NONE;

    // The engine changes the speed of what it plays, but neither goes to the place of a pose nor turns round.
    const bool turns = currentAnim == playing && slot->m_speed != unit->m_worldModel->GetBoneSequenceSpeed(bone) && (slot->m_speed == AskedAnim::POSE || (asked && slot->m_speed < 0.0f));

    // Told from what is set below: an animation that goes on, here or from the other bone, is still the one that was started.
    const UnitAnimation& animation = unit.State().m_animation;
    StartedAnim started;

    if (asked) {
        started = { asked->id, playing, asked->lasts, asked->ofKit };
    } else if (keepVariation) {
        for (const StartedAnim& before : { animation.m_started[torso ? 0 : 1], animation.m_started[torso ? 1 : 0] }) {
            started = Units::IsPlayOf(unit, playing, before) ? before : started;
        }
    }

    // What the client goes on with by itself at the end of what an extension asked for may wait for its file too.
    if (!started.asked && ExtensionTables::IsSpeakerCall(unit)) {
        started = { .asked = anim, .played = playing };
    }

    if (currentAnim == playing && !turns) {
        StartedAnim& here = unit.State().m_animation.m_started[torso ? 1 : 0];

        // What waits for its file still comes over what plays, and is still to be released.
        if (started.asked || (here.asked && (Units::IsPlayOf(unit, playing, here) || !unit->m_worldModel->HasDeferredSequence(unit->m_worldModel->FindBone(bone), true)))) {
            here = started;
        }

        if (!(fabsf(unit->m_worldModel->GetBoneSequenceSpeed(bone) - slot->m_speed) < 2.3841858e-7f)) {
            Units::SetKeyBoneSequenceSpeed(unit, unit->m_worldModel, bone, slot->m_speed, 0);
        }

        return;
    }

    if (playing == INVALID_ANIMATION || (torso && unit.State().m_animation.m_splitBone == -1)) {
        return;
    }

    Units::SetKeyBoneSequence(unit, unit->m_worldModel, bone, playing, slot->m_variationIndex, slot->m_time, slot->m_speed, blend, 1, 0);
    unit.State().m_animation.m_started[torso ? 1 : 0] = started;

    // The marks below wait for the end of the animation, and a pose has none.
    switch (asked && asked->speed == AskedAnim::POSE ? ANIM_STAND : GetAnimBehaviorId(anim)) {
        case ANIM_JUMP_END:
            unit.State().m_animation.m_animFlags |= UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_JUMP_LANDING;
            break;
        case ANIM_KNOCKDOWN:
            unit.State().m_animation.m_animFlags |= UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_KNOCKDOWN;
            break;
        case ANIM_BIRTH:
            unit.State().m_animation.m_animFlags |= UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_BIRTH;
            break;
        case ANIM_LIFT_OFF:
        case ANIM_LAND:
            unit.State().m_animation.m_animFlags |= UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_LIFT_OFF_OR_LAND;
            break;
        case ANIM_SUBMERGE:
            unit.State().m_animation.m_animFlags |= UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_SUBMERGE;
            break;
        case ANIM_TO_FLY:
        case ANIM_TO_HOVER:
        case ANIM_TO_GROUND:
            unit.State().m_animation.m_animFlags |= UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_ANIM_TIER_TRANSITION;
            break;
        default:
            break;
    }

    if (IsSubmergedDeathAnim(anim) && unit.State().m_animation.m_animTier == ANIM_TIER_FLY && (unit.State().m_movement->m_flags & (MOVEMENTFLAG_SWIMMING_OR_FLYING_MASK | MOVEMENTFLAG_FALLING))) {
        unit.State().m_animation.m_animFlags |= UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_AIRBORNE_DEATH;
    } else {
        unit.State().m_animation.m_animFlags &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_AIRBORNE_DEATH;
    }

    // What lasts gives way at once: to a run, to a swing, to the end of what asks for it. So does one of a kit to the next.
    if ((unit.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_NO_TORSO_SPLIT) && (IsMeleeAttackAnim(anim) || IsSpellCastAnim(anim)) && !(asked && (asked->lasts || asked->ofKit))) {
        unit.State().m_animation.m_animFlags |= UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_FULL_BODY_ACTION;
    }
}

BOOL Units::ShouldSplitTorsoAnimation(Unit unit, uint32_t animId, uint32_t currentAnim) {
    if (currentAnim == INVALID_ANIMATION) {
        return FALSE;
    }

    if (Units::IsSeatedInVehicle(unit) && unit.State().m_vehiclePassenger->GetLowerAnim(unit.State().m_vehiclePassenger->m_seatRec) != ANIM_COUNT) {
        return TRUE;
    }

    if (unit.State().m_animation.m_splitBone != -1 && unit.State().m_vehicle && unit.State().m_vehicle->m_vehicleRec && unit.State().m_vehicle->IsBoneAnimPlaying(unit.State().m_animation.m_splitBone)) {
        return FALSE;
    }

    if (unit.State().m_vehicle && unit.State().m_vehicle->m_vehicleRec && unit.State().m_vehicle->HasHighPriorityCastingAnim()) {
        return FALSE;
    }

    if (IsDeadOrDyingAnim(animId)) {
        return FALSE;
    }

    uint32_t moveFlags = unit.State().m_movement->m_flags;
    BOOL turning = ((moveFlags & MOVEMENTFLAG_TURN_MASK) || (unit.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_TURNING));
    BOOL casting = (!unit.Fields().unitChannelSpell && (unit.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_CASTING));
    BOOL split = FALSE;

    if (unit->m_obj->m_type & TYPE_PLAYER) {
        split = Player::From(unit).State().m_dancing.m_dance != nullptr;
    }

    if (IsUpperBodyAnim(animId) && ((unit.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_TURNING) || (moveFlags & (MOVEMENTFLAG_MOTION_MASK | MOVEMENTFLAG_ASCEND_DESCEND_MASK | MOVEMENTFLAG_SWIMMING_OR_FLYING_MASK)) || unit.State().m_movement->IsFalling() || (Units::GetClientStandState(unit) != UNIT_STANDING) || (IsWeaponReadyAnim(animId) && static_cast<int32_t>(unit.Fields().unitFieldMountdisplayid) > 0) || split)) {
        split = TRUE;
    } else if ((IsJumpAnim(animId) && IsMeleeOrReadyAnim(currentAnim)) || (IsMeleeAttackAnim(animId) && (unit.State().m_movement->m_flags & MOVEMENTFLAG_FALLING)) || (casting && (unit.State().m_movement->m_flags & (MOVEMENTFLAG_TRANSLATION_MASK | MOVEMENTFLAG_SWIMMING_OR_FLYING_MASK)))) {
        split = TRUE;
    } else {
        split = FALSE;
    }

    if (IsJumpLandAnim(animId)) {
        split = FALSE;
    }

    if (IsFishingAnim(animId) && !Units::IsStandStateSplitBody(unit)) {
        split = FALSE;
    }

    if ((casting || unit.Fields().unitChannelSpell || unit.State().m_fight.m_combat.m_attacking.m_guid) && turning && !(unit.State().m_movement->m_flags & MOVEMENTFLAG_STRAFE_MASK)) {
        split = FALSE;
    }

    AskedAnim held;

    // The legs go under what an aura holds the unit in, as under the loop of a cast.
    if (!split && !IsJumpAnim(animId) && Units::AuraHoldsTorso(unit, &held) && (IsLocomotionAnimId(animId) || animId == held.id || animId == Units::ResolveAnimForModel(unit, held.id, nullptr))) {
        split = TRUE;
    }

    return split;
}

void Units::SetAnimEventPosition(Unit unit, const C3Vector* position) {
    unit.State().m_clientFlags |= UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_HAS_ANIM_EVENT_POSITION;
    unit.State().m_animation.m_animEventPosition = *position;
}

uint32_t Units::GetCurrentTorsoAnimId(Unit unit) {
    return Units::SourceOf(unit, Units::GetTorsoSequenceId(unit));
}

uint32_t Units::GetTorsoSequenceId(Unit unit) {
    if (!unit->m_worldModel || !unit->m_worldModel->IsLoaded(0, 0)) {
        return INVALID_ANIMATION;
    }

    if (unit.State().m_animation.m_splitBone == -1) {
        return unit->m_worldModel->GetBoneSequenceId(M2_KEY_BONE_NONE);
    }

    uint32_t anim = unit->m_worldModel->GetBoneSequenceId(unit.State().m_animation.m_splitBone);

    if (anim == INVALID_ANIMATION) {
        return unit->m_worldModel->GetBoneSequenceId(M2_KEY_BONE_NONE);
    }

    return anim;
}

uint32_t Units::GetCurrentBaseAnimId(Unit unit) {
    if (unit->m_worldModel && unit->m_worldModel->IsLoaded(0, 0)) {
        return Units::SourceOf(unit, unit->m_worldModel->GetBoneSequenceId(M2_KEY_BONE_NONE));
    }

    return INVALID_ANIMATION;
}

void Units::GetCurrentAnimationInfo(Unit unit, M2BoneSequenceInfo* mount, M2BoneSequenceInfo* base, M2BoneSequenceInfo* torso, BOOL keepFinished) {
    mount->m_sequenceId = ANIM_STAND;
    mount->m_variationIndex = 0;
    mount->m_time = 0;
    mount->m_speed = 0.0f;
    mount->m_startTime = 0;
    mount->m_endTime = 0;
    mount->m_finished = 0;
    mount->m_complete = 0;

    if (Units::Mount(unit).m_model && Units::Mount(unit).m_model->IsLoaded(0, 0)) {
        Units::Mount(unit).m_model->GetBoneSequenceInfo(M2_KEY_BONE_NONE, *mount);
    } else {
        mount->m_finished = 1;
    }

    if (mount->m_complete) {
        mount->m_finished = 1;
    }

    if (mount->m_finished) {
        mount->m_sequenceId = INVALID_ANIMATION;
        mount->m_speed = 1.0f;
        mount->m_variationIndex = 0xFFFFFFFF;
        mount->m_time = 0;
    }

    base->m_sequenceId = ANIM_STAND;
    base->m_variationIndex = 0;
    base->m_time = 0;
    base->m_speed = 0.0f;
    base->m_startTime = 0;
    base->m_endTime = 0;
    base->m_finished = 0;
    base->m_complete = 0;
    unit->m_worldModel->GetBoneSequenceInfo(M2_KEY_BONE_NONE, *base);

    if (base->m_complete) {
        base->m_finished = 1;
    }

    if (base->m_finished && !keepFinished) {
        base->m_sequenceId = INVALID_ANIMATION;
        base->m_speed = 1.0f;
        base->m_variationIndex = 0xFFFFFFFF;
        base->m_time = 0;
    }

    torso->m_sequenceId = ANIM_STAND;
    torso->m_variationIndex = 0;
    torso->m_time = 0;
    torso->m_speed = 0.0f;
    torso->m_startTime = 0;
    torso->m_endTime = 0;
    torso->m_finished = 0;
    torso->m_complete = 0;

    if (unit.State().m_animation.m_splitBone == -1) {
        torso->m_finished = 1;
    } else {
        unit->m_worldModel->GetBoneSequenceInfo(unit.State().m_animation.m_splitBone, *torso);
    }

    if (torso->m_complete) {
        torso->m_finished = 1;
    }

    if (torso->m_finished && !keepFinished) {
        torso->m_sequenceId = INVALID_ANIMATION;
        torso->m_speed = 1.0f;
        torso->m_variationIndex = 0xFFFFFFFF;
        torso->m_time = 0;
    }
}

float Units::GetTorsoAnimProgress(Unit unit) {
    if (!unit->m_worldModel || !unit->m_worldModel->IsLoaded(0, 0)) {
        return 0.0f;
    }

    M2BoneSequenceInfo info;
    info.m_sequenceId = ANIM_STAND;
    info.m_variationIndex = 0;
    info.m_time = 0;
    info.m_speed = 0.0f;
    info.m_startTime = 0;
    info.m_finished = 0;
    info.m_complete = 0;
    info.m_endTime = 0;

    if (unit.State().m_animation.m_splitBone != -1) {
        unit->m_worldModel->GetBoneSequenceInfo(unit.State().m_animation.m_splitBone, info);
    }

    if (info.m_sequenceId == INVALID_ANIMATION) {
        unit->m_worldModel->GetBoneSequenceInfo(M2_KEY_BONE_NONE, info);
    }

    float duration = static_cast<float>(static_cast<int32_t>(info.m_endTime - info.m_startTime));

    if (duration < 0.00000011920929f) {
        return 0.0f;
    }

    float progress = info.m_time / duration;

    if (progress < 0.0f) {
        return 0.0f;
    }

    if (progress >= 1.0f) {
        return 1.0f;
    }

    return progress;
}

void Units::SetKeyBoneSequenceSpeed(Unit unit, CM2Model* model, uint32_t boneId, float speed, BOOL force) {
    if (!model) {
        return;
    }

    if (!force && unit.State().m_vehiclePassenger && unit.State().m_vehiclePassenger->OverridesModelAnimation()) {
        return;
    }

    model->SetBoneSequenceSpeed(boneId, speed);

    CVehicle_C* vehicle = unit.State().m_vehicle;

    if (!vehicle || !vehicle->m_vehicleRec || !vehicle->IsMirroringAnimsToPassengers() || model != unit->GetObjectModel()) {
        return;
    }

    for (CPassenger* passenger = vehicle->m_passengers.Head(); passenger; passenger = vehicle->m_passengers.Next(passenger)) {
        Unit other = Unit::Find(*passenger->m_ownerGuid);

        if (other && other.State().m_vehiclePassenger && other.State().m_vehiclePassenger->OverridesModelAnimation()) {
            Units::SetKeyBoneSequenceSpeed(other, other->GetObjectModel(), boneId, speed, 1);
        }
    }
}

/// Something else is played there now.
static void ForgetStarted(Unit unit, CM2Model* model, uint32_t boneId) {
    if (model != unit->m_worldModel) {
        return;
    }

    if (boneId == M2_KEY_BONE_NONE || boneId == KEY_BONE_ROOT) {
        unit.State().m_animation.m_started[0] = StartedAnim();
    } else if (static_cast<int32_t>(boneId) == unit.State().m_animation.m_splitBone) {
        unit.State().m_animation.m_started[1] = StartedAnim();
    }
}

void Units::SetKeyBoneSequence(Unit unit, CM2Model* model, uint32_t boneId, uint32_t sequenceId, uint32_t variation, uint32_t time, float speed, int32_t blend, int32_t primary, BOOL force) {
    if (!model) {
        return;
    }

    if (!force && unit.State().m_vehiclePassenger && unit.State().m_vehiclePassenger->OverridesModelAnimation()) {
        return;
    }

    if (unit.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_MODEL_UPDATE_IN_PROGRESS) {
        blend = 0;
    }

    model->SetBoneSequence(boneId, sequenceId, variation, time, speed, blend, primary);

    // A hit is laid over what plays, which goes on.
    if (primary) {
        ForgetStarted(unit, model, boneId);
    }

    M2BoneSequenceInfo info;

    if (model->IsLoaded(0, 0) && model->HasBone(boneId) && (model->GetBoneSequenceInfo(boneId, info), info.m_sequenceId == sequenceId) && time && fabs(speed) > 0.001f && info.m_finished) {
        if (boneId == M2_KEY_BONE_NONE || boneId == KEY_BONE_ROOT) {
            model->SetBoneSequence(boneId, model == unit->m_worldModel ? Units::TakeReplacement(unit, ANIM_STAND) : ANIM_STAND, M2_RANDOM_VARIATION, 0, 1.0f, 1, 1);
        } else {
            model->UnsetBoneSequence(boneId, blend, primary);
        }

        return;
    }

    CVehicle_C* vehicle = unit.State().m_vehicle;

    if (!vehicle || !vehicle->m_vehicleRec || !vehicle->IsMirroringAnimsToPassengers() || model != unit->GetObjectModel()) {
        return;
    }

    uint32_t mirrorVariation;

    if (model->IsLoaded(0, 0) && model->HasBone(boneId)) {
        model->GetBoneSequenceInfo(boneId, info);
        mirrorVariation = info.m_variationIndex;
    } else {
        mirrorVariation = 0;
    }

    for (CPassenger* passenger = unit.State().m_vehicle->m_passengers.Head(); passenger; passenger = unit.State().m_vehicle->m_passengers.Next(passenger)) {
        Unit other = Unit::Find(*passenger->m_ownerGuid);

        if (other && other.State().m_vehiclePassenger && other.State().m_vehiclePassenger->OverridesModelAnimation()) {
            CM2Model* unitModel = other->GetObjectModel();

            if (unitModel) {
                uint32_t unitVariation = unitModel->IsLoaded(0, 0) && mirrorVariation < unitModel->GetSequenceVariationCount(sequenceId) ? mirrorVariation : 0xFFFFFFFF;
                Units::SetKeyBoneSequence(other, unitModel, boneId, sequenceId, unitVariation, time, speed, blend, primary, 1);
            }
        }
    }
}

BOOL Units::UnsetKeyBoneSequence(Unit unit, CM2Model* model, uint32_t boneId, BOOL blend, BOOL primary, BOOL force) {
    if (!model) {
        return FALSE;
    }

    if (!force && unit.State().m_vehiclePassenger && unit.State().m_vehiclePassenger->OverridesModelAnimation()) {
        return FALSE;
    }

    BOOL result;

    if (model->IsLoaded(0, 0) && model->BoneHasParent(boneId)) {
        result = TRUE;
        model->UnsetBoneSequence(boneId, blend, primary);

        if (primary) {
            ForgetStarted(unit, model, boneId);
        }
    } else {
        result = FALSE;
    }

    CVehicle_C* vehicle = unit.State().m_vehicle;

    if (vehicle && vehicle->m_vehicleRec && vehicle->IsMirroringAnimsToPassengers() && model == unit->GetObjectModel()) {
        for (CPassenger* passenger = unit.State().m_vehicle->m_passengers.Head(); passenger; passenger = unit.State().m_vehicle->m_passengers.Next(passenger)) {
            Unit other = Unit::Find(*passenger->m_ownerGuid);

            if (other && other.State().m_vehiclePassenger && other.State().m_vehiclePassenger->OverridesModelAnimation()) {
                Units::UnsetKeyBoneSequence(other, other->GetObjectModel(), boneId, blend, primary, TRUE);
            }
        }
    }

    return result;
}

void Units::SetBoneSequenceTimeRecursive(Unit unit, CM2Model* model, uint32_t boneId, uint32_t time, BOOL force) {
    if (!model) {
        return;
    }

    if (!force && unit.State().m_vehiclePassenger && unit.State().m_vehiclePassenger->OverridesModelAnimation()) {
        return;
    }

    model->SetBoneSequenceTime(boneId, time);

    CVehicle_C* vehicle = unit.State().m_vehicle;

    if (!vehicle || !vehicle->m_vehicleRec || !vehicle->IsMirroringAnimsToPassengers() || model != unit->GetObjectModel()) {
        return;
    }

    for (CPassenger* passenger = unit.State().m_vehicle->m_passengers.Head(); passenger; passenger = unit.State().m_vehicle->m_passengers.Next(passenger)) {
        Unit other = Unit::Find(*passenger->m_ownerGuid);

        if (other && other.State().m_vehiclePassenger && other.State().m_vehiclePassenger->OverridesModelAnimation()) {
            Units::SetBoneSequenceTimeRecursive(other, other->GetObjectModel(), boneId, time, TRUE);
        }
    }
}

void Units::HoldPose(Unit unit, CM2Model* model, float second) {
    if (second > 0.0f) {
        const uint32_t animId = model == Units::Mount(unit).m_model ? Units::GetCurrentTorsoAnimId(unit) : Units::GetTorsoSequenceId(unit);
        M2SequenceInfo info;
        info.Clear();
        model->GetSequenceInfo(animId, 0, info);
        const uint32_t time = std::min<uint32_t>(static_cast<uint32_t>(second * TIME_MILLISECONDS_PER_SECOND_FLOAT), info.m_duration);
        Units::SetBoneSequenceTimeRecursive(unit, model, M2_KEY_BONE_NONE, time, FALSE);
    }

    Units::UpdateBoneSequenceFlags(unit, model, TRUE, FALSE);
}

void Units::UpdateBoneSequenceFlags(Unit unit, CM2Model* model, BOOL freeze, BOOL force) {
    if (!model) {
        return;
    }

    if (!force && unit.State().m_vehiclePassenger && unit.State().m_vehiclePassenger->OverridesModelAnimation()) {
        return;
    }

    if (freeze) {
        uint32_t time = model->m_scene->m_time;
        model->m_lastAnimTime = time ? time : 1;
    } else {
        model->m_lastAnimTime = 0;
    }

    CVehicle_C* vehicle = unit.State().m_vehicle;

    if (!vehicle || !vehicle->m_vehicleRec || !vehicle->IsMirroringAnimsToPassengers() || model != unit->GetObjectModel()) {
        return;
    }

    for (CPassenger* passenger = unit.State().m_vehicle->m_passengers.Head(); passenger; passenger = unit.State().m_vehicle->m_passengers.Next(passenger)) {
        Unit other = Unit::Find(*passenger->m_ownerGuid);

        if (other && other.State().m_vehiclePassenger && other.State().m_vehiclePassenger->OverridesModelAnimation()) {
            Units::UpdateBoneSequenceFlags(other, other->GetObjectModel(), freeze, TRUE);
        }
    }
}

void Units::ResetKeyBoneSequences(Unit unit) {
    CM2Model* model = unit->m_worldModel;

    if (model) {
        if (unit.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_HAS_SPINE_LOW_BONE) {
            STORM_ASSERT(unit.State().m_animation.m_splitBone != -1);
            uint32_t torsoBone = unit.State().m_animation.m_splitBone;

            if (!unit.State().m_vehiclePassenger || !unit.State().m_vehiclePassenger->OverridesModelAnimation()) {
                if (model->IsLoaded(0, 0) && model->BoneHasParent(torsoBone)) {
                    model->UnsetBoneSequence(torsoBone, 1, 1);
                    ForgetStarted(unit, model, torsoBone);
                }

                CVehicle_C* vehicle = unit.State().m_vehicle;

                if (vehicle && vehicle->m_vehicleRec && vehicle->IsMirroringAnimsToPassengers() && model == unit->GetObjectModel()) {
                    for (CPassenger* passenger = unit.State().m_vehicle->m_passengers.Head(); passenger; passenger = unit.State().m_vehicle->m_passengers.Next(passenger)) {
                        Unit other = Unit::Find(*passenger->m_ownerGuid);

                        if (other && other.State().m_vehiclePassenger && other.State().m_vehiclePassenger->OverridesModelAnimation()) {
                            Units::UnsetKeyBoneSequence(other, other->GetObjectModel(), torsoBone, TRUE, TRUE, TRUE);
                        }
                    }
                }
            }
        }

        Units::SetKeyBoneSequence(unit, model, M2_KEY_BONE_NONE, Units::TakeReplacement(unit, ANIM_STAND), M2_RANDOM_VARIATION, 0, 1.0f, 1, 1, 0);
    }

    if (Units::Mount(unit).m_model) {
        Units::SetKeyBoneSequence(unit, Units::Mount(unit).m_model, M2_KEY_BONE_NONE, ANIM_STAND, M2_RANDOM_VARIATION, 0, 1.0f, 1, 1, 0);
    }
}

void Units::AnimEndCallback(CM2Model* model, uint32_t boneId, uint32_t sequenceId, int32_t interrupted, uint32_t time, uint64_t param) {
    Unit unit = Unit::Find(WOWGUID{ param });

    if (unit) {
        if (!Units::Mount(unit).m_model && unit.State().m_vehicle && unit.State().m_vehicle->m_vehicleRec && unit.State().m_vehicle->IsBoneAnimPlaying(boneId)) {
            unit.State().m_vehicle->BoneAnimEndHandler(model, boneId, sequenceId, interrupted, time);
        } else {
            Units::AnimEndHandler(unit, model, boneId, sequenceId, interrupted, time);
        }

        return;
    }

    if (boneId != M2_KEY_BONE_NONE && boneId != KEY_BONE_ROOT && !interrupted && model) {
        model->UnsetBoneSequence(boneId, 1, 1);
    }
}

void Units::ClearAnimMarks(Unit unit, int32_t behavior, bool interrupted) {
    uint32_t& marks = unit.State().m_animation.m_animFlags;

    if (behavior == ANIM_LIFT_OFF || behavior == ANIM_LAND) {
        marks &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_LIFT_OFF_OR_LAND;
    }

    if (behavior == ANIM_KNOCKDOWN) {
        marks &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_KNOCKDOWN;
    }

    if ((marks & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_NO_TORSO_SPLIT) && (IsMeleeAttackAnim(behavior) || IsSpellCastAnim(behavior))) {
        marks &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_FULL_BODY_ACTION;
    }

    if (behavior == ANIM_JUMP_START) {
        marks &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_JUMP_START;
    }

    if (behavior >= ANIM_TO_FLY && behavior <= ANIM_TO_GROUND) {
        marks &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_ANIM_TIER_TRANSITION;
    }

    // At the end of these the whole body goes on to what follows, which clears the mark.
    if (interrupted && behavior == ANIM_JUMP_END) {
        marks &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_JUMP_LANDING;
    } else if (interrupted && behavior == ANIM_BIRTH) {
        marks &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_BIRTH;
    } else if (interrupted && behavior == ANIM_SUBMERGE) {
        marks &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_SUBMERGE;
    }
}

void Units::EndUntold(Unit unit, uint32_t anim) {
    UnitAnimation& animation = unit.State().m_animation;

    if (animation.m_awaitingEndAnimId == static_cast<int32_t>(anim)) {
        animation.m_awaitingEndAnimId = INVALID_ANIMATION;
    }

    if ((animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_PRECAST_START) && Units::IsPrecastStartAnim(unit, anim)) {
        animation.m_animFlags &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_PRECAST_START;
    }

    Units::ClearAnimMarks(unit, Animations::BehaviorOf(anim), true);
}

void Units::AnimEndHandler(Unit unit, CM2Model* model, uint32_t boneId, uint32_t sequenceId, int32_t interrupted, uint32_t time) {
    if (Units::IsInVehicle(unit)) {
        unit.State().m_vehiclePassenger->OnAnimEnd(boneId);
    }

    // What the unit did: its sets may have had it play another animation for that.
    const uint32_t ended = Units::SourceOf(unit, sequenceId);

    if (unit.State().m_animation.m_awaitingEndAnimId == static_cast<int32_t>(ended)) {
        unit.State().m_animation.m_awaitingEndAnimId = INVALID_ANIMATION;
    }

    int32_t behavior = Animations::BehaviorOf(ended);

    if (behavior == ANIM_DEATH || behavior == ANIM_DROWN || behavior == ANIM_DEATH_END) {
        if (!unit.State().m_loot.m_lootableTime) {
            unit.State().m_loot.m_lootableTime = FrameTime::s_curTimeMs;
        }

        Units::ShowLootEffect(unit);
    }

    if ((unit.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_PRECAST_START) && (Units::IsPrecastStartAnim(unit, sequenceId) || Units::IsPrecastStartAnim(unit, ended))) {
        unit.State().m_animation.m_animFlags &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_PRECAST_START;
    }

    AskedAnim opening;

    if (unit.State().m_animation.m_openingAura && (!NewerVisuals::AuraAnim(unit, &opening) || Units::IsPlayOf(unit, sequenceId, opening.id))) {
        unit.State().m_animation.m_openingAura = 0;
    }

    if (!interrupted) {
        NewerVisuals::AnimEnded(unit, sequenceId);
    }

    if (unit.State().m_animation.m_specialIdleAnim != INVALID_ANIMATION && unit->m_worldModel && unit->m_worldModel->IsLoaded(0, 0)) {
        BOOL torso = unit.State().m_animation.m_splitBone != -1 && static_cast<int32_t>(Units::SourceOf(unit, unit->m_worldModel->GetBoneSequenceId(unit.State().m_animation.m_splitBone))) == unit.State().m_animation.m_specialIdleAnim;
        int32_t special = unit.State().m_animation.m_specialIdleAnim;
        BOOL base = static_cast<int32_t>(Units::GetCurrentBaseAnimId(unit)) == special;

        if ((static_cast<int32_t>(ended) == special && (!torso || !base)) || (!torso && !base)) {
            unit.State().m_animation.m_specialIdleAnim = INVALID_ANIMATION;
        }
    }

    if (IsMeleeAttackAnim(ended) && !IsMeleeAttackAnim(unit.State().m_animation.m_meleeAttackAnimId)) {
        unit.State().m_animation.m_meleeAttackAnimId = INVALID_ANIMATION;
    }

    Units::ClearAnimMarks(unit, behavior, interrupted != 0);

    if (interrupted) {
        switch (behavior) {
            case ANIM_SHEATH:
            case ANIM_HIP_SHEATH: {
                if (boneId == KEY_BONE_SHOULDER_R) {
                    C3Vector position = unit->GetPosition();
                    Units::ExchangeSheathedWeapon(unit, &position, 0, UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_UNSHEATHE_RIGHT);
                } else {
                    C3Vector position = unit->GetPosition();
                    Units::ExchangeSheathedWeapon(unit, &position, 1, UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_UNSHEATHE_LEFT);
                }

                return;
            }

            default: {
                return;
            }
        }
    }

    if (boneId != M2_KEY_BONE_NONE && boneId != KEY_BONE_ROOT) {
        Units::OnKeyBoneAnimEnd(unit, model, boneId, sequenceId);
        return;
    }

    if (unit.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_RESTORE_SHEATHE_ON_ANIM_END) {
        Units::SetSheatheState(unit, unit.State().m_appearance->m_previousSheatheState, TRUE, FALSE);
        unit.State().m_animation.m_animFlags &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_RESTORE_SHEATHE_ON_ANIM_END;
    }

    if (Units::Mount(unit).m_transitionObject && SpellVisualsIsMountTransitionFinished(Units::Mount(unit).m_transitionObject)) {
        return;
    }

    unit.State().m_animation.m_animFlags = (unit.State().m_animation.m_animFlags & ~(UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_UPDATE_MOUNT | UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_UPDATE_TORSO)) | UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_UPDATE_BASE;

    if ((unit->m_obj->m_type & TYPE_PLAYER) && Player::From(unit).State().m_dancing.m_dance) {
        Players::DanceMoveAnimComplete(Player::From(unit));
        return;
    }

    if (ExtensionTables::Speaks(unit)) {
        ExtensionTables::SpeakerBaseEnd(unit, model, boneId, sequenceId);
    } else {
        Units::OnBaseAnimEnd(unit, model, boneId, sequenceId);
    }

    unit.State().m_animation.m_animFlags |= UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_UPDATE_ALL;
}

/// Whether the end of the animation is followed by the one of the state the unit is in: it sits, sleeps, kneels, loots.
static bool FollowsStandState(int32_t behavior) {
    switch (behavior) {
        case ANIM_LOOT:
        case ANIM_EMOTE_DANCE:
        case ANIM_SIT_GROUND_DOWN:
        case ANIM_SIT_GROUND:
        case ANIM_SLEEP_DOWN:
        case ANIM_SLEEP:
        case ANIM_SIT_CHAIR_LOW:
        case ANIM_SIT_CHAIR_MED:
        case ANIM_SIT_CHAIR_HIGH:
        case ANIM_KNEEL_START:
        case ANIM_KNEEL_LOOP:
            return true;
        default:
            return false;
    }
}

void Units::OnBaseAnimEnd(Unit unit, CM2Model* model, uint32_t boneId, uint32_t sequenceId) {
    CVehiclePassenger_C* passenger = unit.State().m_vehiclePassenger;

    if (passenger && passenger->m_state == CVehiclePassenger_C::TRANSITION_STATE::STATE_RIDING && unit.Fields().unitFieldHealth > 0) {
        const VehicleSeatRec* seat = passenger->m_seatRec;

        if (seat) {
            bool ride;
            const auto ended = [&](int32_t anim) { return static_cast<int32_t>(sequenceId) == anim || static_cast<int32_t>(Units::SourceOf(unit, sequenceId)) == anim; };

            if (passenger->GetLowerAnim(seat) != ANIM_COUNT) {
                ride = (seat->m_flags & VEHICLE_SEAT_FLAGS::VEHICLE_SEAT_FLAG_HAS_LOWER_ANIM_FOR_RIDE) && (ended(seat->m_rideAnimStart) || ended(seat->m_rideAnimLoop));
            } else {
                ride = (seat->m_flags & VEHICLE_SEAT_FLAGS::VEHICLE_SEAT_FLAG_HAS_UPPER_ANIM_FOR_RIDE) && (ended(seat->m_rideUpperAnimStart) || ended(seat->m_rideUpperAnimLoop));
            }

            if (ride) {
                Units::UpdateBaseAnimation(unit, ANIM_PLAY_FLAGS::PLAY_NONE, ANIM_SELECTION_FLAGS::ALL);
                return;
            }
        }
    }

    uint32_t next = ANIM_COUNT;
    int32_t behavior = Animations::BehaviorOf(Units::SourceOf(unit, sequenceId));

    // Who kneels, sits or lies for a cast, a channel or an aura does it for as long as they last, whatever its stand state is.
    if (FollowsStandState(behavior) && !Units::IsDeadOrAttachmentDying(unit) && NewerVisuals::Asks(unit, sequenceId)) {
        Units::UpdateBaseAnimation(unit, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED, ANIM_SELECTION_FLAGS::ALL);
        return;
    }

    if (behavior >= ANIM_TO_FLY && behavior <= ANIM_TO_GROUND) {
        Units::PlayBaseAnimation(unit, ANIM_SETTLE, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
        return;
    }

    switch (behavior) {
        case ANIM_DEATH: {
            if (!Units::IsDeadOrAttachmentDying(unit)) {
                break;
            }

            M2BoneSequenceInfo info;
            model->GetBoneSequenceInfo(boneId, info);
            Units::SetKeyBoneSequence(unit, model, M2_KEY_BONE_NONE, Units::TakeReplacement(unit, ANIM_DEAD), info.m_variationIndex, 0, 1.0f, 1, 1, 0);
            Units::UpdateObjectEffectAnimationStates(unit);
            return;
        }

        case ANIM_DEAD:
        case ANIM_DEATH_END_HOLD: {
            if (!Units::IsDeadOrAttachmentDying(unit)) {
                break;
            }

            Units::UpdateObjectEffectAnimationStates(unit);
            return;
        }

        case ANIM_JUMP_START:
        case ANIM_JUMP: {
            if (unit.State().m_movement->m_flags & MOVEMENTFLAG_FLYING) {
                break;
            }

            Units::PlayBaseAnimation(unit, ANIM_JUMP, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_JUMP_END: {
            unit.State().m_animation.m_animFlags &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_JUMP_LANDING;
            Units::UpdateBaseAnimation(unit, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED, ANIM_SELECTION_FLAGS::ALL);
            return;
        }

        case ANIM_FALL: {
            Units::PlayBaseAnimation(unit, ANIM_FALL, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_LOOT: {
            Units::PlayBaseAnimation(unit, ANIM_LOOT_HOLD, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_EMOTE_DANCE: {
            if (Units::IsInCombat(unit) || unit.State().m_fight.m_combat.m_attacking.m_guid) {
                break;
            }

            Units::PlayBaseAnimation(unit, ANIM_EMOTE_DANCE, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_SIT_GROUND_DOWN:
        case ANIM_SIT_GROUND: {
            next = (Units::GetClientStandState(unit) != UNIT_SITTING) + ANIM_SIT_GROUND;

            if (next == ANIM_COUNT) {
                break;
            }

            Units::PlayBaseAnimation(unit, next, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_SLEEP_DOWN:
        case ANIM_SLEEP: {
            next = (Units::GetClientStandState(unit) != UNIT_SLEEPING) + ANIM_SLEEP;

            if (next == ANIM_COUNT) {
                break;
            }

            Units::PlayBaseAnimation(unit, next, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_SIT_CHAIR_LOW: {
            if (Units::GetClientStandState(unit) != UNIT_SITTINGCHAIRLOW) {
                break;
            }

            Units::PlayBaseAnimation(unit, ANIM_SIT_CHAIR_LOW, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_SIT_CHAIR_MED: {
            if (Units::GetClientStandState(unit) != UNIT_SITTINGCHAIRMEDIUM) {
                break;
            }

            Units::PlayBaseAnimation(unit, ANIM_SIT_CHAIR_MED, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_SIT_CHAIR_HIGH: {
            if (Units::GetClientStandState(unit) != UNIT_SITTINGCHAIRHIGH) {
                break;
            }

            Units::PlayBaseAnimation(unit, ANIM_SIT_CHAIR_HIGH, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_LOAD_BOW: {
            Units::PlayBaseAnimation(unit, ANIM_HOLD_BOW, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_LOAD_RIFLE: {
            Units::PlayBaseAnimation(unit, ANIM_HOLD_RIFLE, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_HOLD_BOW: {
            if (!unit.State().m_appearance->m_rangedWeaponModel) {
                break;
            }

            if (unit.Fields().unitChannelSpell || (unit.State().m_animation.m_animFlags & (UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_CASTING_AUTO_REPEAT | UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_CASTING))) {
                Units::PlayBaseAnimation(unit, ANIM_HOLD_BOW, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
                return;
            }

            if (!unit.State().m_appearance->m_rangedWeaponModel || !unit.State().m_appearance->m_ammoModel || !unit.State().m_appearance->m_ammoModel->m_attachParent) {
                break;
            }

            unit.State().m_appearance->m_ammoModel->DetachFromParent();
            unit.State().m_animation.m_animFlags &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_RANGED_WEAPON_LOADED;
            unit.State().m_appearance->m_rangedWeaponModel->SetBoneSequence(M2_KEY_BONE_NONE, ANIM_ITEM_STAND, M2_RANDOM_VARIATION, 0, 1.0f, 1, 1);
            Units::UpdateBaseAnimation(unit, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED, ANIM_SELECTION_FLAGS::ALL);
            return;
        }

        case ANIM_HOLD_RIFLE: {
            if (!unit.State().m_appearance->m_rangedWeaponModel || (!unit.Fields().unitChannelSpell && !(unit.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_CASTING))) {
                break;
            }

            Units::PlayBaseAnimation(unit, ANIM_HOLD_RIFLE, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_HOLD_THROWN:
        case ANIM_LOAD_THROWN: {
            if (!unit.State().m_appearance->m_rangedWeaponModel || (!unit.Fields().unitChannelSpell && !(unit.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_CASTING))) {
                break;
            }

            Units::PlayBaseAnimation(unit, ANIM_HOLD_THROWN, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_KNEEL_START:
        case ANIM_KNEEL_LOOP: {
            next = (Units::GetClientStandState(unit) != UNIT_KNEEL) + ANIM_KNEEL_LOOP;

            if (next == ANIM_COUNT) {
                break;
            }

            Units::PlayBaseAnimation(unit, next, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_BIRTH: {
            unit.State().m_animation.m_animFlags &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_BIRTH;
            Units::UpdateBaseAnimation(unit, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED, ANIM_SELECTION_FLAGS::ALL);
            return;
        }

        case ANIM_DROWN: {
            if (!Units::IsDeadOrAttachmentDying(unit)) {
                break;
            }

            M2BoneSequenceInfo info;
            model->GetBoneSequenceInfo(boneId, info);
            Units::SetKeyBoneSequence(unit, model, M2_KEY_BONE_NONE, Units::TakeReplacement(unit, ANIM_DROWNED), info.m_variationIndex, 0, 1.0f, 1, 1, 0);
            Units::UpdateObjectEffectAnimationStates(unit);
            return;
        }

        case ANIM_DROWNED: {
            if (!Units::IsDeadOrAttachmentDying(unit)) {
                break;
            }

            return;
        }

        case ANIM_FISHING_CAST: {
            Units::CreateFishingLineEffect(unit);
            Units::PlayBaseAnimation(unit, ANIM_FISHING_LOOP, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_SUBMERGE: {
            unit.State().m_animation.m_animFlags &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_SUBMERGE;
            Units::PlayBaseAnimation(unit, ANIM_SUBMERGED, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_SETTLE: {
            Units::ChooseDefaultAnim(unit, next, 1);

            if (next == ANIM_COUNT) {
                break;
            }

            Units::PlayBaseAnimation(unit, next, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_DEATH_START:
        case ANIM_DEATH_LOOP: {
            if (!Units::IsDeadOrAttachmentDying(unit)) {
                break;
            }

            Units::PlayBaseAnimation(unit, (unit.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_AIRBORNE_DEATH) ? ANIM_DEATH_LOOP : ANIM_DEATH_END, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED);
            return;
        }

        case ANIM_DEATH_END: {
            if (!Units::IsDeadOrAttachmentDying(unit)) {
                break;
            }

            M2BoneSequenceInfo info;
            model->GetBoneSequenceInfo(boneId, info);
            Units::SetKeyBoneSequence(unit, model, M2_KEY_BONE_NONE, Units::TakeAnim(unit, ANIM_DEATH_END_HOLD, nullptr), info.m_variationIndex, 0, 1.0f, 1, 1, 0);
            Units::UpdateObjectEffectAnimationStates(unit);
            return;
        }

        default: {
            break;
        }
    }

    Units::UpdateBaseAnimation(unit, ANIM_PLAY_FLAGS::PLAY_SEQUENCE_ENDED, ANIM_SELECTION_FLAGS::ALL);
}

void Units::OnKeyBoneAnimEnd(Unit unit, CM2Model* model, uint32_t boneId, uint32_t sequenceId) {
    if (sequenceId == ANIM_HANDS_CLOSED) {
        return;
    }

    if (sequenceId > ANIM_ATTACK_OFF_PIERCE && sequenceId <= ANIM_HIP_SHEATH) {
        if (boneId == KEY_BONE_SHOULDER_L) {
            if (!(unit.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_UNSHEATHE_LEFT) && Units::UnsheatheLeftWeapon(unit)) {
                return;
            }
        } else if (boneId == KEY_BONE_SHOULDER_R) {
            if (!(unit.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_UNSHEATHE_RIGHT) && Units::UnsheatheRightWeapon(unit)) {
                return;
            }
        }
    }

    M2BoneSequenceInfo torso;
    torso.m_sequenceId = INVALID_ANIMATION;
    torso.m_variationIndex = 0xFFFFFFFF;
    torso.m_time = 0;
    torso.m_speed = 1.0f;
    torso.m_startTime = 0;
    torso.m_endTime = 0;
    torso.m_finished = 0;
    torso.m_complete = 0;
    uint32_t anim = INVALID_ANIMATION;
    int32_t unsetTorso = 0;
    BOOL usedDefault = FALSE;
    AskedAnim asked;

    if (unit->m_worldModel && unit->m_worldModel->IsLoaded(0, 0)) {
        uint32_t playbackFlags = ANIM_PLAY_FLAGS::PLAY_NONE;
        uint32_t chosen = Units::ChooseAnimation(unit, ANIM_SELECTION_FLAGS::ALL, &playbackFlags, &usedDefault, &asked);
        AskedAnim held;
        CVehiclePassenger_C* passenger = unit.State().m_vehiclePassenger;
        const VehicleSeatRec* seat = passenger ? passenger->m_seatRec : nullptr;
        BOOL ridingLower = passenger && passenger->m_state == CVehiclePassenger_C::TRANSITION_STATE::STATE_RIDING && passenger->GetLowerAnim(seat) != ANIM_COUNT;
        const bool wholeBody = Units::AuraHoldsBody(unit, &held);
        const bool ofTorso = static_cast<int32_t>(boneId) == unit.State().m_animation.m_splitBone;
        // The legs of a seat are under an aura that holds the whole body too.
        const bool ofAura = ofTorso && ((wholeBody && ridingLower) || (Units::AuraHoldsTorso(unit, &held) && (IsLocomotionAnimId(chosen) || chosen == held.id)));

        if (ofAura) {
            chosen = held.id;
            asked = held;
        }

        const uint32_t current = unit->m_worldModel->GetBoneSequenceId(M2_KEY_BONE_NONE);
        const uint32_t legs = Units::SourceOf(unit, current);

        if (asked.id && asked.id == chosen) {
            Units::DrawRangedWeapon(unit, asked.ranged);
        }

        anim = Units::TakeAnim(unit, asked.id && asked.id == chosen ? Units::WeaponForm(unit, chosen) : chosen, nullptr);
        torso.m_sequenceId = anim;

        // The swing that waited comes now, and once: the aura has the unit again at its end.
        if (static_cast<int32_t>(chosen) == unit.State().m_animation.m_meleeAttackAnimId && NewerVisuals::AuraAnim(unit, &held)) {
            unit.State().m_animation.m_meleeAttackAnimId = INVALID_ANIMATION;
        }

        if (static_cast<int32_t>(boneId) == unit.State().m_animation.m_splitBone) {
            if (!usedDefault && chosen == ANIM_COUNT && ridingLower) {
                Units::UpdateObjectEffectAnimationStates(unit);
                return;
            }
        }

        if (!ofAura && (static_cast<int32_t>(boneId) != unit.State().m_animation.m_splitBone || !ridingLower || unit.State().m_vehiclePassenger->GetUpperAnim(seat) == ANIM_COUNT)) {
            const uint32_t action = Units::SourceOf(unit, anim);

            if (!IsUpperBodyAnim(action) || !Units::ShouldSplitTorsoAnimation(unit, action, legs) || anim == current) {
                unsetTorso = 1;
            }
        }

        if (wholeBody && !ofAura) {
            unsetTorso = 1;
        }
    }

    M2BoneSequenceInfo overrideTorso;

    if (Units::ApplyAttachmentAnimOverride(unit, nullptr, nullptr, &torso, 1, nullptr, nullptr, &overrideTorso, nullptr, nullptr)) {
        Units::SetKeyBoneSequence(unit, model, boneId, overrideTorso.m_sequenceId, overrideTorso.m_variationIndex, overrideTorso.m_time, overrideTorso.m_speed, 1, 1, 0);
    } else if (!unsetTorso) {
        Units::SetKeyBoneSequence(unit, model, boneId, anim, M2_RANDOM_VARIATION, Units::StartOf(model, anim, asked), asked.speed, 1, 1, 0);

        if (asked.id && static_cast<int32_t>(boneId) == unit.State().m_animation.m_splitBone) {
            unit.State().m_animation.m_started[1] = { asked.id, anim, asked.lasts, asked.ofKit };
        }
    } else if (model && (!unit.State().m_vehiclePassenger || !unit.State().m_vehiclePassenger->OverridesModelAnimation())) {
        if (model->IsLoaded(0, 0) && model->BoneHasParent(boneId)) {
            model->UnsetBoneSequence(boneId, 1, 1);
            ForgetStarted(unit, model, boneId);
        }

        CVehicle_C* vehicle = unit.State().m_vehicle;

        if (vehicle && vehicle->m_vehicleRec && vehicle->IsMirroringAnimsToPassengers() && model == unit->GetObjectModel()) {
            for (CPassenger* rider = vehicle->m_passengers.Head(); rider; rider = vehicle->m_passengers.Next(rider)) {
                Unit other = Unit::Find(*rider->m_ownerGuid);

                if (other && other.State().m_vehiclePassenger && other.State().m_vehiclePassenger->OverridesModelAnimation()) {
                    Units::UnsetKeyBoneSequence(other, other->GetObjectModel(), boneId, TRUE, TRUE, TRUE);
                }
            }
        }
    }

    Units::UpdateObjectEffectAnimationStates(unit);
}

void Units::AnimEventCallback(CM2Model* model, uint32_t boneId, uint32_t eventId, uint32_t data, const C3Vector* position, uint32_t time, uint64_t param) {
    Unit unit = Unit::Find(WOWGUID{ param });

    if (!unit) {
        return;
    }

    if (std::isnan(static_cast<double>(position->x)) || std::isnan(static_cast<double>(position->y)) || std::isnan(static_cast<double>(position->z))) {
        Units::GetUnitName(unit, nullptr, 1);
    }

    Units::HandleAnimEvent(unit, boneId, eventId, data, position, time);
}

void Units::HandleAnimEvent(Unit unit, uint32_t boneId, uint32_t eventId, uint32_t data, const C3Vector* position, uint32_t time) {
    switch (eventId) {
        case M2_EVENT_ID::ResolveAttackRound_CAH:
        case M2_EVENT_ID::Death_DTH:
        case M2_EVENT_ID::CombatDefense_CPP:
        case M2_EVENT_ID::RangedWeaponPull_BWP:
        case M2_EVENT_ID::PlayWeaponSwooshSound_CSS:
        case M2_EVENT_ID::PlayCustomAttackSound_AH0:
        case M2_EVENT_ID::PlayCustomAttackSound_AH1:
        case M2_EVENT_ID::PlayCustomAttackSound_AH2:
        case M2_EVENT_ID::PlayCustomAttackSound_AH3:
            Units::HandleCombatAnimEvent(unit, eventId, data, position, time);
            return;

        case M2_EVENT_ID::PlayFidgetSound1_FD1:
        case M2_EVENT_ID::PlayFidgetSound2_FD2:
        case M2_EVENT_ID::PlayFidgetSound3_FD3:
        case M2_EVENT_ID::PlayFidgetSound4_FD4:
        case M2_EVENT_ID::PlayFidgetSound5_FD5:
        case M2_EVENT_ID::FidgetSound6_FD6:
        case M2_EVENT_ID::FidgetSound7_FD7:
        case M2_EVENT_ID::FidgetSound8_FD8:
        case M2_EVENT_ID::FidgetSound9_FD9:
        case M2_EVENT_ID::PlayStandSound_FDX:
            Units::HandlePlayStandSound(unit, eventId, data);
            return;

        case M2_EVENT_ID::MissileReleaseLeft_CSL:
        case M2_EVENT_ID::MissileReleaseRight_CSR:
        case M2_EVENT_ID::MissileRelease_CST:
            if (Units::Effects(unit).m_missileList) {
                Units::SetAnimEventPosition(unit, position);
            }
            return;

        case M2_EVENT_ID::FootLeft_BL0:
        case M2_EVENT_ID::FootLeft_FL0:
        case M2_EVENT_ID::FootLeft_RL0:
        case M2_EVENT_ID::FootLeft_SL0:
        case M2_EVENT_ID::FootLeft_WL0:
        case M2_EVENT_ID::FootLeft_BL1:
        case M2_EVENT_ID::FootLeft_FL1:
        case M2_EVENT_ID::FootLeft_RL1:
        case M2_EVENT_ID::FootLeft_SL1:
        case M2_EVENT_ID::FootLeft_WL1:
        case M2_EVENT_ID::FootLeft_BL2:
        case M2_EVENT_ID::FootLeft_FL2:
        case M2_EVENT_ID::FootLeft_RL2:
        case M2_EVENT_ID::FootLeft_SL2:
        case M2_EVENT_ID::FootLeft_WL2:
        case M2_EVENT_ID::FootLeft_BL3:
        case M2_EVENT_ID::FootLeft_FL3:
        case M2_EVENT_ID::FootLeft_RL3:
        case M2_EVENT_ID::FootLeft_SL3:
        case M2_EVENT_ID::FootLeft_WL3:
            Units::FootstepAnimEventHit(unit, position, 1);
            return;

        case M2_EVENT_ID::FootRight_BR0:
        case M2_EVENT_ID::FootRight_FR0:
        case M2_EVENT_ID::FootRight_RR0:
        case M2_EVENT_ID::FootRight_SR0:
        case M2_EVENT_ID::FootRight_WR0:
        case M2_EVENT_ID::FootRight_BR1:
        case M2_EVENT_ID::FootRight_FR1:
        case M2_EVENT_ID::FootRight_RR1:
        case M2_EVENT_ID::FootRight_SR1:
        case M2_EVENT_ID::FootRight_WR1:
        case M2_EVENT_ID::FootRight_BR2:
        case M2_EVENT_ID::FootRight_FR2:
        case M2_EVENT_ID::FootRight_RR2:
        case M2_EVENT_ID::FootRight_SR2:
        case M2_EVENT_ID::FootRight_WR2:
        case M2_EVENT_ID::FootRight_BR3:
        case M2_EVENT_ID::FootRight_FR3:
        case M2_EVENT_ID::FootRight_RR3:
        case M2_EVENT_ID::FootRight_SR3:
        case M2_EVENT_ID::FootRight_WR3:
            Units::FootstepAnimEventHit(unit, position, 0);
            return;

        case M2_EVENT_ID::VehicleBoneGrab_VG0:
        case M2_EVENT_ID::VehicleBoneGrab_VG1:
        case M2_EVENT_ID::VehicleBoneGrab_VG2:
        case M2_EVENT_ID::VehicleBoneGrab_VG3:
        case M2_EVENT_ID::VehicleBoneGrab_VG4:
        case M2_EVENT_ID::VehicleBoneGrab_VG5:
        case M2_EVENT_ID::VehicleBoneGrab_VG6:
        case M2_EVENT_ID::VehicleBoneGrab_VG7:
        case M2_EVENT_ID::VehicleBoneGrab_VG8:
            if (unit.State().m_vehicle && unit.State().m_vehicle->m_vehicleRec) {
                unit.State().m_vehicle->HandleBoneAnimGrabEvent(boneId, eventId);
            }
            return;

        case M2_EVENT_ID::VehicleBoneThrow_VT0:
        case M2_EVENT_ID::VehicleBoneThrow_VT1:
        case M2_EVENT_ID::VehicleBoneThrow_VT2:
        case M2_EVENT_ID::VehicleBoneThrow_VT3:
        case M2_EVENT_ID::VehicleBoneThrow_VT4:
        case M2_EVENT_ID::VehicleBoneThrow_VT5:
        case M2_EVENT_ID::VehicleBoneThrow_VT6:
        case M2_EVENT_ID::VehicleBoneThrow_VT7:
        case M2_EVENT_ID::VehicleBoneThrow_VT8:
            if (Units::GetVehicleRec(unit)) {
                unit.State().m_vehicle->HandleBoneAnimThrowEvent(boneId, eventId);
            }
            return;

        case M2_EVENT_ID::PlayDirectedSpellCastSound_SCD:
            if (unit.State().m_appearance->m_soundData) {
                SI2::PlaySoundKit(unit.State().m_appearance->m_soundData->m_spellCastDirectedSoundID, position, nullptr, nullptr, 0, nullptr, 1, 0);
            }
            return;

        case M2_EVENT_ID::ExchangeSheathedWeaponLeft_SHL:
            Units::ExchangeSheathedWeapon(unit, position, 1, UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_UNSHEATHE_LEFT);
            return;

        case M2_EVENT_ID::ExchangeSheathedWeaponRight_SHR:
            Units::ExchangeSheathedWeapon(unit, position, 0, UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_UNSHEATHE_RIGHT);
            return;

        case M2_EVENT_ID::Breath_BTH: {
            if (ClntObjMgrGetPlayerType() == PLAYER_BOT || !unit.State().m_appearance->m_modelData || (unit.State().m_appearance->m_modelData->flags & CreatureModelRow::MODEL_FLAGS::NO_BREATH_PARTICLES)) {
                return;
            }

            int32_t type;

            if ((unit->m_obj->m_type & TYPE_PLAYER) && Players::GetDrunknessTurnValue(Player::From(unit)) >= 0.5f) {
                type = SPECIALEFFECT_INEBRIATEDBUBBLES;
            } else if (unit.State().m_clientFlags & UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_UNDERWATER_BREATH_PARTICLES) {
                type = SPECIALEFFECT_UNDERWATERBUBBLES;
            } else if (unit.State().m_clientFlags & UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_COLD_BREATH_PARTICLES) {
                type = SPECIALEFFECT_COLDBREATH;
            } else {
                return;
            }

            void* memory = SMemAlloc(sizeof(CEffect), __FILE__, __LINE__, 0);
            CEffect* effect = memory ? new (memory) CEffect() : nullptr;
            WOWGUID guid = unit->m_obj->m_guid;
            effect->AddSpecialEffect(type, guid, CGObject_C::EffectOnceHandler);
            effect->m_flags |= CEffect::EFFECT_FLAGS::EFFECT_CALLBACK_LIFETIME;
            effect->Release();
            return;
        }

        case M2_EVENT_ID::PlaySubmergeSound_SMG:
            if (unit.State().m_appearance->m_soundData) {
                SI2::PlaySoundKit(unit.State().m_appearance->m_soundData->m_submergeSoundID, position, nullptr, nullptr, 0, nullptr, 1, 0);
            }
            return;

        case M2_EVENT_ID::PlaySubmergedSound_SMD:
            if (unit.State().m_appearance->m_soundData) {
                SI2::PlaySoundKit(unit.State().m_appearance->m_soundData->m_submergedSoundID, position, nullptr, nullptr, 0, nullptr, 1, 0);
            }
            return;

        case M2_EVENT_ID::PlayWingFlapSound_WNG:
            Units::PlayUnitSound(unit, UNITSOUNDTYPE_WINGFLAP, 0);
            return;

        case M2_EVENT_ID::PlayWingGlideSound_WGG:
            Units::PlayUnitSound(unit, UNITSOUNDTYPE_WINGGLIDE, 0);
            return;

        case M2_EVENT_ID::PlayEmoteStateSound_ESD:
            Units::PlayEmoteStateSound(unit, position);
            return;

        case M2_EVENT_ID::Footfall_FSD:
            Units::HandleFootfallAnimEvent(unit, *position);
            return;

        case M2_EVENT_ID::PlayEmoteSound_CSD:
            Units::PlayEmoteSound(unit, data, true, -1);
            return;

        case M2_EVENT_ID::SpellEventSound_TRD:
            if (unit->m_obj->m_type & TYPE_PLAYER) {
                Units::HandleSpellEventSound(unit);
            }
            return;

        case M2_EVENT_ID::PlayBirthSound_BRT:
            if (unit.State().m_appearance->m_soundData) {
                SI2::PlaySoundKit(unit.State().m_appearance->m_soundData->m_birthSoundID, position, nullptr, nullptr, 0, nullptr, 1, 0);
            }
            return;

        case M2_EVENT_ID::RangedWeaponRelease_BWR: {
            if (!Units::s_trackingType) {
                Units::ClearTrackingTarget(unit, false, true);
            }

            if (unit.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_RANGED_WEAPON_LOADED) {
                unit.State().m_animation.m_animFlags &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_RANGED_WEAPON_LOADED;
            }

            if (Units::Effects(unit).m_missileList) {
                C3Vector eventPosition;

                if (IsBowAnim(Units::GetCurrentTorsoAnimId(unit)) && unit->m_worldModel->HasAttachment(MODEL_ATTACHMENT_ID::ATTACH_HANDARROW)) {
                    eventPosition = unit->m_worldModel->GetAttachmentPosition(MODEL_ATTACHMENT_ID::ATTACH_HANDARROW);

                    if (unit.State().m_appearance->m_rangedWeaponModel) {
                        unit.State().m_appearance->m_rangedWeaponModel->SetBoneSequence(M2_KEY_BONE_NONE, ANIM_ITEM_STAND, M2_RANDOM_VARIATION, 0, 1.0f, 1, 1);
                    }
                } else if (IsRifleAnim(Units::GetCurrentTorsoAnimId(unit)) && unit->m_worldModel->HasAttachment(MODEL_ATTACHMENT_ID::ATTACH_BULLET)) {
                    eventPosition = unit->m_worldModel->GetAttachmentPosition(MODEL_ATTACHMENT_ID::ATTACH_BULLET);

                    if (unit.State().m_appearance->m_rangedWeaponModel) {
                        unit.State().m_appearance->m_rangedWeaponModel->SetBoneSequence(M2_KEY_BONE_NONE, ANIM_ITEM_BOWRELEASE, M2_RANDOM_VARIATION, 0, 1.0f, 1, 1);
                    }
                } else {
                    eventPosition = *position;
                }

                Units::SetAnimEventPosition(unit, &eventPosition);
            }

            if (unit.State().m_appearance->m_ammoModel && unit.State().m_appearance->m_ammoModel->m_attachParent) {
                unit.State().m_appearance->m_ammoModel->DetachFromParent();
            }

            return;
        }

        default:
            return;
    }
}
