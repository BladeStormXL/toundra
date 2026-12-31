#include "game/entities/units/UnitLook.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>
#include <windows.h>
#include "engine/base/CDataStore.h"
#include "engine/base/HookPoint.h"
#include "engine/base/Types.h"
#include "engine/event/Event.h"
#include "engine/math/C3Vector.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/cmath.h"
#include "engine/math/geometry/CAaBox.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Shared.h"
#include "engine/platform/TimeManager.h"
#include "engine/services/SysMessage.h"
#include "engine/storm/storm.h"
#include "game/data/Tables.h"
#include "game/data/cache/CreatureStats.h"
#include "game/data/cache/CreatureStats_C.h"
#include "game/data/cache/DBCacheInstances.h"
#include "game/data/db2/Animations.h"
#include "game/data/records/ChrRacesRec.h"
#include "game/data/records/CreatureFamilyRec.h"
#include "game/data/records/CreatureSoundDataRec.h"
#include "game/data/records/ItemDisplayInfoRec.h"
#include "game/data/records/SpellRec.h"
#include "game/data/records/SpellVisualKitRec.h"
#include "game/data/records/SpellVisualRec.h"
#include "game/data/db2/CharacterLooks.h"
#include "game/data/db2/CharacterRows.h"
#include "game/data/db2/CreatureLooks.h"
#include "game/data/db2/CreatureRows.h"
#include "game/entities/appearance/CharacterChoices.h"
#include "game/entities/appearance/CharacterComponent.h"
#include "game/entities/appearance/CharacterOutfit.h"
#include "game/entities/appearance/Types.h"
#include "game/entities/effects/CDrawBowString.h"
#include "game/entities/effects/Effect_C.h"
#include "game/entities/effects/Missile_C.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/movement/Movement.h"
#include "game/entities/movement/Movement_C.h"
#include "game/entities/objects/ObjectFade.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/objects/Types.h"
#include "game/entities/objects/WGUID.h"
#include "game/entities/players/Player.h"
#include "game/entities/players/PlayerLook.h"
#include "game/entities/players/PlayerSpells.h"
#include "game/entities/players/PlayerState.h"
#include "game/entities/players/Players.h"
#include "game/entities/units/Types.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitAnimation.h"
#include "game/entities/units/UnitAnimationKinds.h"
#include "game/entities/units/UnitAppearance.h"
#include "game/entities/units/UnitAuras.h"
#include "game/entities/units/UnitBehaviour.h"
#include "game/entities/units/UnitCast.h"
#include "game/entities/units/UnitEffects.h"
#include "game/entities/units/UnitFacing.h"
#include "game/entities/units/UnitFrame.h"
#include "game/entities/units/UnitKeyBones.h"
#include "game/entities/units/UnitMotion.h"
#include "game/entities/units/UnitMount.h"
#include "game/entities/units/UnitNamePlate.h"
#include "game/entities/units/UnitNames.h"
#include "game/entities/units/UnitReactions.h"
#include "game/entities/units/UnitSound.h"
#include "game/entities/units/UnitState.h"
#include "game/entities/units/UnitWeapons.h"
#include "game/entities/units/Units.h"
#include "game/entities/vehicles/VehiclePassenger_C.h"
#include "game/entities/vehicles/Vehicle_C.h"
#include "game/network/Types.h"
#include "game/network/client-services/ClientServices.h"
#include "game/spells/Spell_C.h"
#include "game/ui/character-select/ComponentData.h"
#include "game/ui/framework/GameUI.h"
#include "game/ui/framework/WorldFrame.h"
#include "game/ui/world-overlay/PlayerName.h"
#include "game/world/World.h"
#include "game/world/camera/Camera.h"

static float GetExtraDisplayScale(const CreatureDisplayRow* displayInfo) {
    const CreatureExtraRow* extra = CreatureLooks::ExtraOf(displayInfo);

    if (!extra) {
        return 1.0f;
    }

    const ChrRacesRec* race = g_table<ChrRacesRec>.Find(extra->raceId);

    if (!race) {
        return 1.0f;
    }

    int32_t displayId = 0;

    switch (extra->sexId) {
        case UNITSEX_MALE: {
            displayId = race->m_MaleDisplayId;
            break;
        }

        case UNITSEX_FEMALE: {
            displayId = race->m_FemaleDisplayId;
            break;
        }
    }

    const CreatureDisplayRow* rec = CreatureLooks::FindDisplay(displayId);

    return rec ? rec->modelScale : 1.0f;
}

float Units::GetModelScale(Unit unit, const CreatureDisplayRow* displayInfo, const CreatureModelRow* modelData) {
    STORM_ASSERT(displayInfo);
    STORM_ASSERT(modelData);

    const CreatureFamilyRec* family = g_table<CreatureFamilyRec>.Find(unit.State().m_stats ? unit.State().m_stats->m_family : 0);
    float scale = GetExtraDisplayScale(displayInfo) * displayInfo->modelScale * modelData->modelScale;
    float fraction = 0.0f;

    if (scale <= 0.0f) {
        scale = 1.0f;
    }

    if (family) {
        int32_t level = unit.Fields().unitFieldLevel;
        int32_t delta = level < family->m_minScaleLevel ? 0 : level - family->m_minScaleLevel;
        int32_t range = family->m_maxScaleLevel - family->m_minScaleLevel;

        if (delta > range) {
            delta = range;
        }

        if (range) {
            fraction = static_cast<float>(delta) / range;
        }

        float familyScale = fraction * (family->m_maxScale - family->m_minScale) + family->m_minScale;

        if (familyScale > scale || unit.Fields().unitFieldPetnumber) {
            return familyScale;
        }
    }

    return scale;
}

int32_t Units::DisplayInfoNeedsUpdate(Unit unit) {
    const int32_t displayId = Units::GetLookId(unit);
    const CreatureDisplayRow* displayInfo = CreatureLooks::FindDisplay(displayId);

    if (!displayInfo) {
        SysMsgPrintf(SYSMSG_ERROR, SYSMSG_FILTER_WORLD, "NOUNITDISPLAYID|%d|%s", displayId, Units::GetUnitName(unit, nullptr, 1));
        return 0;
    }

    if (displayInfo == unit.State().m_appearance->m_displayInfo) {
        return 0;
    }

    if (displayInfo->extendedDisplayInfoId == unit.State().m_appearance->m_displayInfo->extendedDisplayInfoId && Units::ModelOfLook(unit, *displayInfo) == unit.State().m_appearance->m_modelData) {
        const CreatureDisplayRow* stockDisplay = CreatureLooks::Stock(displayInfo);
        return g_table<CreatureSoundDataRec>.Find(stockDisplay ? stockDisplay->soundId : 0) != unit.State().m_appearance->m_soundData;
    }

    return 1;
}

void UnitBase::UpdateDisplayInfo(CGObject_C& object, BOOL force) {
    Unit unit = Unit::Of(object);

    if (!force && !Units::DisplayInfoNeedsUpdate(unit)) {
        return;
    }

    int32_t deathAnim = ANIM_COUNT;
    unit.State().m_wheels.m_wheelMask = 0;

    if (Units::IsDeadOrAttachmentDying(unit)) {
        int32_t behavior = Animations::BehaviorOf(Units::GetCurrentTorsoAnimId(unit));

        if (IsDyingAnim(behavior) && Units::GetTorsoAnimProgress(unit) < 0.5f) {
            deathAnim = behavior;
        }
    }

    Units::KillCreatureLoopSound(unit);

    const CreatureModelRow* oldModelData = unit.State().m_appearance->m_modelData;
    Units::RefreshDataPointers(unit);
    unit.State().m_animation.m_animFlags &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_TORSO_BONES;
    unit.State().m_animation.m_splitBone = -1;

    CM2Model* model = World::s_m2Scene->CreateModel(unit->GetModelFile(), 0);
    STORM_ASSERT(model);

    if (!model) {
        return;
    }

    unit.State().m_animation.m_animFlags |= UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_MODEL_UPDATE_IN_PROGRESS;

    if (unit->m_nameDesc) {
        PlayerNameDelete(unit->m_nameDesc);
    }

    unit->m_nameDesc = nullptr;

    uint32_t torsoAnim = Units::GetCurrentTorsoAnimId(unit);
    model->SetSequenceCallback(&Units::AnimEndCallback, unit->m_obj->m_guid.m_guid);
    model->SetEventCallback(&Units::AnimEventCallback, unit->m_obj->m_guid.m_guid);
    Units::SetCharacterModel(unit, model);
    model->Release();
    model->m_runtimeFlags = (model->m_runtimeFlags & ~M2_FLAGS::M2_FORCE_PROJECTED_TEXTURES) | ((unit.State().m_appearance->m_modelData->flags & CreatureModelRow::MODEL_FLAGS::FORCE_PROJECTED_TEXTURES) ? M2_FLAGS::M2_FORCE_PROJECTED_TEXTURES : M2_FLAGS::M2_NONE);
    Units::UpdateModelScale(unit, oldModelData);
    unit->Animate(0.0f);
    model->ForceAnimate();
    Units::RecreateNamePlate(unit);
    CCharacterComponent::ApplyMonsterGeosets(unit->m_worldModel, unit.State().m_appearance->m_displayInfo);
    CCharacterComponent::ReplaceMonsterSkin(unit->m_worldModel, unit.State().m_appearance->m_displayInfo, unit.State().m_appearance->m_modelData);

    const CreatureModelRow* modelData = unit.State().m_appearance->m_modelData;
    const CreatureModelRow* stockModel = CreatureLooks::Stock(unit.State().m_appearance->m_displayInfo, modelData);
    unit.State().m_steps.m_footprintTextureId = stockModel ? stockModel->footprintTextureId : 0;
    unit.State().m_steps.m_footprintLength = modelData->footprintTextureWidth * 0.027777778f;
    unit.State().m_steps.m_footprintWidth = 0.027777778f * modelData->footprintTextureLength;
    unit.State().m_steps.m_footprintParticleScale = modelData->footprintParticleScale;
    Units::CheckLoopSound(unit);

    if (unit->m_obj->m_guid == CGWorldFrame::GetActiveCamera()->m_targetGUID) {
        CGGameUI::ResetCamera(unit->m_obj->m_guid);
    }

    unit->RefreshInteractIcon();

    if (unit.State().m_appearance->m_characterComponent) {
        CCharacterComponent::FreeComponent(unit.State().m_appearance->m_characterComponent);
        unit.State().m_appearance->m_characterComponent = nullptr;
        unit.State().m_clientFlags = (unit.State().m_clientFlags & ~UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_MIRROR_IMAGE_DATA_PENDING) | UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_COMPONENT_INITIALIZATION_PENDING;
    }

    unit.State().m_clientFlags = (unit.State().m_clientFlags & ~UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_MIRROR_IMAGE_DATA_PENDING) | UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_COMPONENT_INITIALIZATION_PENDING;
    Units::ApplyModelFade(unit);
    Units::ScanAuraSpellsOnDisplayUpdate(unit);
    Units::UpdateChannelEffects(unit);
    unit.State().m_clientFlags2 &= ~UNIT_CLIENT_FLAGS2::UNIT_CLIENT_FLAG2_SWIM_SMOOTHING;
    unit.State().m_facing->m_smoothSwimPitch = 0.0f;

    float facing = unit.State().m_movement->GetFacing(unit.State().m_facing->m_renderFacing);
    unit.State().m_facing->m_smoothFacing = facing;
    unit.State().m_facing->m_smoothFacingTarget = facing;
    unit.State().m_facing->m_smoothSwimRoll = 0.0f;

    if (unit.State().m_appearance->m_modelData->flags & CreatureModelRow::MODEL_FLAGS::NO_TORSO_SPLIT) {
        unit.State().m_animation.m_animFlags |= UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_NO_TORSO_SPLIT;
    } else {
        unit.State().m_animation.m_animFlags &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_NO_TORSO_SPLIT;
    }

    unit.State().m_animation.m_animFlags &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_RESET_ON_DISPLAY_CHANGE;
    unit.State().m_animation.m_specialIdleAnim = INVALID_ANIMATION;
    unit.State().m_animation.m_openingAura = 0;
    unit.State().m_animation.m_started[0] = unit.State().m_animation.m_started[1] = StartedAnim();

    if (unit.State().m_appearance->m_modelData->flags & CreatureModelRow::MODEL_FLAGS::DISABLE_HIGHLIGHT) {
        unit.State().m_clientFlags |= UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_HIGHLIGHT_SUPPRESSED;
    } else {
        unit.State().m_clientFlags &= ~UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_HIGHLIGHT_SUPPRESSED;
    }

    if (deathAnim != ANIM_COUNT) {
        Units::PlayBaseAnimation(unit, deathAnim, ANIM_PLAY_FLAGS::PLAY_NONE);
    } else {
        uint32_t currentAnim = Units::GetCurrentTorsoAnimId(unit);

        if (!currentAnim && torsoAnim != ANIM_COUNT && torsoAnim != INVALID_ANIMATION && unit.State().m_movement->IsFalling()) {
            Units::PlayBaseAnimation(unit, torsoAnim, ANIM_PLAY_FLAGS::PLAY_NONE);
        } else {
            bool dying = false;
            uint32_t playbackFlags = ANIM_PLAY_FLAGS::PLAY_NONE;

            for (CEffect* effect = unit->m_effectList; effect; effect = effect->m_next) {
                const SpellVisualKitRec* kit = effect->m_kitRec;

                if (kit && IsDeadOrDyingAnim(kit->m_animID)) {
                    if (kit->m_flags & SpellVisualKitRec::KIT_FLAGS::FORCE_SPECIFIC_ANIMATION) {
                        playbackFlags |= ANIM_PLAY_FLAGS::PLAY_FORCE_SPECIFIC_ANIMATION;
                    }

                    if (kit->m_flags & SpellVisualKitRec::KIT_FLAGS::BYPASS_ANIMATION_TIERS) {
                        playbackFlags |= ANIM_PLAY_FLAGS::PLAY_BYPASS_ANIMATION_TIERS;
                    }

                    if (kit->m_flags & SpellVisualKitRec::KIT_FLAGS::PLAY_SPECIFIC_WEAPON_SPECIAL) {
                        playbackFlags |= ANIM_PLAY_FLAGS::PLAY_SPECIFIC_WEAPON_SPECIAL;
                    }

                    if (kit->m_flags & SpellVisualKitRec::KIT_FLAGS::DO_NOT_SHEATHE_WEAPON) {
                        playbackFlags |= ANIM_PLAY_FLAGS::PLAY_DO_NOT_SHEATHE_WEAPON;
                    }

                    if (playbackFlags & ANIM_PLAY_FLAGS::PLAY_RAW_ANIMATION_ID_MASK) {
                        dying = true;
                        break;
                    }
                }
            }

            Units::PlayBaseAnimation(unit, currentAnim, dying ? playbackFlags : ANIM_PLAY_FLAGS::PLAY_NONE);
        }
    }

    if (Units::Mount(unit).m_model) {
        model->AttachToParent(Units::Mount(unit).m_model, MODEL_ATTACHMENT_ID::ATTACH_SHIELD, nullptr, 0);
    }

    Units::CreateOrDestroyObjectEffectManager(unit);
    unit.State().m_animation.m_animFlags &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_MODEL_UPDATE_IN_PROGRESS;
}

void UnitBase::ModelLoaded(CGObject_C& object, CM2Model* model) {
    Unit unit = Unit::Of(object);

    ObjectBase::ModelLoaded(object, model);

    if (unit->GetTransportGUID()) {
        C44Matrix matrix;
        MovementGetTransportMtxX(WOWGUID{ unit->GetTransportGUID() }, &matrix, unit->m_obj->m_guid, __FILE__, __LINE__);

        if (model->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) {
            model->m_frameOfReferenceMatrix = matrix;
            model->ChangeFrameOfReference(&model->m_frameOfReferenceMatrix);
        }
    }

    if (model == unit->m_worldModel) {
        unit.State().m_animation.m_animFlags &= ~UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_TORSO_BONES;

        if (model->HasBone(KEY_BONE_SPINE_LOW)) {
            unit.State().m_animation.m_animFlags |= UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_HAS_SPINE_LOW_BONE;
        }

        if (model->HasBone(KEY_BONE_HEAD)) {
            unit.State().m_animation.m_animFlags |= UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_HAS_HEAD_BONE;
        }

        if (unit.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_HAS_SPINE_LOW_BONE) {
            unit.State().m_animation.m_splitBone = KEY_BONE_SPINE_LOW;
        } else {
            unit.State().m_animation.m_splitBone = (unit.State().m_animation.m_animFlags & UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_HAS_HEAD_BONE) ? KEY_BONE_HEAD : -1;
        }

        unit->UpdateInteractIconAttach();
    } else if (model == Units::Mount(unit).m_model && !Units::Mount(unit).m_model->HasAttachment(MODEL_ATTACHMENT_ID::ATTACH_SHIELD)) {
        SysMsgPrintf(SYSMSG_ERROR, SYSMSG_FILTER_MODELS, "MOUNTDISPLAYIDNOMOUNTATTACHMENT|%d", Units::Mount(unit).m_displayId);
    }

    if (unit->m_modelFlags & OBJECT_MODEL_FLAGS::OBJECT_MODEL_FLAG_POST_INITED) {
        Units::UpdateBaseAnimation(unit, ANIM_PLAY_FLAGS::PLAY_NO_BLEND, ANIM_SELECTION_FLAGS::ALL);

        if (Animations::BehaviorOf(Units::GetCurrentTorsoAnimId(unit)) == ANIM_BIRTH) {
            unit->m_fade->m_fadeDuration = 0;
            unit->m_fade->m_alpha = unit->m_fade->m_fadeEndAlpha;
        }

        Units::UpdateObjectEffectAnimationStates(unit);
    }

    if (model == unit->GetObjectModel()) {
        Units::InitWheels(unit);
    }

    if (Units::IsSeatedInVehicle(unit)) {
        Unit vehicle = Unit::Find(WOWGUID{ unit->GetTransportGUID() });

        if (vehicle) {
            if (vehicle.State().m_vehicle && vehicle.State().m_vehicle->m_vehicleRec) {
                vehicle.State().m_vehicle->UpdateLargestPassengerBoundsRadius();
            }

            vehicle->UpdateWorldObject(0);
        }
    }

    for (const CEffect* effect = unit->m_effectList; effect; effect = effect->m_next) {
        // A newer visual held the pose before the model was there.
        if (effect->m_newerEvent && (effect->m_flags & CEffect::EFFECT_FLAGS::EFFECT_FREEZE_ANIMATION)) {
            Units::UpdateBoneSequenceFlags(unit, model, TRUE, FALSE);
            break;
        }
    }

    if (unit.State().m_spells.m_pendingModelAuraSpellId) {
        if (Units::HasAuraBySpellId(unit, unit.State().m_spells.m_pendingModelAuraSpellId)) {
            const SpellRec* spellRec = g_table<SpellRec>.Find(unit.State().m_spells.m_pendingModelAuraSpellId);

            if (spellRec) {
                const SpellVisualRec* visual = GetSpellVisual(spellRec);

                if (visual) {
                    const SpellVisualKitRec* kit = g_table<SpellVisualKitRec>.Find(visual->m_stateKit);

                    if (kit) {
                        PlaySpellVisuaKitData data(spellRec, kit, SPELL_VISUAL_KIT_STATE);
                        unit->PlaySpellVisualKit(data);
                    }
                }
            }
        }

        unit.State().m_spells.m_pendingModelAuraSpellId = 0;
    }

    if (model == unit->GetObjectModel()) {
        if (unit.State().m_vehicle && unit.State().m_vehicle->m_vehicleRec && unit.State().m_vehicle->IsMirroringAnimsToPassengers()) {
            unit.State().m_vehicle->StartMirroringAnimsToPassengers();
        }

        if (unit.State().m_vehiclePassenger && unit.State().m_vehiclePassenger->OverridesModelAnimation()) {
            unit.State().m_vehiclePassenger->StartMirroringVehicleAnims();
        }
    }
}

void UnitBase::ScaleChangeUpdate(CGObject_C& object) {
    Unit unit = Unit::Of(object);

    Units::UpdateSelectionRadius(unit);
    unit->UpdateEffectAttachments();
    unit->UpdateInteractIconScale();

    if (unit.State().m_vehicle && unit.State().m_vehicle->m_vehicleRec) {
        unit.State().m_vehicle->UpdateLargestPassengerBoundsRadius();
    }
}

void UnitBase::ScaleChangeFinished(CGObject_C& object) {
    Unit unit = Unit::Of(object);

    if (unit->m_nameDesc) {
        PlayerNameTriggerNameRegenerate(unit->m_nameDesc);
    }

    Units::UpdateSelectionRadius(unit);
    unit->UpdateEffectAttachments();
    unit->UpdateInteractIconScale();

    if (unit.State().m_vehicle && unit.State().m_vehicle->m_vehicleRec) {
        unit.State().m_vehicle->UpdateLargestPassengerBoundsRadius();
    }
}

CM2Model* UnitBase::GetObjectModel(const CGObject_C& object) {
    Unit unit = Unit::Of(object);

    if (Units::Mount(unit).m_model) {
        return Units::Mount(unit).m_model;
    }

    return unit->m_worldModel;
}

BOOL Units::HasBakedNpcTexture(Unit unit) {
    if ((unit->m_obj->m_type & TYPE_PLAYER) && unit.State().m_appearance->m_modelData && (unit.State().m_appearance->m_modelData->flags & CreatureModelRow::MODEL_FLAGS::IS_PLAYER_MODEL) && unit.State().m_appearance->m_displayInfoExtra && (unit.State().m_appearance->m_displayInfoExtra->flags & CreatureExtraRow::FLAGS::HAS_BAKED_TEXTURE)) {
        return TRUE;
    }

    return FALSE;
}

void Units::RequestMirrorImageData(Unit unit) {
    unit.State().m_clientFlags |= UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_MIRROR_IMAGE_DATA_PENDING;

    CDataStore msg;
    msg.Put(static_cast<uint32_t>(CMSG_GET_MIRROR_IMAGE_DATA));
    msg.Put(unit->m_obj->m_guid.m_guid);
    msg.Finalize();
    ClientServices::Send2(&msg);
}

HOOK_POINT("unit.model-data")
const CreatureModelRow* Units::GetModelData(Unit unit) {
    int32_t displayId = unit.State().m_appearance->m_displayId;

    if (!displayId || unit.Fields().unitFieldNativedisplayid != unit.Fields().unitFieldDisplayid) {
        displayId = unit.Fields().unitFieldDisplayid;
    }

    const CreatureDisplayRow* displayInfo = CreatureLooks::FindDisplay(displayId);

    if (!displayInfo) {
        SysMsgPrintf(SYSMSG_WARNING, SYSMSG_FILTER_WORLD, "NOCREATUREDISPLAYIDFOUND|%d", displayId);
        return nullptr;
    }

    const CreatureModelRow* modelData = Units::ModelOfLook(unit, *displayInfo);

    if (!modelData) {
        SysMsgPrintf(SYSMSG_WARNING, SYSMSG_FILTER_MODELS, "INVALIDDISPLAYMODELRECORD|%d|%d", displayInfo->modelId, displayInfo->id);
        return nullptr;
    }

    return modelData;
}

float UnitBase::GetTrueScale(const CGObject_C& object) {
    Unit unit = Unit::Of(object);

    float scale = Units::GetOwnBodyScale(unit);

    if (Units::Mount(unit).m_model) {
        return scale * unit.State().m_mountScale;
    }

    return scale;
}

BOOL Units::UsesNpcBakedTexture(Unit unit) {
    if (Units::IsActivePlayer(unit)) {
        return FALSE;
    }

    if ((unit->m_obj->m_type & TYPE_PLAYER) && unit.State().m_appearance->m_modelData && (unit.State().m_appearance->m_modelData->flags & CreatureModelRow::MODEL_FLAGS::IS_PLAYER_MODEL) && unit.State().m_appearance->m_displayInfoExtra && (unit.State().m_appearance->m_displayInfoExtra->flags & CreatureExtraRow::FLAGS::HAS_BAKED_TEXTURE)) {
        return TRUE;
    }

    if (!unit.State().m_appearance->m_displayInfoExtra && (unit->m_obj->m_type & TYPE_PLAYER) && (unit.State().m_appearance->m_modelData->flags & CreatureModelRow::MODEL_FLAGS::IS_PLAYER_MODEL)) {
        return TRUE;
    }

    return FALSE;
}

uint32_t Units::GetVoiceSex(Unit unit) {
    if (unit.State().m_appearance->m_displayInfoExtra) {
        return unit.State().m_appearance->m_displayInfoExtra->sexId;
    }

    if (unit->m_obj->m_type & TYPE_PLAYER) {
        return Player::From(unit).PlayerData().sex;
    }

    return unit.Fields().sex;
}

float Units::GetStandHeight(Unit unit) {
    const CreatureModelRow* modelData = unit.State().m_appearance->m_modelData;

    if (!modelData) {
        modelData = Units::GetModelData(unit);

        if (!modelData) {
            return 0.0f;
        }
    }

    float height = modelData->geoBox[5] - modelData->geoBox[2];
    return unit->GetTrueScale() * height;
}

FileKey UnitBase::GetModelFile(const CGObject_C& object) {
    const CreatureModelRow* modelData = Units::GetModelData(Unit::Of(object));
    return modelData ? modelData->File() : FileKey("Spells\\ErrorCube.mdx");
}

CAaBox Units::GetStandBox(Unit unit) {
    CAaBox box;
    box.b.x = 0.0f;
    box.b.y = 0.0f;
    box.b.z = 0.0f;
    box.t.x = 0.0f;
    box.t.y = 0.0f;
    box.t.z = 0.0f;

    const CreatureModelRow* modelData = unit.State().m_appearance->m_modelData;

    if (modelData || (modelData = Units::GetModelData(unit))) {
        box = CAaBox(C3Vector(modelData->geoBox[0], modelData->geoBox[1], modelData->geoBox[2]), C3Vector(modelData->geoBox[3], modelData->geoBox[4], modelData->geoBox[5]));
    }

    if (unit.Fields().unitFieldMountdisplayid > 0) {
        const CreatureDisplayRow* displayInfo = CreatureLooks::FindDisplay(Units::Mount(unit).m_displayId);

        if (displayInfo) {
            const CreatureModelRow* mountModel = CreatureLooks::ModelOf(*displayInfo);

            if (mountModel) {
                float offset = mountModel->mountHeight - (box.t.z - box.b.z) * 0.5f;
                box.b.z = box.b.z + offset;
                box.t.z = offset + box.t.z;
                box |= CAaBox(C3Vector(mountModel->geoBox[0], mountModel->geoBox[1], mountModel->geoBox[2]), C3Vector(mountModel->geoBox[3], mountModel->geoBox[4], mountModel->geoBox[5]));
            }
        }
    }

    return box;
}

// Of a model that is loaded, with its row or null.
static CAaBox BoxOf(const CreatureModelRow* row, CM2Model& model) {
    if (row && CreatureLooks::IsNewer(*row)) {
        const CAaBox box = CAaBox(C3Vector(row->geoBox[0], row->geoBox[1], row->geoBox[2]), C3Vector(row->geoBox[3], row->geoBox[4], row->geoBox[5]));

        if (box.t.x > box.b.x && box.t.y > box.b.y && box.t.z > box.b.z) {
            return box;
        }
    }

    return model.GetBoundingBox();
}

CAaBox Units::GetBodyBox(Unit unit) {
    if (!Units::Mount(unit).m_model) {
        return Units::GetOwnBodyBox(unit);
    }

    const CreatureDisplayRow* display = CreatureLooks::FindDisplay(Units::Mount(unit).m_displayId);
    return BoxOf(display ? CreatureLooks::ModelOf(*display) : nullptr, *unit->GetObjectModel());
}

CAaBox Units::GetOwnBodyBox(Unit unit) {
    return BoxOf(Units::GetModelData(unit), *unit->m_worldModel);
}

float Units::GetOwnBodyScale(Unit unit) {
    return unit.State().m_appearance->m_modelScale * unit->m_scaleModifier * unit->m_scale;
}

void Units::UpdateSelectionRadius(Unit unit) {
    CAaBox box = Units::GetStandBox(unit);
    float dx = box.t.x - box.b.x;
    float dy = box.t.y - box.b.y;

    if (fabs(dx) < 0.00000023841858f && fabs(dy) < 0.00000023841858f) {
        unit.State().m_selectionRadius = 1.2f;
        return;
    }

    unit.State().m_selectionRadius = CMath::sqrt_(dx * dx + dy * dy) * 0.5f;
    float scaled = unit->GetTrueScale() * unit.State().m_selectionRadius;
    unit.State().m_selectionRadius = CMath::sqrt_(scaled);

    if (scaled > 5.0f) {
        unit.State().m_selectionRadius = unit.State().m_selectionRadius + (scaled - 5.0f) * (scaled - 5.0f) * 0.06f;
    }

    if (unit.State().m_selectionRadius > 10.0f) {
        unit.State().m_selectionRadius = 10.0f;
    }
}

const CreatureSoundDataRec* Units::GetSoundData(Unit unit) {
    if (unit.State().m_appearance->m_soundDataOverride) {
        return unit.State().m_appearance->m_soundDataOverride;
    }

    const CreatureSoundDataRec* soundData = unit.State().m_appearance->m_soundData;

    if (soundData && unit.Fields().unitFieldPetnumber && soundData->m_creatureSoundDataIdpet > 0) {
        return g_table<CreatureSoundDataRec>.Find(soundData->m_creatureSoundDataIdpet);
    }

    return soundData;
}

void Units::ApplyGuildTabard(int32_t guildId, const WOWGUID& guid, void* param, bool apply) {
    if (!guildId || !apply) {
        return;
    }

    WOWGUID cacheGuid = WOWGUID();

    if (!g_guildInfoCache.GetRecord(guildId, cacheGuid, nullptr, nullptr, false)) {
        return;
    }

    Unit unit = Unit::Find(guid);

    if (!unit) {
        return;
    }

    int32_t emblemStyle;
    int32_t emblemColor;
    int32_t borderStyle;
    int32_t borderColor;
    int32_t background;

    if (GuildGetGuildTabard(guid, guildId, nullptr, nullptr, emblemStyle, emblemColor, borderStyle, borderColor, background) && unit.State().m_appearance->m_characterComponent) {
        unit.State().m_appearance->m_characterComponent->ApplyGuildColor(emblemStyle, emblemColor, borderStyle, borderColor, background);
    }
}

float Units::GetModelScale(Unit unit, uint32_t displayId) {
    const CreatureDisplayRow* displayInfo = CreatureLooks::FindDisplay(displayId);

    if (!displayInfo) {
        return 1.0f;
    }

    const CreatureModelRow* modelData = CreatureLooks::ModelOf(*displayInfo);

    if (!modelData) {
        return 1.0f;
    }

    return Units::GetModelScale(unit, displayInfo, modelData);
}

void Units::SetCharacterModel(Unit unit, CM2Model* model) {
    if (unit->m_worldModel == model) {
        return;
    }

    if (!Units::Mount(unit).m_model) {
        unit->CleanUpVehicleBoneAnimsBeforeObjectModelChange();
    }

    CM2Model* oldModel = unit->SetModelStart(model);
    // The new model plays nothing in place of another yet.
    std::fill(std::begin(unit.State().m_animation.m_replaced), std::end(unit.State().m_animation.m_replaced), ReplacedAnim());
    CMissile::UpdateAttachments(unit->m_obj->m_guid);
    unit->SetModelFinish(oldModel);
}

static CharacterPreferences PreferencesOf(Player player) {
    CharacterPreferences preferences;
    preferences.m_raceID = player.Fields().raceID;
    preferences.m_sexID = player.Fields().sex;
    preferences.m_classId = player.Fields().classId;
    preferences.m_skinID = player.PlayerData().skinID;
    preferences.m_faceId = player.PlayerData().faceID;
    preferences.m_hairStyleId = player.PlayerData().hairStyleID;
    preferences.m_hairColorId = player.PlayerData().hairColorID;
    preferences.m_facialHairId = player.PlayerData().facialHairStyleID;
    return preferences;
}

const CreatureModelRow* Units::ModelOfLook(Unit unit, const CreatureDisplayRow& display) {
    const CreatureModelRow* model = CreatureLooks::ModelOf(display);

    // A player that looks like a creature has the model of that creature.
    if (!(unit->m_obj->m_type & TYPE_PLAYER) || !model || !(model->flags & CreatureModelRow::MODEL_FLAGS::IS_PLAYER_MODEL) || display.extendedDisplayInfoId) {
        return model;
    }

    return CharacterChoices::BodyOf(unit->m_obj->m_guid.m_guid, PreferencesOf(Player::From(unit)), model);
}

/// Another body: the model is read, and the character is dressed at once, for it not to be missing in between.
static void RemakeUnit(CCharacterComponent& component) {
    Unit unit = Unit::From(static_cast<CGObject_C*>(component.m_data.subject.owner));
    unit->UpdateDisplayInfo(1);

    if (unit->m_worldModel && unit->m_worldModel->EnsureInitialized() && Units::InitializeComponent(unit) && unit.State().m_appearance->m_characterComponent) {
        unit.State().m_appearance->m_characterComponent->RenderPrep(1);
    }
}

/// The frames of the interface have copies of the model as it was. A server that changes the hair of a player has them told
/// at once, before the new look is there.
static void ShowUnitInFrames(CCharacterComponent& component) {
    UpdateModelForUI(Unit::From(static_cast<CGObject_C*>(component.m_data.subject.owner))->m_obj->m_guid, UI_MODEL_UPDATE_ALL);
}

CharacterSubject Units::SubjectOf(Unit unit) {
    if (!(unit->m_obj->m_type & TYPE_PLAYER)) {
        return {};
    }

    const UnitAppearance& appearance = *unit.State().m_appearance;
    const bool hasOwnBody = appearance.m_modelData && (appearance.m_modelData->flags & CreatureModelRow::MODEL_FLAGS::IS_PLAYER_MODEL);

    if (!hasOwnBody || appearance.m_displayInfoExtra || (unit.Fields().unitFieldFlags2 & UNIT_FLAGS2::UNIT_FLAG2_MIRROR_IMAGE)) {
        return { CharacterSubject::Kind::Disguised, unit->m_obj->m_guid.m_guid, unit.Object(), nullptr, &ShowUnitInFrames };
    }

    return { CharacterSubject::Kind::Itself, unit->m_obj->m_guid.m_guid, unit.Object(), &RemakeUnit, &ShowUnitInFrames };
}

int32_t Units::InitializeExtendedDisplay(Unit unit, Player player, BOOL hasDisplayInfo) {
    ComponentData data;
    data.body = unit.State().m_appearance->m_modelData;

    if (hasDisplayInfo) {
        data.preferences.m_raceID = unit.State().m_appearance->m_displayInfoExtra->raceId;
        data.preferences.m_sexID = unit.State().m_appearance->m_displayInfoExtra->sexId;
    } else {
        data.preferences.m_raceID = unit.Fields().raceID;
        data.preferences.m_sexID = unit.Fields().sex;
    }

    data.preferences.m_classId = unit.Fields().classId;

    if (player) {
        data.preferences.m_skinID = player.PlayerData().skinID;
        data.preferences.m_faceId = player.PlayerData().faceID;
        data.preferences.m_hairStyleId = player.PlayerData().hairStyleID;
        data.preferences.m_hairColorId = player.PlayerData().hairColorID;
        data.preferences.m_facialHairId = player.PlayerData().facialHairStyleID;
    } else {
        const bool dressed = data.SetCreature(*unit.State().m_appearance->m_displayInfoExtra);

        if (Players::IsXRayVisionActive() && Units::UsesNpcBakedTexture(unit)) {
            data.flags &= ~ComponentData::DATA_FLAGS::NPC_SKIN;
        } else if (!dressed) {
            return 0;
        }
    }

    data.subject = Units::SubjectOf(unit);
    data.model2 = unit->m_worldModel;
    data.flags ^= (data.flags ^ (static_cast<uint32_t>(Units::IsActivePlayer(unit)) << ComponentData::DATA_BITS::HIGH_RESOLUTION_BIT_INDEX)) & ComponentData::DATA_FLAGS::HIGH_RESOLUTION;
    STORM_ASSERT(data.model2);
    data.model2->m_refCount++;

    if (player) {
        CCharacterComponent::ValidateComponentData(&data, COMPONENT_CONTEXT_1);
    } else {
        CCharacterComponent::ValidateComponentData(&data, COMPONENT_CONTEXT_2);
    }

    // Made only here: a way out above leaves the unit without a component, not with one that has no model.
    unit.State().m_appearance->m_characterComponent = CCharacterComponent::AllocComponent();
    unit.State().m_appearance->m_characterComponent->Init(&data, nullptr);
    return 1;
}

// The units that loaded a model of the newer file of which it is not known yet whether it can be drawn on this map.
// Each is asked between two frames, where a unit may change its model, and no more than four times a second.
static std::vector<WOWGUID> s_looksToSettle;

static int32_t SettleLooks(const void* data, void* param) {
    static uint32_t s_asked = 0;
    const uint32_t now = OsGetAsyncTimeMs();

    if (s_looksToSettle.empty() || now - s_asked < 250) {
        return 1;
    }

    s_asked = now;
    std::vector<WOWGUID> units;
    units.swap(s_looksToSettle);

    for (const WOWGUID guid : units) {
        Unit unit = Unit::Find(guid);

        if (unit && !Units::SettleLook(unit)) {
            s_looksToSettle.push_back(guid);
        }
    }

    return 1;
}

void Units::SettleLookLater(WOWGUID guid) {
    static bool registered = false;

    if (!registered) {
        registered = true;
        EventRegisterEx(EVENT_ID_POLL, &SettleLooks, nullptr, EVENT_PRIORITY_NORMAL);
    }

    // A unit that comes back in range may still wait from before it left.
    if (std::find(s_looksToSettle.begin(), s_looksToSettle.end(), guid) == s_looksToSettle.end()) {
        s_looksToSettle.push_back(guid);
    }
}

int32_t Units::GetLookId(Unit unit) {
    if (!unit.State().m_appearance->m_displayId || unit.Fields().unitFieldNativedisplayid != unit.Fields().unitFieldDisplayid) {
        return unit.Fields().unitFieldDisplayid;
    }

    return unit.State().m_appearance->m_displayId;
}

bool Units::SettleLook(Unit unit) {
    const CreatureDisplayRow* display = unit.State().m_appearance->m_displayInfo;
    const CreatureModelRow* model = unit.State().m_appearance->m_modelData;

    if (!display || !model || !unit->m_worldModel) {
        return true;
    }

    if (CreatureLooks::Watch(*model, *unit->m_worldModel) == CreatureLooks::Watched::AskAgain) {
        return false;
    }

    // The model the unit loaded is no longer the one of its look: it takes its look again.
    const CreatureLook look = CreatureLooks::Find(Units::GetLookId(unit));

    if (look && Units::ModelOfLook(unit, *look.display) != model) {
        unit->UpdateDisplayInfo(1);
    }

    return true;
}

int32_t Units::InitializeComponent(Unit unit) {
    if (!unit->m_worldModel || !unit->m_worldModel->IsLoaded(0, 0)) {
        // A file that is damaged is never read: between two frames, the unit takes another model of its look.
        if (unit->m_worldModel && unit->m_worldModel->m_shared->GetLoadState() == ModelLoadState::Refused) {
            Units::SettleLookLater(unit->m_obj->m_guid);
        }

        return 0;
    }

    unit.State().m_clientFlags &= ~UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_COMPONENT_INITIALIZATION_PENDING;

    if (unit.State().m_appearance->m_characterComponent) {
        CCharacterComponent::FreeComponent(unit.State().m_appearance->m_characterComponent);
        unit.State().m_appearance->m_characterComponent = nullptr;
    }

    if (unit.Fields().unitFieldFlags2 & UNIT_FLAGS2::UNIT_FLAG2_MIRROR_IMAGE) {
        if (!(unit.State().m_clientFlags & UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_MIRROR_IMAGE_DATA_PENDING)) {
            Units::RequestMirrorImageData(unit);
        }

        unit.State().m_clientFlags |= UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_COMPONENT_INITIALIZATION_PENDING;
        return 0;
    }

    if (Units::HasBakedNpcTexture(unit)) {
        Units::InitializeExtendedDisplay(unit, Player::From(unit), 1);
    } else if (unit.State().m_appearance->m_displayInfoExtra) {
        int32_t result = Units::InitializeExtendedDisplay(unit, nullptr, 1);

        if (!result) {
            return result;
        }
    } else if ((unit->m_obj->m_type & TYPE_PLAYER) && (unit.State().m_appearance->m_modelData->flags & CreatureModelRow::MODEL_FLAGS::IS_PLAYER_MODEL)) {
        Units::InitializeExtendedDisplay(unit, Player::From(unit), 0);
    } else {
        unit.State().m_appearance->m_characterComponent = CharacterOutfits::Bare(*unit->m_worldModel, unit.State().m_appearance->m_modelData);

        if (CCharacterComponent* component = unit.State().m_appearance->m_characterComponent) {
            component->Follow(Units::SubjectOf(unit));
        }
    }

    if (!(unit->m_obj->m_type & TYPE_PLAYER) || !Players::RefreshVisibleItems(Player::From(unit))) {
        if ((!Players::IsXRayVisionActive() || !Units::UsesNpcBakedTexture(unit)) && unit.State().m_appearance->m_characterComponent && unit.State().m_appearance->m_displayInfoExtra) {
            const auto items = CreatureLooks::ItemsOf(*unit.State().m_appearance->m_displayInfoExtra, unit.State().m_appearance->m_modelData);

            for (uint32_t i = 0; i < items.size(); i++) {
                int32_t displayId = items[i];

                if (displayId) {
                    unit.State().m_appearance->m_characterComponent->AddItem(static_cast<ITEM_SLOT>(i), displayId, 0);
                }
            }
        }

        Units::AddHandItem(unit, 0);
        Units::AddHandItem(unit, 1);
        Units::AddHandItem(unit, 2);
    }

    Units::ApplyComponentItemsFromEffects(unit);

    // A model of the newer file: whether it can be drawn here is seen once it is loaded, between two frames.
    if (unit.State().m_appearance->m_modelData && CreatureLooks::IsNewer(*unit.State().m_appearance->m_modelData)) {
        Units::SettleLookLater(unit->m_obj->m_guid);
    }

    CGGameUI::UnitModelUpdate(unit->m_obj->m_guid, UI_MODEL_UPDATE_ALL);
    return 1;
}

void Units::UpdateModelScale(Unit unit, const CreatureModelRow* modelRec) {
    float oldScale = unit.State().m_appearance->m_modelScale;
    unit.State().m_appearance->m_modelScale = Units::GetModelScale(unit, unit.Fields().unitFieldDisplayid);
    float scale;

    if (modelRec) {
        scale = unit->m_scale;
    } else {
        scale = oldScale / unit.State().m_appearance->m_modelScale * unit->m_scale;
    }

    unit->CGObject_C::HandleScaleUpdate(scale);
    Units::UpdateSelectionRadius(unit);
    unit->UpdateEffectAttachments();

    if (unit.State().m_vehicle && unit.State().m_vehicle->m_vehicleRec) {
        unit.State().m_vehicle->UpdateLargestPassengerBoundsRadius();
    }
}

BOOL Packet_SMSG_FORCE_DISPLAY_UPDATE(void* param, NETMESSAGE msgId, uint32_t time, CDataStore* msg) {
    STORM_ASSERT(msgId == SMSG_FORCE_DISPLAY_UPDATE);

    SmartGUID guid;
    *msg >> guid;
    Unit unit = Unit::Find(guid);

    if (unit) {
        unit->UpdateDisplayInfo(1);
    }

    return TRUE;
}

float Units::GetScaledModelScale(Unit unit, const CreatureDisplayRow* displayInfo, const CreatureModelRow* modelData, float* modelScale) {
    float scale = unit->GetScale();

    if (scale < 1.0f) {
        scale = 1.0f;
    }

    float model = Units::GetModelScale(unit, displayInfo, modelData);

    if (modelScale) {
        *modelScale = model;
    }

    return model * scale;
}

int32_t Units::UpdateUnitCollisionBox(Unit unit, int32_t skipFitCheck, BOOL force) {
    if (unit->m_obj->m_type & TYPE_PLAYER) {
        return Players::UpdateUnitCollisionBox(Player::From(unit), skipFitCheck, force);
    }

    const CreatureDisplayRow* displayInfo;

    if (!unit.State().m_stats || !(unit.State().m_stats->m_typeFlags & CREATURE_TYPE_FLAGS::CREATURE_TYPE_FLAG_USE_MODEL_COLLISION_SIZE) || !(displayInfo = CreatureLooks::FindDisplay(unit.Fields().unitFieldNativedisplayid))) {
        unit.State().m_movement->SetCollisionBox(0.6666667f, 2.0277777f, 1.0f, 1.0f, 0);
        return 1;
    }

    float width;
    float height;
    float scale;
    float modelScale;
    const CreatureModelRow* modelData = CreatureLooks::ModelOf(*displayInfo);

    if (modelData) {
        float objectScale = unit->GetScale();

        if (objectScale < 1.0f) {
            objectScale = 1.0f;
        }

        modelScale = Units::GetModelScale(unit, unit.Fields().unitFieldNativedisplayid);
        scale = modelScale * objectScale;
        height = modelData->collisionHeight;
        width = modelData->collisionWidth;
    } else {
        modelScale = 1.0f;
        scale = 1.0f;
        height = 2.0277777f;
        width = 0.6666667f;
    }

    unit.State().m_movement->SetCollisionBox(width, height, scale, modelScale, 0);
    return 1;
}

static void CritterDisplayCacheCallback(int32_t id, const WOWGUID& guid, void* param, bool success) {
}

void Units::UpdateCritterDisplay(Unit unit) {
    if (!Units::IsHostileCritter(unit)) {
        if (unit.State().m_appearance->m_displayId) {
            unit.State().m_appearance->m_critterDisplayCreatureId = 0;
            unit.State().m_appearance->m_displayId = 0;
            unit->UpdateDisplayInfo(0);
        }

        return;
    }

    if (!GetVisibleAuraEffectDisplay() || GetVisibleAuraEffectDisplay() == unit.State().m_appearance->m_critterDisplayCreatureId) {
        ClntObjMgrObjectPtr(ClntObjMgrGetActivePlayer(), TYPE_PLAYER, __FILE__, __LINE__);

        if (!GetVisibleAuraEffectDisplay() && unit.State().m_appearance->m_critterDisplayCreatureId) {
            unit.State().m_appearance->m_critterDisplayCreatureId = 0;
            unit.State().m_appearance->m_displayId = 0;
            unit->UpdateDisplayInfo(0);
        }

        return;
    }

    WOWGUID guid = unit->m_obj->m_guid;
    CreatureStats_C* stats = g_creatureDBCache.GetRecord(GetVisibleAuraEffectDisplay(), guid, CritterDisplayCacheCallback, nullptr, true);

    if (!stats) {
        return;
    }

    uint32_t numDisplayIDs = (stats->m_displayId[3] != 0) + (stats->m_displayId[2] != 0) + (stats->m_displayId[1] != 0) + (stats->m_displayId[0] != 0);

    if (!numDisplayIDs) {
        return;
    }

    uint32_t displayIDIndex = static_cast<uint32_t>(rand()) % numDisplayIDs;
    STORM_ASSERT(displayIDIndex < numDisplayIDs);
    unit.State().m_appearance->m_critterDisplayCreatureId = GetVisibleAuraEffectDisplay();
    unit.State().m_appearance->m_displayId = stats->m_displayId[displayIDIndex];
    unit->UpdateDisplayInfo(0);
}

void Units::OnReceiveMirrorImageDataFromServer(Unit unit, CDataStore* msg) {
    unit.State().m_clientFlags &= ~UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_MIRROR_IMAGE_DATA_PENDING;

    if (!unit->m_worldModel || !unit->m_worldModel->IsLoaded(0, 0)) {
        return;
    }

    uint32_t displayId;
    msg->Get(displayId);

    if (displayId != unit.Fields().unitFieldDisplayid) {
        msg->m_read = msg->m_size;
        return;
    }

    CCharacterComponent*& component = unit.State().m_appearance->m_characterComponent;
    CharacterOutfit outfit;
    const auto read = [msg](uint32_t& number) {
        uint8_t value;
        msg->Get(value);
        number = value;
    };
    read(outfit.look.m_raceID);

    if (outfit.look.m_raceID) {
        read(outfit.look.m_sexID);
        read(outfit.look.m_classId);
        read(outfit.look.m_skinID);
        read(outfit.look.m_faceId);
        read(outfit.look.m_hairStyleId);
        read(outfit.look.m_hairColorId);
        read(outfit.look.m_facialHairId);

        uint32_t guildId;
        msg->Get(guildId);

        if (msg->failed() || !outfit.IsKnown()) {
            msg->m_read = msg->m_size;
            return;
        }

        for (uint32_t& item : outfit.items) {
            msg->Get(item);
        }

        outfit.isOwn = Units::IsActivePlayer(unit);
        // The look may have been asked for twice: the second answer takes the place of the first.
        CharacterOutfits::TakeOff(component);
        component = CharacterOutfits::Dress(*unit->m_worldModel, unit.State().m_appearance->m_modelData, outfit);
        component->Follow(Units::SubjectOf(unit));

        if (const uint32_t tabard = outfit.items.back()) {
            const ItemDisplayInfoRec* itemRec = g_table<ItemDisplayInfoRec>.Find(tabard);
            int32_t emblemStyle;
            int32_t emblemColor;
            int32_t borderStyle;
            int32_t borderColor;
            int32_t background;

            if (itemRec && (itemRec->m_flags & ItemDisplayInfoRec::DISPLAY_FLAGS::GUILD_TABARD) && GuildGetGuildTabard(unit->m_obj->m_guid, guildId, Units::ApplyGuildTabard, unit.Object(), emblemStyle, emblemColor, borderStyle, borderColor, background)) {
                component->ApplyGuildColor(emblemStyle, emblemColor, borderStyle, borderColor, background);
            }
        }
    } else if (unit.State().m_appearance->m_displayInfoExtra) {
        ComponentData data;
        data.body = unit.State().m_appearance->m_modelData;

        if (!data.SetCreature(*unit.State().m_appearance->m_displayInfoExtra)) {
            return;
        }

        CharacterOutfits::TakeOff(component);
        component = CCharacterComponent::AllocComponent();
        data.preferences.m_classId = 0;
        data.subject = Units::SubjectOf(unit);
        data.model2 = unit->m_worldModel;
        STORM_ASSERT(data.model2);
        data.model2->m_refCount++;
        unit.State().m_appearance->m_characterComponent->Init(&data, nullptr);

        if (unit.State().m_appearance->m_characterComponent && unit.State().m_appearance->m_displayInfoExtra) {
            const auto items = CreatureLooks::ItemsOf(*unit.State().m_appearance->m_displayInfoExtra, data.body);

            for (uint32_t i = 0; i < items.size(); i++) {
                int32_t itemDisplay = items[i];

                if (itemDisplay) {
                    unit.State().m_appearance->m_characterComponent->AddItem(static_cast<ITEM_SLOT>(i), itemDisplay, 0);
                }
            }
        }
    }

    Units::AddHandItem(unit, 0);
    Units::AddHandItem(unit, 1);
    Units::AddHandItem(unit, 2);
    Units::ApplyComponentItemsFromEffects(unit);
    WOWGUID guid = unit->m_obj->m_guid;
    CGGameUI::UnitModelUpdate(guid, UI_MODEL_UPDATE_ALL);
    unit.State().m_clientFlags &= ~UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_COMPONENT_INITIALIZATION_PENDING;
}

BOOL Packet_SMSG_MIRRORIMAGE_DATA(void* param, NETMESSAGE msgId, uint32_t time, CDataStore* msg) {
    STORM_ASSERT(msgId == SMSG_MIRRORIMAGE_DATA);

    WOWGUID guid;
    msg->Get(guid.m_guid);
    Unit unit = Unit::Find(guid);

    if (unit) {
        Units::OnReceiveMirrorImageDataFromServer(unit, msg);
    }

    return TRUE;
}
