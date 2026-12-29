#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <type_traits>
#include <vector>
#include "engine/models/M2Model.h"
#include "engine/base/Jobs.h"
#include "engine/base/SIMD.h"
#include "engine/graphics/camera/Camera.h"
#include "engine/graphics/particles/ParticleSystem2.h"
#include "engine/graphics/particles/RibbonEmitter.h"
#include "engine/math/C33Matrix.h"
#include "engine/math/cmath.h"
#include "engine/models/ExtraModel.h"
#include "engine/models/M2Cache.h"
#include "engine/models/M2ModelLight.h"
#include "engine/models/M2Scene.h"
#include "engine/models/ModelBoneSets.h"
#include "engine/models/ModelDraws.h"
#include "engine/models/data/ModelTracks.h"
#include "engine/storm/storm.h"

// What each frame changes in a model: its bones, its colours, its emitters, its light. M2Model.cpp has the rest of its life.

namespace {

/// What a track is worth while one sequence goes into another: `factor` is 1 where the one that goes out plays alone.
C3Vector Blend(float factor, const C3Vector& in, const C3Vector& out) {
    return ModelTrackValues::Between(in, out, factor);
}

float Blend(float factor, float in, float out) {
    return ModelTrackValues::Between(in, out, factor);
}

C4Quaternion Blend(float factor, const C4Quaternion& in, const C4Quaternion& out) {
    return C4Quaternion::Slerp(factor, in, out);
}

/**
 * Reads the tracks of a model where its sequences are: those of the file of the model, or those of its skeleton. Each has
 * the keys that came later of its own.
 */
class TrackReader {
    public:
    using LateKeys = std::vector<std::unique_ptr<const ModelSequenceKeys>>;

    /// @param wasDrawn    whether the values were read once: those that never change are then not read again
    TrackReader(const LateKeys& late, const uint32_t* loopTimes, size_t loops, bool wasDrawn)
        : m_late(late), m_first(late.empty() ? nullptr : late.front().get()), m_loopTimes(loopTimes, loops), m_keysOfStill(wasDrawn) {
    }

    /// Whether the value of a track has to be read.
    template <class T>
    bool Moves(const ModelTrack<T>& track) const {
        const size_t count = track.sequences.size();

        if (count != 1) {
            return count > 1;
        }

        const ModelSequenceKeys* const late = track.loop == ModelTrackBase::NO_LOOP ? m_first : nullptr;
        return (late ? late->Keys(track) : track.sequences[0]).times.size() > m_keysOfStill;
    }

    template <class T, class V>
    void Read(const ModelTrack<T>& track, const M2ModelBone& bone, M2ModelTrack<V>& value, const V& none) const {
        value.m_currentValue = ModelSampleTrack(track, this->At(bone.sequence), value.m_currentKey, none);

        if constexpr (!std::is_integral_v<V>) {
            if (bone.blendFactor != 0.0f && track.interpolation != ModelTrackBase::STEP && track.loop == ModelTrackBase::NO_LOOP) {
                ModelTrackTime before = this->At(bone.secondarySequence);
                before.outgoing = true;
                value.m_currentValue = Blend(bone.blendFactor, value.m_currentValue, ModelSampleTrack(track, before, value.m_secondaryKey, none));
            }
        }
    }

    /// Reads a track that has to be.
    template <class T, class V>
    void Follow(const ModelTrack<T>& track, const M2ModelBone& bone, M2ModelTrack<V>& value, const V& none) const {
        if (this->Moves(track)) {
            this->Read(track, bone, value, none);
        }
    }

    private:
    const ModelSequenceKeys* Late(uint32_t sequence) const {
        return sequence < m_late.size() ? m_late[sequence].get() : nullptr;
    }

    ModelTrackTime At(const M2ModelBoneSeq& sequence) const {
        return { sequence.m_animIndex, sequence.m_currentTime, m_loopTimes, this->Late(sequence.m_animIndex), m_first };
    }

    const LateKeys& m_late;
    /// The keys of the first sequence.
    const ModelSequenceKeys* const m_first;
    const std::span<const uint32_t> m_loopTimes;
    const size_t m_keysOfStill;
};

/// The time a sequence of a bone is at. One that does not loop stays at its end.
uint32_t TimeIn(const ModelSequence& sequence, const M2ModelBoneSeq& state, uint32_t now, bool loops) {
    if (!loops) {
        if (static_cast<int32_t>(state.m_endTime - now) <= 0) {
            const int32_t elapsed = state.m_endTime - state.m_startTime;
            const int32_t current = static_cast<int32_t>(elapsed * state.m_speed) + state.m_startOffset;
            return current < 0 ? 0 : std::min(static_cast<uint32_t>(current), sequence.duration);
        }

        if (static_cast<int32_t>(state.m_startTime - now) > 0) {
            now = state.m_startTime;
        }
    }

    if (!sequence.duration) {
        return 0;
    }

    const int32_t elapsed = now - state.m_startTime;
    return static_cast<uint32_t>(static_cast<int32_t>(elapsed * state.m_speed) + state.m_startOffset) % sequence.duration;
}

/// The bone a light is on: the first one for a light on none.
uint16_t BoneOf(const ModelLight& light) {
    return light.bone == 0xFFFF ? 0 : light.bone;
}

} // namespace

/**
 * What the original's AnimateST does for a model alone, and for the attached models too: gives the emitters of ribbons and
 * particles their new values and moves them, and places the cameras. Runs inside a loop of Jobs after AnimateMT, one
 * model with all that is attached to it at a time, so it only writes the model, its cameras and its emitters. The
 * emitters that need the game, a new model or memory are left to AnimateST.
 */
void CM2Model::AnimateParts() {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        return;
    }

    const ModelData& data = this->m_shared->Model();
    const TrackReader tracks(this->m_shared->SequenceKeys(), this->m_loops, data.skeleton->globalLoops.size(), this->m_uint90 != 0);
    CM2Model* parent = this->m_attachParent;

    if (parent) {
        this->m_runtimeFlags ^= (this->m_runtimeFlags ^ parent->m_runtimeFlags) & M2_FLAGS::M2_WORLD_TRANSFORM_VALID;
    }

    uint32_t time = this->m_scene->m_time;
    uint32_t elapsed = time - this->m_lastEmitterTime;
    float deltaTime = elapsed * 0.001f;
    this->m_emitterDelta = deltaTime;
    this->m_lastEmitterTime = time;

    for (uint32_t i = 0; this->m_ribbonEmitters && i < data.ribbons.size(); i++) {
        const ModelRibbon& ribbonData = data.ribbons[i];
        CRibbonEmitter* emitter = this->m_ribbonEmitters[i];
        M2ModelRibbon* ribbon = &this->m_ribbons[i];

        if (tracks.Moves(ribbonData.color)) {
            emitter->SetColor(ribbon->m_colorTrack.m_currentValue.x, ribbon->m_colorTrack.m_currentValue.y, ribbon->m_colorTrack.m_currentValue.z);
        }

        emitter->SetAlpha(ribbon->m_alphaTrack.m_currentValue, this->m_effectiveAlpha);

        if (tracks.Moves(ribbonData.heightAbove)) {
            emitter->SetAbove(ribbon->m_heightAboveTrack.m_currentValue);
        }

        if (tracks.Moves(ribbonData.heightBelow)) {
            emitter->SetBelow(ribbon->m_heightBelowTrack.m_currentValue);
        }

        if (tracks.Moves(ribbonData.textureSlot)) {
            emitter->SetTexSlot(ribbon->m_textureSlotTrack.m_currentValue);
        }

        C44Matrix transform = this->m_boneMatrices[ribbonData.bone];
        transform.Translate(ribbonData.position);
        transform *= this->m_scene->m_viewInv;

        emitter->SetDataEnabled(ribbon->m_visibilityTrack.m_currentValue != 0);

        if (this->m_runtimeFlags & M2_FLAGS::M2_WORLD_TRANSFORM_VALID) {
            emitter->SetPos(transform, C3Vector(0.0f, 0.0f, 0.0f), this->m_frameOfReference);
            emitter->Update(deltaTime, ribbon->m_visibilityTrack.m_currentValue == 0);
        }
    }

    for (uint32_t i = 0; i < data.cameras.size(); i++) {
        M2ModelCamera* camera = &this->m_cameras[i];
        const ModelCamera& cameraData = data.cameras[i];

        if (!camera->m_camera) {
            continue;
        }

        C3Vector position;
        position.x = camera->m_positionTrack.m_currentValue.x + cameraData.positionBase.x;
        position.y = cameraData.positionBase.y + camera->m_positionTrack.m_currentValue.y;
        position.z = cameraData.positionBase.z + camera->m_positionTrack.m_currentValue.z;
        DataMgrSetCoord(std::bit_cast<HDATAMGR>(camera->m_camera), 7, position * this->m_matrixF4 * this->m_scene->m_viewInv);

        C3Vector target;
        target.x = cameraData.targetPositionBase.x + camera->m_targetTrack.m_currentValue.x;
        target.y = camera->m_targetTrack.m_currentValue.y + cameraData.targetPositionBase.y;
        target.z = camera->m_targetTrack.m_currentValue.z + cameraData.targetPositionBase.z;
        DataMgrSetCoord(std::bit_cast<HDATAMGR>(camera->m_camera), 8, target * this->m_matrixF4 * this->m_scene->m_viewInv);

        DataMgrSetFloat(std::bit_cast<HDATAMGR>(camera->m_camera), 5, camera->m_rollTrack.m_currentValue);

        if (tracks.Moves(cameraData.fieldOfViewTrack)) {
            DataMgrSetFloat(std::bit_cast<HDATAMGR>(camera->m_camera), 4, camera->m_fieldOfViewTrack.m_currentValue);
        }
    }

    for (uint32_t i = 0; this->m_particleEmitters && i < data.emitters.size(); i++) {
        this->AnimateParticleEmitter(i);
    }

    for (CM2Model* child = this->m_attachList; child; child = child->m_attachNext) {
        if (!this->IsAttachmentHidden(child)) {
            child->AnimateParts();
        }
    }
}

void CM2Model::AnimateST() {
    JOBS_ASSERT_SERIAL();

    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        return;
    }

    const ModelData& data = this->m_shared->Model();
    CM2Model* parent = this->m_attachParent;

    if (parent) {
        this->m_runtimeFlags ^= (this->m_runtimeFlags ^ parent->m_runtimeFlags) & M2_FLAGS::M2_WORLD_TRANSFORM_VALID;
    }

    this->TakeLighting();

    for (uint32_t i = 0; i < data.lights.size(); i++) {
        M2ModelLight* light = &this->m_lights[i];
        const ModelLight& lightData = data.lights[i];
        const C44Matrix& boneMatrix = this->m_boneMatrices[BoneOf(lightData)];
        BOOL visible;

        if (light->m_enabled && light->m_visibilityTrack.m_currentValue) {
            visible = 1;

            if (lightData.type == M2LIGHT_POINT) {
                light->m_light.SetPosition(lightData.position * boneMatrix * this->m_scene->m_viewInv);
            } else {
                float x = -boneMatrix.c0;
                float y = -boneMatrix.c1;
                float z = -boneMatrix.c2;
                C44Matrix& view = this->m_scene->m_viewInv;
                float dy = view.c1 * z + view.b1 * y + view.a1 * x;
                float dz = view.c2 * z + view.b2 * y + view.a2 * x;
                float dx = x * view.a0 + (y * view.b0 + z * view.c0);
                light->m_light.SetDirection(C3Vector(dx, dy, dz));
            }
        } else {
            visible = 0;
        }

        light->m_light.SetVisible(visible);
        light->m_light.m_stamp = this->m_scene->m_frameStamp;
    }

    for (uint32_t i = 0; this->m_particleEmitters && i < data.emitters.size(); i++) {
        if (this->m_particles[i].m_serialUpdate) {
            this->UpdateParticles(i);
        }
    }

    if (this->m_runtimeFlags & M2_FLAGS::M2_DRAW_ENABLED) {
        this->m_shownStamp = this->m_scene->m_frameStamp;
        CM2Model** head = &this->m_scene->m_drawList;
        this->m_drawPrev = head;
        this->m_drawNext = *head;
        *head = this;

        if (this->m_drawNext) {
            this->m_drawNext->m_drawPrev = &this->m_drawNext;
        }
    }

    if ((this->m_runtimeFlags & M2_FLAGS::M2_HAS_ACTIVE_PARTICLES) && (this->m_runtimeFlags & M2_FLAGS::M2_PARTICLES_ENABLED)) {
        CM2Model** head = &this->m_scene->m_particleList;
        this->m_particlePrev = head;
        this->m_particleNext = *head;
        *head = this;

        if (this->m_particleNext) {
            this->m_particleNext->m_particlePrev = &this->m_particleNext;
        }
    }

    for (CM2Model* child = this->m_attachList; child; child = child->m_attachNext) {
        if (!this->IsAttachmentHidden(child)) {
            child->AnimateST();
        }
    }

    if (this->m_effectiveAlpha == 1.0f) {
        this->m_uint90 = 1;
    }
}

void CM2Model::AnimateParticlesMT() {
    const ModelData& data = this->m_shared->Model();
    const TrackReader tracks(this->m_shared->SequenceKeys(), this->m_loops, data.skeleton->globalLoops.size(), this->m_uint90 != 0);

    for (uint32_t i = 0; this->m_particleEmitters && i < data.emitters.size(); i++) {
        const ModelEmitter& emitterData = data.emitters[i];
        const M2ModelBone& bone = this->m_bones[emitterData.bone];
        CParticleEmitter2* emitter = this->m_particleEmitters[i];
        M2ModelParticle* particle = &this->m_particles[i];

        tracks.Follow(emitterData.visible, bone, particle->m_visibilityTrack, uint8_t{ 1 });

        particle->m_emitting = particle->m_visibilityTrack.m_currentValue && !this->IsMuted(emitterData) && (emitter->m_flags & CParticleEmitter2::RUNTIME_FLAGS::USER_ENABLED);
        particle->m_active = particle->m_emitting || emitter->HasLiveParticles();
        this->m_runtimeFlags |= static_cast<uint32_t>(particle->m_active) << M2_BITS::M2_BIT_HAS_ACTIVE_PARTICLES;

        if (!particle->m_visibilityTrack.m_currentValue && this->m_uint90) {
            continue;
        }

        tracks.Follow(emitterData.speed, bone, particle->m_speedTrack, 0.0f);
        tracks.Follow(emitterData.variation, bone, particle->m_variationTrack, 0.0f);
        tracks.Follow(emitterData.latitude, bone, particle->m_latitudeTrack, 0.0f);
        tracks.Follow(emitterData.longitude, bone, particle->m_longitudeTrack, 0.0f);
        tracks.Follow(emitterData.gravity, bone, particle->m_gravityTrack, 0.0f);
        tracks.Follow(emitterData.life, bone, particle->m_lifeTrack, 0.0f);
        tracks.Follow(emitterData.emissionRate, bone, particle->m_emissionRateTrack, 0.0f);
        tracks.Follow(emitterData.width, bone, particle->m_widthTrack, 0.0f);
        tracks.Follow(emitterData.length, bone, particle->m_lengthTrack, 0.0f);
        tracks.Follow(emitterData.zSource, bone, particle->m_zsourceTrack, 0.0f);
    }
}

void CM2Model::AnimateTextureTransformsMT() {
    static const C3Vector center(0.5f, 0.5f, 0.0f);
    const ModelData& data = this->m_shared->Model();
    const TrackReader tracks(this->m_shared->SequenceKeys(), this->m_loops, data.skeleton->globalLoops.size(), this->m_uint90 != 0);

    for (uint32_t i = 0; i < data.textureTransforms.size(); i++) {
        C44Matrix* matrix = &this->m_textureMatrices[i];
        const ModelTextureTransform& transformData = data.textureTransforms[i];
        M2ModelTextureTransform* transform = &this->m_textureTransforms[i];

        matrix->Identity();

        if (!transformData.rotation.sequences.empty()) {
            C4Quaternion rotation;
            rotation.x = 0.0f;
            rotation.y = 0.0f;
            rotation.z = 0.0f;
            rotation.w = 1.0f;
            tracks.Read(transformData.rotation, *this->m_bones, transform->m_rotation, rotation);
            matrix->Translate(center);
            matrix->Rotate(transform->m_rotation.m_currentValue);
            matrix->Translate(C3Vector(-center.x, -center.y, -center.z));
        }

        if (!transformData.scale.sequences.empty()) {
            tracks.Read(transformData.scale, *this->m_bones, transform->m_scaling, C3Vector(1.0f, 1.0f, 1.0f));
            matrix->Translate(center);
            matrix->Scale(transform->m_scaling.m_currentValue);
            matrix->Translate(C3Vector(-center.x, -center.y, -center.z));
        }

        if (!transformData.translation.sequences.empty()) {
            tracks.Read(transformData.translation, *this->m_bones, transform->m_translation, C3Vector(0.0f, 0.0f, 0.0f));
            matrix->Translate(transform->m_translation.m_currentValue);
        }
    }
}

/// Moves the only matrix of a model whose bones do not, and the time of its sequence, which its tracks may follow.
void CM2Model::AnimateRoot(uint32_t delta) {
    M2ModelBone* bone = this->m_bones;
    const uint16_t sequenceIndex = bone->sequence.m_sequenceIndex;

    if (sequenceIndex != 0xFFFF) {
        if (this->m_lastAnimTime) {
            bone->sequence.m_startTime += delta;
            bone->sequence.m_endTime += delta;
        }

        const ModelSequence& sequence = this->m_shared->Model().skeleton->sequences[sequenceIndex];
        bone->sequence.m_currentTime = TimeIn(sequence, bone->sequence, this->m_scene->m_time, !(sequence.flags & ModelSequence::F_NOT_LOOPING));
        bone->sequence.m_animIndex = bone->sequence.m_sequenceIndex;
        bone->sequence.m_sourceBoneIndex = 0;
    }

    *this->m_boneMatrices = this->m_matrixF4;
}

void CM2Model::TakeBonesOfBody(uint32_t delta) {
    const ExtraModelBones& bones = *this->m_onBody->bones;
    const CM2Model& body = *this->m_attachParent;
    const ModelData& data = this->m_shared->Model();
    const size_t boneCount = bones.ofBody.size();
    this->AnimateRoot(delta);

    for (size_t i = 0; i < boneCount; i++) {
        this->m_boneMatrices[i] = bones.ofBody[i] == ExtraModelBones::BODY ? this->m_matrixF4 : body.m_boneMatrices[bones.ofBody[i]];
    }

    // What hangs on a bone reads its time. No bone of its own plays anything.
    if (!data.lights.empty() || !data.ribbons.empty() || !data.emitters.empty()) {
        for (size_t i = 1; i < boneCount; i++) {
            this->m_bones[i].sequence.m_currentTime = this->m_bones->sequence.m_currentTime;
            this->m_bones[i].sequence.m_animIndex = this->m_bones->sequence.m_animIndex;
            this->m_bones[i].sequence.m_sourceBoneIndex = this->m_bones->sequence.m_sourceBoneIndex;
        }
    }

    // The same matrices may be there for the GPU already: those of the body, or of another piece of this file.
    if (bones.isSameOrder) {
        this->m_bonePlace = body.m_bonePlace;
        return;
    }

    for (const CM2Model* other = body.m_attachList; other != this; other = other->m_attachNext) {
        if (other->IsExtraModel() && &other->m_shared->Whole() == &this->m_shared->Whole() && other->m_frameStamp == this->m_scene->m_frameStamp) {
            this->m_bonePlace = other->m_bonePlace;
            return;
        }
    }
}

void CM2Model::AnimateMTSimple(const C44Matrix* view, const C3Vector& diffuse, const C3Vector& emissive, float parentEffectiveAlpha, float parentAlpha) {
    uint32_t flags = this->m_runtimeFlags;

    if (!(flags & M2_FLAGS::M2_INITIALIZED) || this->m_frameStamp == this->m_scene->m_frameStamp) {
        return;
    }

    const ModelData& data = this->m_shared->Model();
    const SkeletonData& skeleton = *data.skeleton;
    const TrackReader tracks(this->m_shared->SequenceKeys(), this->m_loops, skeleton.globalLoops.size(), this->m_uint90 != 0);
    CM2Model* parent = this->m_attachParent;

    if (parent) {
        uint32_t drawn = (parent->m_runtimeFlags & M2_FLAGS::M2_DRAW_ENABLED) && (flags & M2_FLAGS::M2_ATTACHED_DRAW_ENABLED);
        this->m_runtimeFlags = (this->m_runtimeFlags & ~M2_FLAGS::M2_DRAW_ENABLED) | (drawn << M2_BITS::M2_BIT_DRAW_ENABLED);
        uint32_t particles = (parent->m_runtimeFlags & M2_FLAGS::M2_PARTICLES_ENABLED) && (this->m_runtimeFlags & M2_FLAGS::M2_ATTACHED_PARTICLES_ENABLED);
        this->m_runtimeFlags = (this->m_runtimeFlags & ~M2_FLAGS::M2_PARTICLES_ENABLED) | (particles << M2_BITS::M2_BIT_PARTICLES_ENABLED);
        this->m_frameOfReference = parent->m_frameOfReference;
    }

    if (data.flags & ModelData::F_OWN_TINT_ONLY) {
        this->m_effectiveAlpha = this->m_fadeAlpha;
        this->m_diffuseColor.x = this->m_diffuseTintR;
        this->m_diffuseColor.y = this->m_diffuseTintG;
        this->m_diffuseColor.z = this->m_diffuseTintB;
        this->m_alpha = this->m_baseAlpha * this->m_fadeAlpha;
        this->m_emissiveColor.x = this->m_emissiveTintR;
        this->m_emissiveColor.y = this->m_emissiveTintG;
        this->m_emissiveColor.z = this->m_emissiveTintB;
    } else {
        this->m_diffuseColor.x = diffuse.x * this->m_diffuseTintR;
        this->m_diffuseColor.y = this->m_diffuseTintG * diffuse.y;
        this->m_diffuseColor.z = this->m_diffuseTintB * diffuse.z;
        this->m_emissiveColor.x = this->m_emissiveTintR;
        this->m_emissiveColor.y = this->m_emissiveTintG;
        this->m_emissiveColor.z = this->m_emissiveTintB;

        uint32_t current = this->m_runtimeFlags;

        if (current & M2_FLAGS::M2_IGNORE_PARENT_EFFECTIVE_ALPHA) {
            this->m_effectiveAlpha = this->m_fadeAlpha;
        } else {
            this->m_effectiveAlpha = parentEffectiveAlpha * this->m_fadeAlpha;
        }

        this->m_alpha = this->m_baseAlpha * parentAlpha * this->m_fadeAlpha;

        if (!(current & M2_FLAGS::M2_IGNORE_PARENT_EMISSIVE)) {
            this->m_emissiveColor.x = this->m_emissiveColor.x + emissive.x;
            this->m_emissiveColor.y = emissive.y + this->m_emissiveColor.y;
            this->m_emissiveColor.z = emissive.z + this->m_emissiveColor.z;
        }
    }

    for (uint32_t i = 0; i < skeleton.globalLoops.size(); i++) {
        const uint32_t length = skeleton.globalLoops[i];
        uint32_t time = 0;

        if (length) {
            time = (this->m_scene->m_time - this->m_loopOrigin) % length;
        }

        this->m_loops[i] = time;
    }

    this->m_matrixF4 = this->m_worldTransform * *view;

    CM2Model* attachParent = this->m_attachParent;

    if (!attachParent || (attachParent->m_creationFlags & INSTANCE_FLAGS::INSTANCE_DISABLE_DEPTH_SORT_AND_CHILD_INHERITANCE)) {
        this->m_scaleSq = this->m_matrixF4.d2 * this->m_matrixF4.d2 + this->m_matrixF4.d1 * this->m_matrixF4.d1 + this->m_matrixF4.d0 * this->m_matrixF4.d0;
    } else {
        this->m_scaleSq = attachParent->m_scaleSq;
    }

    uint32_t delta = 0;

    if (this->m_lastAnimTime && this->m_scene->m_time) {
        uint32_t time = this->m_scene->m_time;
        delta = time - this->m_lastAnimTime;
        this->m_lastAnimTime = time;
    }

    this->AnimateRoot(delta);
    this->BonesChanged();
    this->PlaceBonesEarly();

    for (uint32_t i = 0; i < data.textureWeights.size(); i++) {
        tracks.Follow(data.textureWeights[i], *this->m_bones, this->m_textureWeights[i], 1.0f);
    }

    this->AnimateTextureTransformsMT();

    this->m_runtimeFlags &= ~M2_FLAGS::M2_HAS_ACTIVE_PARTICLES;

    if (this->m_attachments || this->m_attachList) {
        this->AnimateAttachmentsMT();
    }

    this->m_frameStamp = this->m_scene->m_frameStamp;
}

void CM2Model::AnimateAttachmentsMT() {
    const SkeletonData& skeleton = *this->m_shared->Model().skeleton;
    const TrackReader tracks(*this->m_shared->m_skeletonKeys, this->m_loops, skeleton.globalLoops.size(), this->m_uint90 != 0);

    for (uint32_t i = 0; i < skeleton.attachments.size(); i++) {
        const ModelAttachment& attachment = skeleton.attachments[i];
        tracks.Follow(attachment.visible, this->m_bones[attachment.bone], this->m_attachments[i], uint8_t{ 1 });
    }

    for (CM2Model* child = this->m_attachList; child; child = child->m_attachNext) {
        C44Matrix matrix;

        if (child->m_attachmentIndex == 0xFFFF) {
            if (!(child->m_runtimeFlags & M2_FLAGS::M2_ATTACHED_TO_ROOT)) {
                continue;
            }

            matrix = child->IsExtraModel() ? this->m_matrixF4 : *this->m_boneMatrices;
        } else {
            if (!this->m_attachments[child->m_attachmentIndex].m_currentValue) {
                continue;
            }

            const ModelAttachment& attachment = skeleton.attachments[child->m_attachmentIndex];
            matrix = this->m_boneMatrices[attachment.bone];
            matrix.Translate(attachment.position);
        }

        if (child->m_runtimeFlags & M2_FLAGS::M2_STATIC_SINGLE_BONE_OPTIMIZED) {
            child->AnimateMTSimple(&matrix, this->m_diffuseColor, this->m_emissiveColor, this->m_effectiveAlpha, this->m_alpha);
        } else {
            child->AnimateMT(&matrix, this->m_diffuseColor, this->m_emissiveColor, this->m_effectiveAlpha, this->m_alpha);
        }
    }
}

void CM2Model::AnimateMT(const C44Matrix* view, const C3Vector& diffuse, const C3Vector& emissive, float parentEffectiveAlpha, float parentAlpha) {
    uint32_t flags = this->m_runtimeFlags;

    if (!(flags & M2_FLAGS::M2_INITIALIZED) || this->m_frameStamp == this->m_scene->m_frameStamp) {
        return;
    }

    const ModelData& data = this->m_shared->Model();
    const SkeletonData& skeleton = *data.skeleton;
    const TrackReader tracks(this->m_shared->SequenceKeys(), this->m_loops, skeleton.globalLoops.size(), this->m_uint90 != 0);
    const TrackReader skeletonTracks(*this->m_shared->m_skeletonKeys, this->m_loops, skeleton.globalLoops.size(), this->m_uint90 != 0);
    const ModelBones& bones = skeleton.bones;
    const uint32_t boneCount = bones.Count();
    CM2Model* parent = this->m_attachParent;
    const ModelBoneSets* const boneSets = this->m_boneSets.get();

    if (boneSets) {
        this->m_boneSets->Update();
    }

    if (parent) {
        uint32_t drawn = (parent->m_runtimeFlags & M2_FLAGS::M2_DRAW_ENABLED) && (flags & M2_FLAGS::M2_ATTACHED_DRAW_ENABLED);
        this->m_runtimeFlags = (this->m_runtimeFlags & ~M2_FLAGS::M2_DRAW_ENABLED) | (drawn << M2_BITS::M2_BIT_DRAW_ENABLED);
        uint32_t particles = (parent->m_runtimeFlags & M2_FLAGS::M2_PARTICLES_ENABLED) && (this->m_runtimeFlags & M2_FLAGS::M2_ATTACHED_PARTICLES_ENABLED);
        this->m_runtimeFlags = (this->m_runtimeFlags & ~M2_FLAGS::M2_PARTICLES_ENABLED) | (particles << M2_BITS::M2_BIT_PARTICLES_ENABLED);
        this->m_frameOfReference = parent->m_frameOfReference;
    }

    if (data.flags & ModelData::F_OWN_TINT_ONLY) {
        this->m_effectiveAlpha = this->m_fadeAlpha;
        this->m_diffuseColor.x = this->m_diffuseTintR;
        this->m_diffuseColor.y = this->m_diffuseTintG;
        this->m_diffuseColor.z = this->m_diffuseTintB;
        this->m_alpha = this->m_baseAlpha * this->m_fadeAlpha;
        this->m_emissiveColor.x = this->m_emissiveTintR;
        this->m_emissiveColor.y = this->m_emissiveTintG;
        this->m_emissiveColor.z = this->m_emissiveTintB;
    } else {
        this->m_diffuseColor.x = diffuse.x * this->m_diffuseTintR;
        this->m_diffuseColor.y = this->m_diffuseTintG * diffuse.y;
        this->m_diffuseColor.z = this->m_diffuseTintB * diffuse.z;
        this->m_emissiveColor.x = this->m_emissiveTintR;
        this->m_emissiveColor.y = this->m_emissiveTintG;
        this->m_emissiveColor.z = this->m_emissiveTintB;

        uint32_t current = this->m_runtimeFlags;

        if (current & M2_FLAGS::M2_IGNORE_PARENT_EFFECTIVE_ALPHA) {
            this->m_effectiveAlpha = this->m_fadeAlpha;
        } else {
            this->m_effectiveAlpha = parentEffectiveAlpha * this->m_fadeAlpha;
        }

        this->m_alpha = this->m_baseAlpha * parentAlpha * this->m_fadeAlpha;

        if (!(current & M2_FLAGS::M2_IGNORE_PARENT_EMISSIVE)) {
            this->m_emissiveColor.x = emissive.x + this->m_emissiveColor.x;
            this->m_emissiveColor.y = emissive.y + this->m_emissiveColor.y;
            this->m_emissiveColor.z = emissive.z + this->m_emissiveColor.z;
        }
    }

    for (uint32_t i = 0; i < skeleton.globalLoops.size(); i++) {
        const uint32_t length = skeleton.globalLoops[i];
        uint32_t time = 0;

        if (length) {
            time = (this->m_scene->m_time - this->m_loopOrigin) % length;
        }

        this->m_loops[i] = time;
    }

    this->m_matrixF4 = this->m_worldTransform * *view;

    CM2Model* attachParent = this->m_attachParent;

    if (!attachParent || (attachParent->m_creationFlags & INSTANCE_FLAGS::INSTANCE_DISABLE_DEPTH_SORT_AND_CHILD_INHERITANCE)) {
        this->m_scaleSq = this->m_matrixF4.d2 * this->m_matrixF4.d2 + this->m_matrixF4.d1 * this->m_matrixF4.d1 + this->m_matrixF4.d0 * this->m_matrixF4.d0;
    } else {
        this->m_scaleSq = attachParent->m_scaleSq;
    }

    C44Matrix parentTransform;
    C44Matrix local;
    C3Vector scale;
    uint32_t delta = 0;

    if (this->m_lastAnimTime && this->m_scene->m_time) {
        uint32_t time = this->m_scene->m_time;
        delta = time - this->m_lastAnimTime;
        this->m_lastAnimTime = time;
    }

    this->BonesChanged();

    // An extra model has no bones to animate: those of its parent are done.
    const bool isExtra = this->IsExtraModel() && this->m_onBody->bones;

    if (isExtra) {
        this->TakeBonesOfBody(delta);
    } else if (!boneCount) {
        this->AnimateRoot(delta);
    }

    for (uint32_t boneIndex = 0; !isExtra && boneIndex < boneCount; boneIndex++) {
        M2ModelBone* bone = &this->m_bones[boneIndex];
        const uint16_t parentIndex = bones.parent[boneIndex];
        const C3Vector& pivot = bones.pivot[boneIndex];

        if (bone->sequence.m_sequenceIndex != 0xFFFF) {
            if (this->m_lastAnimTime) {
                bone->sequence.m_startTime += delta;
                bone->sequence.m_endTime += delta;
            }

            const ModelSequence& sequence = skeleton.sequences[bone->sequence.m_sequenceIndex];
            bone->sequence.m_currentTime = TimeIn(sequence, bone->sequence, this->m_scene->m_time, !(sequence.flags & ModelSequence::F_NOT_LOOPING));
            bone->sequence.m_animIndex = bone->sequence.m_sequenceIndex;
            bone->sequence.m_sourceBoneIndex = boneIndex;
        } else {
            if (parentIndex >= boneCount) {
                if (boneIndex) {
                    bone->sequence.m_currentTime = this->m_bones->sequence.m_currentTime;
                    bone->sequence.m_animIndex = this->m_bones->sequence.m_animIndex;
                    bone->sequence.m_sourceBoneIndex = this->m_bones->sequence.m_sourceBoneIndex;
                } else {
                    // The first bone always plays something, unless the skeleton has no sequence.
                    STORM_ASSERT(skeleton.sequences.empty());
                }
            } else {
                M2ModelBone* parentBone = &this->m_bones[parentIndex];
                bone->sequence.m_currentTime = parentBone->sequence.m_currentTime;
                bone->sequence.m_animIndex = parentBone->sequence.m_animIndex;
                bone->sequence.m_sourceBoneIndex = parentBone->sequence.m_sourceBoneIndex;
            }
        }

        if (bone->secondarySequence.m_sequenceIndex == 0xFFFF) {
            if (parentIndex >= boneCount) {
                if (!boneIndex) {
                    bone->secondarySequence.m_currentTime = bone->sequence.m_currentTime;
                    bone->secondarySequence.m_animIndex = bone->sequence.m_animIndex;
                } else {
                    bone->secondarySequence.m_currentTime = this->m_bones->secondarySequence.m_currentTime;
                    bone->secondarySequence.m_animIndex = this->m_bones->secondarySequence.m_animIndex;
                }
            } else {
                M2ModelBone* parentBone = &this->m_bones[parentIndex];
                bone->secondarySequence.m_currentTime = parentBone->secondarySequence.m_currentTime;
                bone->secondarySequence.m_animIndex = parentBone->secondarySequence.m_animIndex;
            }
        } else {
            if (this->m_lastAnimTime) {
                bone->secondarySequence.m_startTime += delta;
                bone->secondarySequence.m_endTime += delta;
            }

            const ModelSequence& sequence = skeleton.sequences[bone->secondarySequence.m_sequenceIndex];
            bone->secondarySequence.m_currentTime = TimeIn(sequence, bone->secondarySequence, this->m_scene->m_time, !(sequence.flags & ModelSequence::F_SECOND_NOT_LOOPING));
            bone->secondarySequence.m_animIndex = bone->secondarySequence.m_sequenceIndex;

            if (static_cast<int32_t>(this->m_scene->m_time - bone->blendEndTime) >= 0) {
                bone->secondarySequence.m_sequenceIndex = 0xFFFF;
            }
        }

        if (bone->sequence.m_sequenceIndex == 0xFFFF && bone->secondarySequence.m_sequenceIndex == 0xFFFF) {
            if (parentIndex < boneCount) {
                bone->blendFactor = this->m_bones[parentIndex].blendFactor;
            } else if (boneIndex) {
                bone->blendFactor = this->m_bones->blendFactor;
            } else {
                bone->blendFactor = 0.0f;
            }
        } else {
            int32_t remaining = bone->blendEndTime - this->m_scene->m_time;

            if (remaining <= 0 || (bone->sequence.m_currentTime == bone->secondarySequence.m_currentTime && bone->sequence.m_animIndex == bone->secondarySequence.m_animIndex)) {
                bone->blendFactor = 0.0f;
            } else {
                float t = remaining * bone->invBlendDuration;

                if (t < 0.0f) {
                    bone->blendFactor = 0.0f * bone->blendWeightMax;
                } else if (t <= 1.0f) {
                    bone->blendFactor = t * ((3.0f - (t + t)) * t) * bone->blendWeightMax;
                } else {
                    bone->blendFactor = 1.0f * bone->blendWeightMax;
                }
            }
        }

        const uint32_t boneFlags = bones.flags[boneIndex] | bone->flags;
        const C44Matrix* parentMatrix;

        if (parentIndex == ModelBones::NO_PARENT) {
            parentMatrix = &this->m_matrixF4;
        } else {
            STORM_ASSERT(parentIndex < boneIndex);
            parentMatrix = &this->m_boneMatrices[parentIndex];

            if (boneFlags & ModelBones::F_IGNORE_PARENT_PARTS) {
                parentTransform = this->m_boneMatrices[parentIndex];
                parentMatrix = &parentTransform;
                const C3Vector place = pivot * parentTransform;
                C3Vector& rowA = *reinterpret_cast<C3Vector*>(&parentTransform.a0);
                C3Vector& rowB = *reinterpret_cast<C3Vector*>(&parentTransform.b0);
                C3Vector& rowC = *reinterpret_cast<C3Vector*>(&parentTransform.c0);
                const C44Matrix& world = this->m_matrixF4;

                switch (boneFlags & ModelBones::F_IGNORE_PARENT_ROTATION_SCALE) {
                    case ModelBones::F_IGNORE_PARENT_SCALE: {
                        rowA.NormalizeSafe();
                        rowB.NormalizeSafe();
                        rowC.NormalizeSafe();
                        float lengthA = CMath::sqrt_(world.a2 * world.a2 + world.a1 * world.a1 + world.a0 * world.a0);
                        parentTransform.a0 = parentTransform.a0 * lengthA;
                        parentTransform.a1 = parentTransform.a1 * lengthA;
                        parentTransform.a2 = lengthA * parentTransform.a2;
                        float lengthB = CMath::sqrt_(world.b2 * world.b2 + world.b1 * world.b1 + world.b0 * world.b0);
                        parentTransform.b0 = parentTransform.b0 * lengthB;
                        parentTransform.b1 = parentTransform.b1 * lengthB;
                        parentTransform.b2 = lengthB * parentTransform.b2;
                        float lengthC = CMath::sqrt_(world.c2 * world.c2 + world.c1 * world.c1 + world.c0 * world.c0);
                        parentTransform.c0 = parentTransform.c0 * lengthC;
                        parentTransform.c1 = parentTransform.c1 * lengthC;
                        parentTransform.c2 = lengthC * parentTransform.c2;
                        break;
                    }

                    case ModelBones::F_IGNORE_PARENT_ROTATION: {
                        float lengthA = world.a2 * world.a2 + world.a1 * world.a1 + world.a0 * world.a0;
                        float scaleA = lengthA <= 0.0000099999997f ? 1.0f : CMath::sqrt_((parentTransform.a0 * parentTransform.a0 + parentTransform.a2 * parentTransform.a2 + parentTransform.a1 * parentTransform.a1) / lengthA);
                        parentTransform.a0 = world.a0 * scaleA;
                        parentTransform.a1 = world.a1 * scaleA;
                        parentTransform.a2 = scaleA * world.a2;
                        float lengthB = world.b2 * world.b2 + world.b1 * world.b1 + world.b0 * world.b0;
                        float scaleB = lengthB <= 0.0000099999997f ? 1.0f : CMath::sqrt_((parentTransform.b2 * parentTransform.b2 + parentTransform.b1 * parentTransform.b1 + parentTransform.b0 * parentTransform.b0) / lengthB);
                        parentTransform.b0 = world.b0 * scaleB;
                        parentTransform.b1 = world.b1 * scaleB;
                        parentTransform.b2 = scaleB * world.b2;
                        float lengthC = world.c2 * world.c2 + world.c1 * world.c1 + world.c0 * world.c0;
                        float scaleC = lengthC <= 0.0000099999997f ? 1.0f : CMath::sqrt_((parentTransform.c2 * parentTransform.c2 + parentTransform.c1 * parentTransform.c1 + parentTransform.c0 * parentTransform.c0) / lengthC);
                        parentTransform.c0 = world.c0 * scaleC;
                        parentTransform.c1 = world.c1 * scaleC;
                        parentTransform.c2 = scaleC * world.c2;
                        break;
                    }

                    case ModelBones::F_IGNORE_PARENT_ROTATION_SCALE: {
                        parentTransform.a0 = world.a0;
                        parentTransform.a1 = world.a1;
                        parentTransform.a2 = world.a2;
                        parentTransform.b0 = world.b0;
                        parentTransform.b1 = world.b1;
                        parentTransform.b2 = world.b2;
                        parentTransform.c0 = world.c0;
                        parentTransform.c1 = world.c1;
                        parentTransform.c2 = world.c2;
                        break;
                    }
                }

                if (boneFlags & ModelBones::F_IGNORE_PARENT_TRANSLATION) {
                    parentTransform.d0 = world.d0;
                    parentTransform.d1 = world.d1;
                    parentTransform.d2 = world.d2;
                } else {
                    const C3Vector& p = pivot;
                    float y = p.y * parentTransform.b1 + p.x * parentTransform.a1 + p.z * parentTransform.c1;
                    float z = p.y * parentTransform.b2 + p.x * parentTransform.a2 + p.z * parentTransform.c2;
                    parentTransform.d0 = place.x - (p.y * parentTransform.b0 + p.z * parentTransform.c0 + parentTransform.a0 * p.x);
                    parentTransform.d1 = place.y - y;
                    parentTransform.d2 = place.z - z;
                }
            }
        }

        int32_t animated = boneFlags & ModelBones::F_MOVES;
        const C44Matrix* const setPose = boneSets ? boneSets->Find(boneIndex) : nullptr;
        C44Matrix& boneMatrix = this->m_boneMatrices[boneIndex];

        if (animated || setPose) {
            if (!bones.rotation[boneIndex].sequences.empty()) {
                C4Quaternion none;
                none.x = 0.0f;
                none.y = 0.0f;
                none.z = 0.0f;
                none.w = 1.0f;
                skeletonTracks.Follow(bones.rotation[boneIndex], *bone, bone->rotation, none);
                local = C44Matrix(bone->rotation.m_currentValue);
            } else {
                local.Identity();
            }

            if (!bones.scale[boneIndex].sequences.empty()) {
                skeletonTracks.Follow(bones.scale[boneIndex], *bone, bone->scale, C3Vector(1.0f, 1.0f, 1.0f));
                local.Scale(bone->scale.m_currentValue);
            }

            if ((boneFlags & ModelBones::F_PROCEDURAL) && bone->proceduralTransform) {
                local *= *bone->proceduralTransform;
            }

            if (setPose) {
                local *= *setPose;
            }

            C3Vector offset = pivot;

            if (!bones.translation[boneIndex].sequences.empty()) {
                skeletonTracks.Follow(bones.translation[boneIndex], *bone, bone->translation, C3Vector(0.0f, 0.0f, 0.0f));
                offset.x = offset.x + bone->translation.m_currentValue.x;
                offset.y = bone->translation.m_currentValue.y + offset.y;
                offset.z = bone->translation.m_currentValue.z + offset.z;
            }

            local.d0 = offset.x + local.d0;
            local.d1 = offset.y + local.d1;
            local.d2 = offset.z + local.d2;
            local.Translate(C3Vector(-pivot.x, -pivot.y, -pivot.z));
            boneMatrix = local * *parentMatrix;
        } else {
            boneMatrix = *parentMatrix;
        }

        uint32_t billboard = boneFlags & ModelBones::F_BILLBOARDS;

        if (billboard) {
            C3Vector& rowA = *reinterpret_cast<C3Vector*>(&boneMatrix.a0);
            C3Vector& rowB = *reinterpret_cast<C3Vector*>(&boneMatrix.b0);
            C3Vector& rowC = *reinterpret_cast<C3Vector*>(&boneMatrix.c0);
            scale.x = CMath::sqrt_(boneMatrix.a0 * boneMatrix.a0 + boneMatrix.a1 * boneMatrix.a1 + boneMatrix.a2 * boneMatrix.a2);
            scale.y = CMath::sqrt_(boneMatrix.b2 * boneMatrix.b2 + boneMatrix.b1 * boneMatrix.b1 + boneMatrix.b0 * boneMatrix.b0);
            scale.z = CMath::sqrt_(boneMatrix.c2 * boneMatrix.c2 + boneMatrix.c1 * boneMatrix.c1 + boneMatrix.c0 * boneMatrix.c0);
            const C3Vector& p = pivot;
            const C3Vector place = p * boneMatrix;

            switch (billboard) {
                case ModelBones::F_BILLBOARD: {
                    if (animated) {
                        rowA.x = local.a1;
                        rowA.y = local.a2;
                        rowA.z = -local.a0;
                        rowA.NormalizeSafe();
                        rowB.x = local.b1;
                        rowB.y = local.b2;
                        rowB.z = -local.b0;
                        rowB.NormalizeSafe();
                        rowC.x = local.c1;
                        rowC.y = local.c2;
                        rowC.z = -local.c0;
                        rowC.NormalizeSafe();
                    } else {
                        rowA.x = 0.0f;
                        rowA.y = 0.0f;
                        rowA.z = -1.0f;
                        rowB.x = 1.0f;
                        rowB.y = 0.0f;
                        rowB.z = 0.0f;
                        rowC.x = 0.0f;
                        rowC.y = 1.0f;
                        rowC.z = 0.0f;
                    }

                    break;
                }

                case ModelBones::F_BILLBOARD_LOCK_X: {
                    rowA.NormalizeSafe();
                    float x = rowA.x;
                    rowB.x = rowA.y;
                    rowB.y = -x;
                    rowB.z = 0.0f;
                    rowB.NormalizeSafe();
                    float cx = rowA.z * rowB.y - rowB.z * rowA.y;
                    float cy = rowA.x * rowB.z - rowB.x * rowA.z;
                    rowC.x = cx;
                    rowC.y = cy;
                    rowC.z = rowB.x * rowA.y - rowA.x * rowB.y;
                    break;
                }

                case ModelBones::F_BILLBOARD_LOCK_Y: {
                    rowB.NormalizeSafe();
                    float x = rowB.x;
                    rowA.x = -rowB.y;
                    rowA.y = x;
                    rowA.z = 0.0f;
                    rowA.NormalizeSafe();
                    float cx = rowA.z * rowB.y - rowB.z * rowA.y;
                    float cy = rowA.x * rowB.z - rowB.x * rowA.z;
                    rowC.x = cx;
                    rowC.y = cy;
                    rowC.z = rowB.x * rowA.y - rowA.x * rowB.y;
                    break;
                }

                case ModelBones::F_BILLBOARD_LOCK_Z: {
                    rowC.NormalizeSafe();
                    float x = rowC.x;
                    rowB.x = rowC.y;
                    rowB.y = -x;
                    rowB.z = 0.0f;
                    rowB.NormalizeSafe();
                    float ax = rowC.y * rowB.z - rowC.z * rowB.y;
                    float ay = rowB.x * rowC.z - rowB.z * rowC.x;
                    rowA.x = ax;
                    rowA.y = ay;
                    rowA.z = rowB.y * rowC.x - rowB.x * rowC.y;
                    break;
                }
            }

            boneMatrix.Scale(scale);
            float y = boneMatrix.c1 * p.z + boneMatrix.b1 * p.y + boneMatrix.a1 * p.x;
            float z = boneMatrix.c2 * p.z + boneMatrix.b2 * p.y + boneMatrix.a2 * p.x;
            boneMatrix.d0 = place.x - (boneMatrix.a0 * p.x + boneMatrix.c0 * p.z + p.y * boneMatrix.b0);
            boneMatrix.d1 = place.y - y;
            boneMatrix.d2 = place.z - z;
            boneMatrix.a3 = 0.0f;
            boneMatrix.b3 = 0.0f;
            boneMatrix.c3 = 0.0f;
            boneMatrix.d3 = 1.0f;
        }
    }

    for (uint32_t i = 0; i < data.colors.size(); i++) {
        tracks.Follow(data.colors[i].color, *this->m_bones, this->m_colors[i].m_colorTrack, C3Vector(0.0f, 0.0f, 0.0f));
        tracks.Follow(data.colors[i].alpha, *this->m_bones, this->m_colors[i].m_alphaTrack, 1.0f);
    }

    for (uint32_t i = 0; i < data.textureWeights.size(); i++) {
        tracks.Follow(data.textureWeights[i], *this->m_bones, this->m_textureWeights[i], 1.0f);
    }

    this->AnimateTextureTransformsMT();

    for (uint32_t i = 0; i < data.lights.size(); i++) {
        M2ModelLight* light = &this->m_lights[i];
        const ModelLight& lightData = data.lights[i];
        const M2ModelBone& bone = this->m_bones[BoneOf(lightData)];

        if (light->m_enabled && !lightData.visible.sequences.empty()) {
            tracks.Read(lightData.visible, bone, light->m_visibilityTrack, uint8_t{ 1 });
        }

        if ((!light->m_enabled || !light->m_visibilityTrack.m_currentValue) && this->m_uint90) {
            continue;
        }

        tracks.Follow(lightData.ambientIntensity, bone, light->m_ambientIntensityTrack, 0.0f);

        if (tracks.Moves(lightData.ambientColor)) {
            tracks.Read(lightData.ambientColor, bone, light->m_ambientColorTrack, C3Vector(0.0f, 0.0f, 0.0f));
            float intensity = light->m_ambientIntensityTrack.m_currentValue * this->m_effectiveAlpha;
            light->m_light.m_ambColor.x = light->m_ambientColorTrack.m_currentValue.x * intensity;
            light->m_light.m_ambColor.y = light->m_ambientColorTrack.m_currentValue.y * intensity;
            light->m_light.m_ambColor.z = intensity * light->m_ambientColorTrack.m_currentValue.z;
        }

        tracks.Follow(lightData.diffuseIntensity, bone, light->m_diffuseIntensityTrack, 0.0f);

        if (tracks.Moves(lightData.diffuseColor)) {
            tracks.Read(lightData.diffuseColor, bone, light->m_diffuseColorTrack, C3Vector(0.0f, 0.0f, 0.0f));
            float intensity = light->m_diffuseIntensityTrack.m_currentValue * this->m_effectiveAlpha;
            light->m_light.m_dirColor.x = intensity * light->m_diffuseColorTrack.m_currentValue.x;
            light->m_light.m_dirColor.y = light->m_diffuseColorTrack.m_currentValue.y * intensity;
            light->m_light.m_dirColor.z = intensity * light->m_diffuseColorTrack.m_currentValue.z;
        }
    }

    for (uint32_t i = 0; i < data.cameras.size(); i++) {
        M2ModelCamera* camera = &this->m_cameras[i];
        tracks.Follow(data.cameras[i].positions, *this->m_bones, camera->m_positionTrack, C3Vector(0.0f, 0.0f, 0.0f));
        tracks.Follow(data.cameras[i].targetPositions, *this->m_bones, camera->m_targetTrack, C3Vector(0.0f, 0.0f, 0.0f));
        tracks.Follow(data.cameras[i].roll, *this->m_bones, camera->m_rollTrack, 0.0f);
        tracks.Follow(data.cameras[i].fieldOfViewTrack, *this->m_bones, camera->m_fieldOfViewTrack, data.cameras[i].fieldOfView);
    }

    for (uint32_t i = 0; i < data.ribbons.size(); i++) {
        const ModelRibbon& ribbonData = data.ribbons[i];
        const M2ModelBone& bone = this->m_bones[ribbonData.bone];
        M2ModelRibbon* ribbon = &this->m_ribbons[i];
        tracks.Follow(ribbonData.visible, bone, ribbon->m_visibilityTrack, uint8_t{ 1 });
        tracks.Follow(ribbonData.color, bone, ribbon->m_colorTrack, C3Vector(0.0f, 0.0f, 0.0f));
        tracks.Follow(ribbonData.alpha, bone, ribbon->m_alphaTrack, 1.0f);
        tracks.Follow(ribbonData.heightAbove, bone, ribbon->m_heightAboveTrack, 0.0f);
        tracks.Follow(ribbonData.heightBelow, bone, ribbon->m_heightBelowTrack, 0.0f);
        tracks.Follow(ribbonData.textureSlot, bone, ribbon->m_textureSlotTrack, uint16_t{ 0 });
    }

    this->PlaceBonesEarly();
    this->m_runtimeFlags &= ~M2_FLAGS::M2_HAS_ACTIVE_PARTICLES;

    this->AnimateParticlesMT();

    if (this->m_attachments || this->m_attachList) {
        this->AnimateAttachmentsMT();
    }

    this->m_frameStamp = this->m_scene->m_frameStamp;
}

void CM2Model::AnimateParticleEmitter(uint32_t index) {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        return;
    }

    float rate = 0.0f;
    const ModelData& data = this->m_shared->Model();
    const TrackReader tracks(this->m_shared->SequenceKeys(), this->m_loops, data.skeleton->globalLoops.size(), this->m_uint90 != 0);
    const ModelEmitter& emitterData = data.emitters[index];
    CParticleEmitter2* emitter = this->m_particleEmitters[index];
    M2ModelParticle* particle = &this->m_particles[index];

    if (!(emitterData.flags & ModelEmitter::F_BURST)) {
        if (particle->m_emitting) {
            emitter->m_flags |= CParticleEmitter2::RUNTIME_FLAGS::DATA_EMITTING;
        } else {
            emitter->m_flags &= ~CParticleEmitter2::RUNTIME_FLAGS::DATA_EMITTING;
        }
    } else if (particle->m_visibilityTrack.m_currentValue && particle->m_emissionRateTrack.m_currentValue > 0.0f) {
        if (!particle->m_burstFired && !this->IsMuted(emitterData)) {
            emitter->m_flags |= CParticleEmitter2::RUNTIME_FLAGS::BURST_PENDING;
        }

        particle->m_burstFired = 1;
    } else {
        particle->m_burstFired = 0;
    }

    if (particle->m_emitting) {
        rate = particle->m_emissionRateTrack.m_currentValue;
    }

    emitter->SetEmissionRate(rate);

    if (particle->m_visibilityTrack.m_currentValue || !this->m_uint90) {
        if (tracks.Moves(emitterData.speed)) {
            emitter->m_particle.speed = particle->m_speedTrack.m_currentValue;
        }

        if (tracks.Moves(emitterData.variation)) {
            emitter->m_particle.variation = particle->m_variationTrack.m_currentValue;
        }

        if (tracks.Moves(emitterData.latitude)) {
            emitter->SetLatitude(particle->m_latitudeTrack.m_currentValue);
        }

        if (tracks.Moves(emitterData.longitude)) {
            emitter->SetLongitude(particle->m_longitudeTrack.m_currentValue);
        }

        // A packed gravity is no number that the keys can be mixed as: it stays at its first key.
        if (tracks.Moves(emitterData.gravity) && !(emitterData.newer && (emitterData.flags & ModelEmitter::F_PACKED_GRAVITY))) {
            emitter->m_particle.gravity = particle->m_gravityTrack.m_currentValue;
        }

        if (tracks.Moves(emitterData.life)) {
            emitter->m_particle.life = particle->m_lifeTrack.m_currentValue;
        }

        if (tracks.Moves(emitterData.width)) {
            emitter->SetWidth(particle->m_widthTrack.m_currentValue);
        }

        if (tracks.Moves(emitterData.length)) {
            emitter->SetHeight(particle->m_lengthTrack.m_currentValue);
        }

        if (tracks.Moves(emitterData.zSource) && !emitterData.hasExtras) {
            emitter->SetZsource(particle->m_zsourceTrack.m_currentValue);
        }

        float alpha = this->m_effectiveAlpha;

        if (alpha < 0.0f) {
            alpha = 0.0f;
        } else if (alpha >= 1.0f) {
            alpha = 1.0f;
        }

        emitter->m_alphaScale = alpha;
    }

    particle->m_serialUpdate = 0;

    if (!particle->m_active) {
        return;
    }

    if (emitter->NeedsSerialUpdate()) {
        particle->m_serialUpdate = 1;
    } else {
        this->UpdateParticles(index);
    }
}

/** The end of AnimateParticleST in the original: moves the particles of an emitter, and draws those that are models. */
void CM2Model::UpdateParticles(uint32_t index) {
    const ModelEmitter& emitterData = this->m_shared->Model().emitters[index];
    CParticleEmitter2* emitter = this->m_particleEmitters[index];
    C44Matrix transform = this->m_boneMatrices[emitterData.bone];
#if defined(TOUNDRA_ASSERTIONS)
    // Assertion builds only: 12213 inlines this into AnimateST, hence the labels.
    CMath::checkfloats(reinterpret_cast<const float*>(&transform), 16, "AnimateST: m_boneMatrices[shared->boneIndex]", -9.9999996e24f, 9.9999996e24f);
    CMath::checkfloats(&emitterData.position.x, 3, "AnimateST: shared->position", -9.9999996e24f, 9.9999996e24f);
#endif
    transform.Translate(emitterData.position);
    transform *= this->m_scene->m_viewInv;

    static C44Matrix s_emitterRotation(0.0f, 1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f);

    transform = s_emitterRotation * transform;
#if defined(TOUNDRA_ASSERTIONS)
    CMath::checkfloats(reinterpret_cast<const float*>(&transform), 16, "AnimateST: rotated matrix", -9.9999996e24f, 9.9999996e24f);
#endif
    emitter->Update(this->m_emitterDelta, transform, *reinterpret_cast<const C3Vector*>(&this->m_scene->m_viewInv.d0), this->m_frameOfReference);

    uint32_t modelCount = emitter->GetNumParticleModels();
    const float sightShare = modelCount ? this->SightShare() : 1.0f;

    for (uint32_t i = 0; i < modelCount; i++) {
        uint32_t modelIndex = i;
        CM2Model* model = emitter->GetParticleModelInternal(modelIndex);
        // It hangs on nothing, and ModelSight never sees it.
        model->m_sightShare = sightShare;
#if defined(TOUNDRA_ASSERTIONS)
        CMath::checkfloats(reinterpret_cast<const float*>(&this->m_scene->m_view), 16, "CM2Model::AnimateST: m_scene->m_view", -9.9999996e24f, 9.9999996e24f);
        CMath::checkfloats(reinterpret_cast<const float*>(&this->m_diffuseColor), 3, "CM2Model::AnimateST: m_currentDiffuse", -9.9999996e24f, 9.9999996e24f);
        CMath::checkfloats(reinterpret_cast<const float*>(&this->m_emissiveColor), 3, "CM2Model::AnimateST: m_currentEmissive", -9.9999996e24f, 9.9999996e24f);
#endif
        model->AnimateMT(&this->m_scene->m_view, this->m_diffuseColor, this->m_emissiveColor, this->m_effectiveAlpha, this->m_alpha);
        model->AnimateParts();
        model->AnimateST();
        model->m_currentLighting = this->m_currentLighting;
    }
}

void CM2Model::Animate() {
    CM2Scene* scene = this->m_scene;

    if (this->m_frameStamp == scene->m_frameStamp) {
        return;
    }

    if (this->m_attachParent) {
        this->m_attachParent->Animate();
    } else if (this->m_runtimeFlags & M2_FLAGS::M2_STATIC_SINGLE_BONE_OPTIMIZED) {
        C3Vector emissive(0.0f, 0.0f, 0.0f);
        C3Vector diffuse(1.0f, 1.0f, 1.0f);
        this->AnimateMTSimple(&scene->m_view, diffuse, emissive, 1.0f, 1.0f);
    } else {
        C3Vector emissive(0.0f, 0.0f, 0.0f);
        C3Vector diffuse(1.0f, 1.0f, 1.0f);
        this->AnimateMT(&scene->m_view, diffuse, emissive, 1.0f, 1.0f);
    }

    scene = this->m_scene;

    if (this->m_frameStamp == scene->m_frameStamp) {
        return;
    }

    CM2Model* parent = this->m_attachParent;

    if (parent && (this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        C44Matrix matrix;
        const C44Matrix* transform = &parent->m_matrixF4;

        if ((parent->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) && parent->m_frameStamp == scene->m_frameStamp && this->m_attachmentIndex != 0xFFFF) {
            const ModelAttachment& attachment = parent->m_shared->Model().skeleton->attachments[this->m_attachmentIndex];
            matrix = parent->m_boneMatrices[attachment.bone];
            C3Vector position = attachment.position;
#if defined(TOUNDRA_ASSERTIONS)
            CMath::checkfloats(&position.x, 3, "CM2Model::Animate: position", -9.9999996e24f, 9.9999996e24f); // 12213
#endif
            matrix.Translate(position);
#if defined(TOUNDRA_ASSERTIONS)
            CMath::checkfloats(reinterpret_cast<const float*>(&matrix), 16, "CM2Model::Animate: matrix", -9.9999996e24f, 9.9999996e24f);
#endif
            transform = &matrix;
        }

        parent = this->m_attachParent;

        if (this->m_runtimeFlags & M2_FLAGS::M2_STATIC_SINGLE_BONE_OPTIMIZED) {
            this->AnimateMTSimple(transform, parent->m_diffuseColor, parent->m_emissiveColor, parent->m_effectiveAlpha, parent->m_alpha);
        } else {
            this->AnimateMT(transform, parent->m_diffuseColor, parent->m_emissiveColor, parent->m_effectiveAlpha, parent->m_alpha);
        }

        scene = this->m_scene;

        if (this->m_frameStamp == scene->m_frameStamp) {
            return;
        }
    }

    if (this->m_attachParent) {
        this->m_matrixF4 = this->m_attachParent->m_matrixF4;
    } else {
        this->m_matrixF4 = this->m_worldTransform * scene->m_view;
    }
}

bool CM2Model::HasStillBones() const {
    if (this->m_shared->m_billboardBoneCount || this->m_boneSets) {
        return false;
    }

    const ModelBones& bones = this->m_shared->Model().skeleton->bones;

    for (uint32_t i = 0; i < bones.Count(); i++) {
        if ((bones.flags[i] | this->m_bones[i].flags) & (ModelBones::F_MOVES | ModelBones::F_BILLBOARDS | ModelBones::F_IGNORE_PARENT_PARTS)) {
            return false;
        }
    }

    return true;
}

void CM2Model::PlaceStillBones() {
    const C44Matrix matrix = this->m_worldTransform * this->m_scene->m_view;

    // Often called again for the same frame: the bones already copied stay good when nothing moved.
    for (uint32_t i = 0; i < this->GetBoneCount(); i++) {
        if (memcmp(&this->m_boneMatrices[i], &matrix, sizeof(matrix)) != 0) {
            this->m_boneMatrices[i] = matrix;
            this->BonesChanged();
        }
    }
}

void CM2Model::AnimateSM() {
    CM2Scene* scene = this->m_scene;

    if (this->m_frameStamp == scene->m_frameStamp) {
        return;
    }

    // Nothing has animated a model out of sight in this frame. Its bones are still where they were for the camera that saw it last:
    // left so, its shadow would go with the camera.
    if (this->m_attachParent || !this->HasStillBones()) {
        this->Animate();
        return;
    }

    this->PlaceStillBones();

    this->m_alpha = this->m_baseAlpha * this->m_fadeAlpha;

    const ModelData& data = this->m_shared->Model();
    const TrackReader tracks(this->m_shared->SequenceKeys(), this->m_loops, data.skeleton->globalLoops.size(), this->m_uint90 != 0);

    for (uint32_t i = 0; i < data.colors.size(); i++) {
        tracks.Follow(data.colors[i].alpha, *this->m_bones, this->m_colors[i].m_alphaTrack, 1.0f);
    }

    for (uint32_t i = 0; i < data.textureWeights.size(); i++) {
        tracks.Follow(data.textureWeights[i], *this->m_bones, this->m_textureWeights[i], 1.0f);
    }
}

void CM2Model::TakeLighting() {
    const CM2Model* const parent = this->m_attachParent;
    const bool hasOwn = !parent || parent->m_creationFlags & INSTANCE_FLAGS::INSTANCE_DISABLE_DEPTH_SORT_AND_CHILD_INHERITANCE || !parent->m_currentLighting;
    this->m_currentLighting = hasOwn ? &this->m_lighting : parent->m_currentLighting;
}

void CM2Model::SetupLighting() {
    CM2Model* parent = this->m_attachParent;
    this->m_lightStamp = this->m_scene->m_frameStamp;

    if (!parent || (parent->m_creationFlags & INSTANCE_FLAGS::INSTANCE_DISABLE_DEPTH_SORT_AND_CHILD_INHERITANCE)) {
        this->Animate();

        C3Vector center = *reinterpret_cast<const C3Vector*>(&this->m_matrixF4.d0) * this->m_scene->m_viewInv;
        CAaSphere sphere;
        sphere.r = 0.0f;
        sphere.c = center;

        this->m_lighting.Initialize(this->m_scene, sphere);
        this->m_scene->SelectLights(&this->m_lighting);

        if (this->m_lightingCallback) {
            this->m_lightingCallback(this, &this->m_lighting, this->m_lightingArg);
        }

        this->m_lighting.SetupSunlight();
        this->m_lighting.CameraSpace();
    }

    for (CM2Model* child = this->m_attachList; child; child = child->m_attachNext) {
        child->SetupLighting();
    }
}

CM2Model::SHADOW_CASTER CM2Model::PrepareShadowCaster() {
    if (!this->InitializeIfLoaded()) {
        return SHADOW_CASTER_NOT_LOADED;
    }

    if (this->m_attachParent || this->m_attachList || !this->HasStillBones()) {
        return SHADOW_CASTER_ANIMATED;
    }

    const ModelData& data = this->m_shared->Model();
    // Of a track that changes, one key alone is not enough.
    const TrackReader tracks(this->m_shared->SequenceKeys(), this->m_loops, data.skeleton->globalLoops.size(), true);

    for (const ModelColor& color : data.colors) {
        if (tracks.Moves(color.alpha)) {
            return SHADOW_CASTER_ANIMATED;
        }
    }

    for (const ModelTrack<ModelFixed16>& weight : data.textureWeights) {
        if (tracks.Moves(weight)) {
            return SHADOW_CASTER_ANIMATED;
        }
    }

    if (this->m_frameStamp != this->m_scene->m_frameStamp) {
        this->PlaceStillBones();
    }

    return SHADOW_CASTER_STILL;
}
