#include <algorithm>
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <span>
#include <type_traits>
#include <vector>
#include <malloc.h>
#include "engine/base/Jobs.h"
#include "engine/models/M2Model.h"
#include "engine/base/Handle.h"
#include "engine/base/ObjectAlloc.h"
#include "engine/base/SIMD.h"
#include "engine/core/files/SFile2-Core.h"
#include "engine/graphics/device/gpu-resources/CGxBuf.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/gpu-resources/CGxPool.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/device/WorldRenderer.h"
#include "engine/graphics/device/gpu-resources/CGxTex.h"
#include "engine/models/M2Cache.h"
#include "engine/models/M2ModelLight.h"
#include "engine/models/ExtraModel.h"
#include "engine/models/M2Scene.h"
#include "engine/models/ModelBoneSets.h"
#include "engine/models/ModelDraws.h"
#include "engine/models/ModelFileParticles.h"
#include "engine/models/ModelGeometry.h"
#include "engine/models/ModelSight.h"
#include "engine/models/ModelMaterials.h"
#include "engine/models/data/ModelTracks.h"
#include "engine/services/AsyncFile.h"
#include "engine/graphics/camera/Camera.h"
#include "engine/graphics/particles/ParticleSystem2.h"
#include "engine/graphics/particles/RibbonEmitter.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/models/ModelFilePrograms.h"
#include "engine/storm/storm.h"
#include "engine/math/C33Matrix.h"
#include "engine/math/geometry/CAaRect.h"
#include "engine/math/geometry/CFacet.h"
#include "engine/math/CImVector.h"
#include "engine/math/cmath.h"
#include "game/data/db2/AnimationRows.h"
#include "game/data/db2/Animations.h"
#include "game/entities/units/Types.h"

static const uint32_t s_ribbonBlendModes[M2_FILE_BLENDS] = { 0, 1, 2, 10, 3, 4, 5, 13 };

namespace {

/// The moments of an event in a sequence.
std::span<const uint32_t> TimesOf(const CM2Shared& shared, const ModelEvent& event, uint32_t sequence) {
    const ModelData& model = shared.Model();
    const ModelTimeTrack& own = event.enabled;

    if (const uint16_t place = model.skeleton->ParentSequence(sequence); place != SkeletonData::NONE && own.loop == ModelTrackBase::NO_LOOP) {
        // The model has the moments of a sequence of the parent of its skeleton beside its own, event by event.
        const size_t number = static_cast<size_t>(&event - model.events.data());
        const std::span<const ModelTimeTrack> tracks = model.extras ? model.extras->parentEvents : std::span<const ModelTimeTrack>();
        return number < tracks.size() && place < tracks[number].sequences.size() ? tracks[number].sequences[place] : std::span<const uint32_t>();
    }

    const ModelTimeTrack& track = own;
    const uint32_t list = track.loop == ModelTrackBase::NO_LOOP ? sequence : 0;

    if (const ModelSequenceKeys* const late = shared.GetSequenceKeys(list); late && track.loop == ModelTrackBase::NO_LOOP) {
        return track.slot < late->times.size() ? late->times[track.slot] : std::span<const uint32_t>();
    }

    return list < track.sequences.size() ? track.sequences[list] : std::span<const uint32_t>();
}

CAaSphere SphereOf(const CAaBox& box, float radius) {
    CAaSphere sphere;
    sphere.c = C3Vector((box.b.x + box.t.x) * 0.5f, (box.b.y + box.t.y) * 0.5f, (box.b.z + box.t.z) * 0.5f);
    sphere.r = radius;
    return sphere;
}

} // namespace



TSGrowableArray<M2ModelCallback> CM2Model::s_callbacks;

CM2ModelCall::CM2ModelCall() {
    this->m_type = EModelModQ::MODEL_COMMAND_NOT_QUEUED;
}

void CM2Model::DetachFromScene() {
    if (this->m_scenePrev) {
        *this->m_scenePrev = this->m_sceneNext;
    }

    if (this->m_sceneNext) {
        this->m_sceneNext->m_scenePrev = this->m_scenePrev;
    }

    this->m_scenePrev = nullptr;
    this->m_sceneNext = nullptr;

    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        for (CM2ModelCall* call = this->m_modelCallList; call; call = call->m_next) {
            call->m_time -= this->m_scene->m_time;
        }
    } else {
        const size_t lights = this->m_shared->Model().lights.size();

        for (size_t i = 0; i < lights; i++) {
            CM2Light* light = &this->m_lights[i].m_light;
            light->Unlink();
            light->m_scene = nullptr;
        }
    }

    this->m_scene = nullptr;
}

uint32_t CM2Model::LackedLevels() const {
    uint32_t levels = 0;

    for (uint32_t i = 0; this->m_textures && i < this->m_shared->m_textureCount; i++) {
        levels += TextureLackedLevels(this->m_textures[i]);
    }

    for (const CM2Model* model = this->m_attachList; model; model = model->m_attachNext) {
        levels += model->LackedLevels();
    }

    return levels;
}

BOOL CM2Model::CanUpdateNonReadyTextures() {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        return 0;
    }

    for (uint32_t i = 0; i < this->m_shared->m_textureCount; i++) {
        HTEXTURE texture = this->m_textures[i];

        if (texture && !TextureCanUpdate(texture) && !TextureIsReadyNow(this->m_textures[i])) {
            return 0;
        }
    }

    for (CM2Model* model = this->m_attachList; model; model = model->m_attachNext) {
        if (!model->CanUpdateNonReadyTextures() && !model->IsRefused()) {
            return 0;
        }
    }

    return 1;
}

void CM2Model::WaitForLoad(const char* reason) {
    // The file of the model, then its skin. One that is not on this computer yet makes the model one that is still loading.
    for (uint32_t i = 0; i < 2; i++) {
        if (this->m_shared->m_asyncObject && !AsyncFileReadWait(this->m_shared->m_asyncObject)) {
            return;
        }
    }

    STORM_ASSERT(this->m_shared->GetLoadState() != ModelLoadState::Loading);
    constexpr uint32_t LOADED = CM2Shared::SHARED_FLAGS::FLAG_MODEL_LOADED | CM2Shared::SHARED_FLAGS::FLAG_SKIN_LOADED;

    if ((this->m_shared->m_flags & LOADED) != LOADED) {
        return;
    }

    if (this->m_creationFlags & INSTANCE_FLAGS::INSTANCE_INITIALIZE_ON_DEMAND) {
        STORM_ASSERT(!(m_runtimeFlags & M2_FLAGS::M2_INITIALIZED));
        this->InitializeLoaded();
    } else {
        STORM_ASSERT(m_runtimeFlags & M2_FLAGS::M2_INITIALIZED);
    }
}

void CM2Model::SetAnimating(int32_t animating) {
    STORM_ASSERT(m_scenePrev);
    STORM_ASSERT(*m_scenePrev == this);

    if (this->m_creationFlags & INSTANCE_FLAGS::INSTANCE_INITIALIZE_ON_DEMAND) {
        if (!animating) {
            goto unlink;
        }

        this->EnsureInitialized();
    }

    if (animating) {
        if (!this->m_animatePrev) {
            CM2Model** head = &this->m_scene->m_animateList;
            this->m_animatePrev = head;
            this->m_animateNext = *head;
            *head = this;

            if (this->m_animateNext) {
                this->m_animateNext->m_animatePrev = &this->m_animateNext;
            }
        }

        return;
    }

unlink:
    if (this->m_animatePrev) {
        *this->m_animatePrev = this->m_animateNext;

        if (this->m_animateNext) {
            this->m_animateNext->m_animatePrev = this->m_animatePrev;
        }

        this->m_animatePrev = nullptr;
        this->m_animateNext = nullptr;
    }
}

void CM2Model::SetSequenceCallback(M2SequenceCallback callback, uint64_t param) {
    if (this->m_sequenceCallback == callback && this->m_sequenceCallbackParam == param) {
        return;
    }

    this->m_sequenceCallbackParam = param;
    this->m_sequenceCallback = callback;

    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        return;
    }

    const ModelData& data = this->m_shared->Model();

    if (callback) {
        this->m_runtimeFlags |= M2_FLAGS::M2_UNKNOWN_400000;
    } else if (data.skeleton->sequences.size() <= 1 && (!this->m_eventCallback || data.events.empty())) {
        this->m_runtimeFlags &= ~M2_FLAGS::M2_UNKNOWN_400000;
    }
}

void CM2Model::SetEventCallback(M2EventCallback callback, uint64_t param) {
    if (this->m_eventCallback == callback && this->m_eventCallbackParam == param) {
        return;
    }

    this->m_eventCallbackParam = param;
    this->m_eventCallback = callback;

    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        return;
    }

    const ModelData& data = this->m_shared->Model();

    if (!callback || data.events.empty()) {
        if (!this->m_sequenceCallback && data.skeleton->sequences.size() <= 1) {
            this->m_runtimeFlags &= ~M2_FLAGS::M2_UNKNOWN_400000;
        }
    } else {
        this->m_runtimeFlags |= M2_FLAGS::M2_UNKNOWN_400000;
    }
}

void CM2Model::SetLightEnabled(uint32_t lightIndex, uint32_t enabled) {
    if (this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) {
        STORM_ASSERT(lightIndex < this->m_shared->Model().lights.size());
        this->m_lights[lightIndex].m_enabled = enabled;
        return;
    }

    CM2ModelCall* call = new (__FILE__, __LINE__) CM2ModelCall();

    if (call) {
        call->m_type = EModelModQ::MODEL_SET_LIGHT_ENABLED;
        call->m_next = nullptr;
        call->m_time = this->m_scene->m_time;
        call->m_args[0] = lightIndex;
        call->m_args[1] = enabled;
        *this->m_modelCallTail = call;
        this->m_modelCallTail = &call->m_next;
    }
}

HCAMERA CM2Model::GetCameraByIndex(uint32_t cameraIndex) {
    if (!this->EnsureInitialized()) {
        return nullptr;
    }

    STORM_ASSERT(cameraIndex < this->m_shared->Model().cameras.size());
    return this->m_cameras[cameraIndex].m_camera;
}

BOOL CM2Model::HasLiveRibbons() {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        return 0;
    }

    int32_t count = static_cast<int32_t>(this->m_shared->GetDraws().ribbons.size());

    for (int32_t i = 0; i < count; i++) {
        if (!this->m_ribbonEmitters[i]->IsDead()) {
            return 1;
        }
    }

    return 0;
}

void CM2Model::SetRibbonsEnabled(uint32_t enabled) {
    if (this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) {
        int32_t count = static_cast<int32_t>(this->m_shared->GetDraws().ribbons.size());

        for (int32_t i = 0; i < count; i++) {
            this->m_ribbonEmitters[i]->SetUserEnabled(enabled);
        }

        return;
    }

    CM2ModelCall* call = new (__FILE__, __LINE__) CM2ModelCall();

    if (call) {
        call->m_type = EModelModQ::MODEL_SET_RIBBONS_ENABLED;
        call->m_next = nullptr;
        call->m_time = this->m_scene->m_time;
        call->m_args[0] = enabled;
        *this->m_modelCallTail = call;
        this->m_modelCallTail = &call->m_next;
    }
}

uint32_t CM2Model::GetParticleEmitterCount() const {
    return this->m_particleEmitters ? static_cast<uint32_t>(this->m_shared->GetDraws().emitters.size()) : 0;
}

BOOL CM2Model::HasLiveParticles() {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        return 0;
    }

    const uint32_t count = this->GetParticleEmitterCount();

    for (uint32_t i = 0; i < count; i++) {
        if (this->m_particleEmitters[i]->HasLiveParticles()) {
            return 1;
        }
    }

    return 0;
}

uint32_t CM2Model::GetInstanceCountMax() {
    if (!this->EnsureInitialized()) {
        return 1;
    }

    return this->m_shared->DrawsInGroups() ? 0xFFFFFFFF : 1;
}

uint32_t CM2Model::GetCurrentLightCount() {
    this->EnsureInitialized();

    CM2Lighting* lighting = this->m_currentLighting;

    return lighting ? lighting->m_lightCount : 0;
}

void CM2Model::ChangeEmittersFrameOfReference(const C44Matrix* matrix) {
    const ModelDraws& draws = this->m_shared->GetDraws();

    for (uint32_t i = 0; i < draws.emitters.size(); i++) {
        this->m_particleEmitters[i]->ChangeFrameOfReference(matrix);
    }

    for (uint32_t i = 0; i < draws.ribbons.size(); i++) {
        this->m_ribbonEmitters[i]->ChangeFrameOfReference(matrix);
    }
}

void CM2Model::ChangeFrameOfReference(const C44Matrix* matrix) {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        return;
    }

    if (matrix) {
        const C44Matrix* previous = this->m_frameOfReference;
        this->m_frameOfReference = matrix;

        if (!previous) {
            C44Matrix inverse = matrix->AffineInverse();
            this->ChangeEmittersFrameOfReference(&inverse);
        }
    } else {
        if (this->m_frameOfReference) {
            this->ChangeEmittersFrameOfReference(this->m_frameOfReference);
        }

        this->m_frameOfReference = nullptr;
    }

    for (CM2Model* model = this->m_attachList; model; model = model->m_attachNext) {
        if (model->m_attachmentIndex != 0xFFFF) {
            model->ChangeFrameOfReference(matrix);
        }
    }
}

void CM2Model::LinkToCallbackListTail() {
    CM2Shared* shared = this->m_shared;
    this->m_callbackPrev = shared->m_callbackListTail;
    this->m_callbackNext = nullptr;
    *shared->m_callbackListTail = this;
    this->m_shared->m_callbackListTail = &this->m_callbackNext;
}

void CM2Model::UnlinkFromCallbackList() {
    if (!this->m_callbackPrev) {
        return;
    }

    *this->m_callbackPrev = this->m_callbackNext;

    if (this->m_callbackNext) {
        this->m_callbackNext->m_callbackPrev = this->m_callbackPrev;
    } else {
        this->m_shared->m_callbackListTail = this->m_callbackPrev;
    }

    this->m_callbackPrev = nullptr;
    this->m_callbackNext = nullptr;
}

void CM2Model::ComputeLoadProgress(int64_t& loaded, int64_t& total) {
    SFile::FileGetIsLocalAmount(this->m_shared->m_fileName, loaded, total);
    total++;

    if (this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) {
        loaded++;

        for (uint32_t i = 0; i < this->m_shared->m_textureCount; i++) {
            if (this->m_textures[i]) {
                TextureComputeLoadProgress(this->m_textures[i], loaded, total);
            }
        }
    }

    for (CM2Model* model = this->m_attachList; model; model = model->m_attachNext) {
        model->ComputeLoadProgress(loaded, total);
    }
}

CM2Lighting::CM2Lighting() {
    this->m_sphere4.c.x = 0.0f;
    this->m_sphere4.r = 0.0f;
    this->m_sphere4.c.y = 0.0f;
    this->m_sphere4.c.z = 0.0f;
    this->m_redDirectionSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_greenDirectionSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_blueDirectionSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_luminanceDirectionSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_diffuseColorSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_sunAmbient = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_sunDiffuse = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_sunSpecular = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_sunDir = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_fogColor = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_liquidPlane.n.x = 0.0f;
    this->m_liquidPlane.n.y = 0.0f;
    this->m_liquidPlane.n.z = 1.0f;
    this->m_liquidPlane.d = 0.0f;
}

M2ModelLight::M2ModelLight() {
    this->m_enabled = 1;
}

M2ModelParticle::M2ModelParticle() {
    this->m_emitting = 1;
    this->m_active = 1;
    this->m_burstFired = 0;
    this->m_serialUpdate = 0;
}

static void __fastcall ComputeWorldTransformBasis(C44Matrix* matrix, const C3Vector& up) {
    float bx = matrix->a2 * up.y - matrix->a1 * up.z;
    float by = matrix->a0 * up.z - matrix->a2 * up.x;
    float bz = matrix->a1 * up.x - up.y * matrix->a0;
    matrix->b0 = bx;
    matrix->b1 = by;
    matrix->b2 = bz;

    float length = matrix->b2 * matrix->b2 + matrix->b1 * matrix->b1 + matrix->b0 * matrix->b0;

    if (length > 0.00000023841858f) {
        float scale = 1.0f / CMath::sqrt_(length);
        matrix->b0 = matrix->b0 * scale;
        matrix->b1 = scale * matrix->b1;
        matrix->b2 = scale * matrix->b2;
    }

    float ax = matrix->b1 * up.z - up.y * matrix->b2;
    float ay = up.x * matrix->b2 - matrix->b0 * up.z;
    float az = matrix->b0 * up.y - up.x * matrix->b1;
    matrix->a0 = ax;
    matrix->a1 = ay;
    matrix->a2 = az;
    matrix->c0 = up.x;
    matrix->c1 = up.y;
    matrix->c2 = up.z;
}

void CM2Model::FreeExternalResources() {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        return;
    }

    const ModelDraws& draws = this->m_shared->GetDraws();
    const ModelData& model = this->m_shared->Model();
    this->ReleaseMaterials();

    if (this->m_bones) {
        for (uint32_t i = 0; i < this->GetBoneCount(); i++) {
            SIMD::FreeA16(this->m_bones[i].proceduralTransform);
        }
    }

    if (this->m_textures) {
        for (uint32_t i = 0; i < model.textures.size(); i++) {
            if (this->m_textures[i]) {
                HandleClose(reinterpret_cast<HOBJECT>(this->m_textures[i]));
            }
        }
    }

    if (this->m_lights) {
        for (uint32_t i = 0; i < model.lights.size(); i++) {
            this->m_lights[i].m_light.SetVisible(0);
        }
    }

    if (this->m_cameras) {
        for (uint32_t i = 0; i < model.cameras.size(); i++) {
            M2ModelCamera* camera = &this->m_cameras[i];

            if (camera->m_camera) {
                HandleClose(reinterpret_cast<HOBJECT>(camera->m_camera));
            }
        }
    }

    for (uint32_t i = 0; i < draws.ribbons.size(); i++) {
        this->m_ribbonEmitters[i]->~CRibbonEmitter();
        this->m_ribbonEmitters[i] = nullptr;
    }

    for (uint32_t i = 0; i < draws.emitters.size(); i++) {
        this->m_particleEmitters[i]->~CParticleEmitter2();
        this->m_particleEmitters[i] = nullptr;
    }
}

int32_t CM2Model::Release() {
    STORM_ASSERT((int) m_refCount > 0);

    if (this->m_refCount-- == 1) {
        STORM_ASSERT(g_modelPool);
        g_modelPool->Delete(this);
        return 0;
    }

    return this->m_refCount;
}

uint32_t CM2Model::IsLoaded(BOOL wait, int32_t attachments) {
    if (this->m_creationFlags & INSTANCE_FLAGS::INSTANCE_INITIALIZE_ON_DEMAND) {
        STORM_ASSERT(attachments == 0);

        if (this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) {
            return 1;
        }

        if (wait) {
            this->WaitForLoad(nullptr);
        }

        uint32_t sharedFlags = this->m_shared->m_flags;

        return (this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) | (((sharedFlags & (2 * sharedFlags)) >> 1) & 1);
    }

    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) && wait) {
        this->WaitForLoad(nullptr);
    }

    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        return 0;
    }

    if (!attachments || (this->m_runtimeFlags & M2_FLAGS::M2_ATTACHMENTS_LOADED)) {
        return 1;
    }

    for (CM2Model* model = this->m_attachList; model; model = model->m_attachNext) {
        if (!model->IsLoaded(wait, 1) && !model->IsRefused()) {
            return 0;
        }
    }

    this->m_runtimeFlags |= M2_FLAGS::M2_ATTACHMENTS_LOADED;

    return 1;
}

BOOL CM2Model::IsDrawable(BOOL wait, int32_t recursive) {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) && wait) {
        this->WaitForLoad(nullptr);
    }

    if (!(this->m_runtimeFlags & M2_FLAGS::M2_DRAWABLE)) {
        if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
            return 0;
        }

        for (uint32_t i = 0; i < this->m_shared->m_textureCount; i++) {
            if (this->m_textures[i] && !TextureGetGxTex(this->m_textures[i], wait, nullptr)) {
                return 0;
            }
        }

        // Nobody sees it, and no portrait is made of it, before it has the face of its look.
        if (this->m_boneSets && !this->m_boneSets->AreRead(wait)) {
            return 0;
        }

        this->m_runtimeFlags |= M2_FLAGS::M2_DRAWABLE;
    }

    if (recursive && !(this->m_runtimeFlags & M2_FLAGS::M2_ATTACHMENTS_DRAWABLE)) {
        for (CM2Model* model = this->m_attachList; model; model = model->m_attachNext) {
            if (!model->IsDrawable(wait, 1) && !model->IsRefused()) {
                return 0;
            }
        }

        this->m_runtimeFlags |= M2_FLAGS::M2_ATTACHMENTS_DRAWABLE;
    }

    return 1;
}

void CM2Model::LinkToAsyncHeadRecursive(int32_t textures) {
    CAsyncObject* object = this->m_shared->m_asyncObject;

    if (object && !object->isCurrent && !object->isRead && !object->isProcessed) {
        AsyncFileReadLinkObject(object, 1);
    }

    if ((this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) && textures) {
        for (uint32_t i = 0; i < this->m_shared->m_textureCount; i++) {
            if (this->m_textures[i]) {
                TextureIncreasePriority(this->m_textures[i]);
            }
        }
    }

    for (CM2Model* model = this->m_attachList; model; model = model->m_attachNext) {
        model->LinkToAsyncHeadRecursive(textures);
    }
}

void CM2Model::LinkToAsyncHead(int32_t textures) {
    AsyncFile::EnterQueueLock();
    this->LinkToAsyncHeadRecursive(textures);
    AsyncFile::LeaveQueueLock();
}

void CM2Model::UpdateLoaded() {
    CM2Model* model = this;

    do {
        if (!model->IsLoaded(0, !(model->m_creationFlags & INSTANCE_FLAGS::INSTANCE_INITIALIZE_ON_DEMAND))) {
            break;
        }

        if (model->m_loadedCallback) {
            model->m_loadedCallback(model, model->m_loadedArg);
            model->m_loadedCallback = nullptr;
        }

        model = model->m_attachParent;
    } while (model);
}

void CM2Model::SetLoadedCallback(void (*callback)(CM2Model*, void*), void* arg) {
    this->m_loadedCallback = callback;
    this->m_loadedArg = arg;
    this->UpdateLoaded();
}

void CM2Model::SetWorldTransform(const C3Vector& position, float rotation, float scale) {
    C44Matrix& matrix = this->m_worldTransform;
    matrix.Identity();
    matrix.RotateAroundZ(rotation);
    matrix.Scale(scale);
    matrix.d0 = position.x;
    matrix.d1 = position.y;
    this->m_runtimeFlags |= M2_FLAGS::M2_WORLD_TRANSFORM_VALID;
    matrix.d2 = position.z;
}

/// Counts one more user of a texture for as long as what is returned lives.
static std::shared_ptr<HTEXTURE__> ShareTexture(HTEXTURE texture) {
    // The handle is the address of the counted object: TextureClose.
    static_cast<CHandleObject*>(static_cast<void*>(texture))->m_refcount++;
    return { texture, TextureClose };
}

void CM2Model::ReplaceTexture(uint32_t type, HTEXTURE texture) {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        CM2ModelCall* call = new (__FILE__, __LINE__) CM2ModelCall();

        if (call) {
            call->m_type = EModelModQ::MODEL_REPLACE_TEXTURE;
            call->m_next = nullptr;
            call->m_time = this->m_scene->m_time;
            call->m_args[0] = type;
            call->m_args[1] = texture ? reinterpret_cast<uintptr_t>(HandleDuplicate(reinterpret_cast<HOBJECT>(texture))) : 0;
            *this->m_modelCallTail = call;
            this->m_modelCallTail = &call->m_next;
        }

        return;
    }

    const ModelDraws& draws = this->m_shared->GetDraws();
    const std::span<const ModelTexture> textures = this->m_shared->Model().textures;
    this->ReleaseMaterials();

    if (std::ranges::find(textures, type, &ModelTexture::kind) == textures.end()) {
        std::erase_if(this->m_otherTextures, [type](const GivenTexture& given) { return given.kind == type; });

        if (texture) {
            this->m_otherTextures.push_back({ type, ShareTexture(texture) });
        }
    }

    for (uint32_t i = 0; i < textures.size(); i++) {
        if (textures[i].kind != type) {
            continue;
        }

        if (this->m_textures[i]) {
            HandleClose(reinterpret_cast<HOBJECT>(this->m_textures[i]));
        }

        if (texture) {
            this->m_textures[i] = reinterpret_cast<HTEXTURE>(HandleDuplicate(reinterpret_cast<HOBJECT>(texture)));

            if (!TextureGetGxTex(this->m_textures[i], 0, nullptr)) {
                this->m_runtimeFlags &= ~M2_FLAGS::M2_DRAWABLE;
            }
        } else {
            this->m_textures[i] = nullptr;
        }
    }

    for (uint32_t i = 0; i < draws.ribbons.size(); i++) {
        this->m_ribbonEmitters[i]->ReplaceTexture(type, texture);
    }

    for (uint32_t i = 0; i < draws.emitters.size(); i++) {
        const uint16_t number = draws.emitters[i].textures[0];

        if (number < textures.size() && textures[number].kind == type) {
            this->m_particleEmitters[i]->SetTexture(texture);
        }
    }

    for (CM2Model* model = this->m_attachList; model; model = model->m_attachNext) {
        if (model->IsExtraModel() && std::ranges::find(model->m_onBody->model.textures, type, &ExtraModelTexture::kind) == model->m_onBody->model.textures.end()) {
            model->ReplaceTexture(type, texture);
        }
    }

    this->m_runtimeFlags &= ~M2_FLAGS::M2_UNKNOWN_10;
}

static uint32_t s_materialReleases;

uint32_t CM2Model::MaterialReleases() {
    return s_materialReleases;
}

void CM2Model::ReleaseMaterials() {
    if (!this->m_materials) {
        return;
    }

    JOBS_ASSERT_SERIAL();
    s_materialReleases++;
    this->m_shared->m_materials->Release(g_theGxDevicePtr ? g_theGxDevicePtr->World() : nullptr, this->m_materials);
    this->m_materials = nullptr;
    this->m_materialsFrame = -1;
}

void CM2Model::ReplaceParticleColor(uint32_t id, CImVector color0, CImVector color1, CImVector color2) {
    if (this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) {
        const std::span<const ModelEmitter> emitters = this->m_shared->GetDraws().emitters;

        for (uint32_t i = 0; i < emitters.size(); i++) {
            if (emitters[i].color == id) {
                this->m_particleEmitters[i]->SetParticleColors(color0, color1, color2);
            }
        }

        return;
    }

    CM2ModelCall* call = new (__FILE__, __LINE__) CM2ModelCall();

    if (call) {
        call->m_type = EModelModQ::MODEL_REPLACE_PARTICLE_COLOR;
        call->m_next = nullptr;
        call->m_time = this->m_scene->m_time;
        call->m_args[0] = id;
        call->m_args[1] = *reinterpret_cast<uint32_t*>(&color0);
        call->m_args[2] = *reinterpret_cast<uint32_t*>(&color1);
        call->m_args[3] = *reinterpret_cast<uint32_t*>(&color2);
        *this->m_modelCallTail = call;
        this->m_modelCallTail = &call->m_next;
    }
}

CAaBox CM2Model::GetMaxBoundingBoxPlusAttachments() {
    this->EnsureInitialized();

    CAaBox box = this->m_shared->Model().bounds;

    for (CM2Model* model = this->m_attachList; model; model = model->m_attachNext) {
        CAaBox child = model->GetMaxBoundingBoxPlusAttachments();

        // It is where the body is.
        if (model->IsExtraModel()) {
            box |= child;
            continue;
        }

        if (child.t.x < child.b.x && child.b.y > child.t.y && child.t.z < child.b.z) {
            continue;
        }

        const CAaBox& extent = this->m_shared->Model().bounds;
        float sizeX = child.t.x - child.b.x;
        float sizeY = child.t.y - child.b.y;
        float sizeZ = child.t.z - child.b.z;
        CAaBox grown;
        grown.b.x = extent.b.x - sizeX;
        grown.b.y = extent.b.y - sizeY;
        grown.b.z = extent.b.z - sizeZ;
        grown.t.x = sizeX + extent.t.x;
        grown.t.y = sizeY + extent.t.y;
        grown.t.z = sizeZ + extent.t.z;
        box |= grown;
    }

    return box;
}

CAaSphere CM2Model::GetMaxBoundingSpherePlusAttachments() {
    this->EnsureInitialized();

    CAaSphere sphere = SphereOf(this->m_shared->Model().bounds, this->m_shared->Model().radius);

    float radius = 0.0f;

    for (CM2Model* model = this->m_attachList; model; model = model->m_attachNext) {
        if (model->IsExtraModel()) {
            continue;
        }

        CAaSphere child = model->GetMaxBoundingSpherePlusAttachments();

        if (child.r > radius) {
            radius = child.r;
        }
    }

    sphere.r = radius + sphere.r;

    return sphere;
}

CAaBox CM2Model::GetCurrentBoundingBox() {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) || !(this->m_runtimeFlags & M2_FLAGS::M2_WORLD_TRANSFORM_VALID)) {
        CAaBox result;
        result.b.x = FLT_MAX;
        result.b.y = FLT_MAX;
        result.b.z = FLT_MAX;
        result.t.x = -FLT_MAX;
        result.t.y = -FLT_MAX;
        result.t.z = -FLT_MAX;
        return result;
    }

    // Its own file has the bounds of one pose alone.
    if (this->IsExtraModel()) {
        return this->m_attachParent->GetCurrentBoundingBox();
    }

    const ModelData& data = this->m_shared->Model();
    C44Matrix matrix;

    const uint16_t sequence = this->m_bones->sequence.m_sequenceIndex;

    if (!data.emitters.empty() || sequence >= data.skeleton->sequences.size()) {
        const C44Matrix* world = &this->m_worldTransform;

        if (this->m_attachParent) {
            matrix = this->m_matrixF4 * this->m_scene->m_viewInv;
            world = &matrix;
        }

        return CAaBox::Transform(data.bounds, *world);
    }

    const CAaBox& extent = data.SequenceBounds(sequence);
    CAaBox box;

    if (extent.IsInverted()) {
        box = extent;
    } else {
        const C44Matrix* world = &this->m_worldTransform;

        if (this->m_attachParent) {
            matrix = this->m_matrixF4 * this->m_scene->m_viewInv;
            world = &matrix;
        }

        box = CAaBox::Transform(extent, *world);
    }

    for (uint32_t i = 0; this->m_ribbonEmitters && i < data.ribbons.size(); i++) {
        box = box | this->m_ribbonEmitters[i]->GetWorldBounds();
    }

    return box;
}

CAaBox CM2Model::GetSplitBodyBoundingBox(uint32_t boneId) {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) || !(this->m_runtimeFlags & M2_FLAGS::M2_WORLD_TRANSFORM_VALID)) {
        CAaBox result;
        result.b.x = FLT_MAX;
        result.b.y = FLT_MAX;
        result.t.x = -FLT_MAX;
        result.b.z = FLT_MAX;
        result.t.y = -FLT_MAX;
        result.t.z = -FLT_MAX;
        return result;
    }

    const ModelData& data = this->m_shared->Model();
    const SkeletonData& skeleton = *data.skeleton;
    C44Matrix matrix;

    if (!data.emitters.empty()) {
        const C44Matrix* world = &this->m_worldTransform;

        if (this->m_attachParent) {
            matrix = this->m_matrixF4 * this->m_scene->m_viewInv;
            world = &matrix;
        }

        return CAaBox::Transform(data.bounds, *world);
    }

    const size_t count = skeleton.sequences.size();
    const uint16_t boneIndex = this->FindBone(boneId);

    if (count <= 1 || !boneIndex || boneIndex == SkeletonData::NONE || this->m_bones[boneIndex].sequence.m_sequenceIndex >= count || this->m_bones->sequence.m_sequenceIndex >= count) {
        return this->GetCurrentBoundingBox();
    }

    CAaBox box = data.SequenceBounds(this->m_bones->sequence.m_sequenceIndex);
    box |= data.SequenceBounds(this->m_bones[boneIndex].sequence.m_sequenceIndex);

    if (box.IsValid()) {
        const C44Matrix* world = &this->m_worldTransform;

        if (this->m_attachParent) {
            matrix = this->m_matrixF4 * this->m_scene->m_viewInv;
            world = &matrix;
        }

        box = CAaBox::Transform(box, *world);
    }

    for (uint32_t i = 0; this->m_ribbonEmitters && i < data.ribbons.size(); i++) {
        box |= this->m_ribbonEmitters[i]->GetWorldBounds();
    }

    return box;
}

void CM2Model::UnoptimizeVisibleGeometry() {
    this->m_joinsVisible = false;
    M2ModelOptGeo* optGeo = this->m_optGeo;

    if (!optGeo) {
        return;
    }

    if (optGeo->m_indexBuf) {
        CGxBuf* buf = optGeo->m_indexBuf;

        if (buf != g_theGxDevicePtr->BufStream(buf->m_pool->m_target, 0, 0)) {
            g_theGxDevicePtr->BufDestroy(buf);
        }
    }

    if (this->m_optGeo->m_indexPool) {
        g_theGxDevicePtr->PoolDestroy(this->m_optGeo->m_indexPool);
    }

    delete this->m_optGeo;
    this->m_optGeo = nullptr;
}

BOOL CM2Model::HasSequence(uint32_t id) {
    this->EnsureInitialized();

    return this->m_shared->Model().skeleton->FindSequence(id) != SkeletonData::NONE;
}

uint32_t CM2Model::ResolveSequenceFallback(uint32_t id) {
    if (id >= ANIM_COUNT) {
        return INVALID_ANIMATION;
    }

    this->EnsureInitialized();

    Animations::Fallbacks fallbacks(id);

    do {
        if (this->HasSequence(fallbacks.Id())) {
            return fallbacks.Id();
        }
    } while (fallbacks.Next());

    return INVALID_ANIMATION;
}

BOOL CM2Model::IsSequenceLoaded(uint32_t id) {
    if (id >= ANIM_COUNT) {
        return 0;
    }

    this->EnsureInitialized();

    return this->ResolveSequenceFallback(id) != 0xFFFFFFFF;
}

uint16_t CM2Model::FindSequenceIndex(uint32_t id, int32_t variation) const {
    const SkeletonData& skeleton = *this->m_shared->Model().skeleton;
    uint16_t index = skeleton.FindSequence(id);

    while (index < skeleton.sequences.size() && variation) {
        index = skeleton.sequences[index].variationNext;
        variation--;
    }

    return index < skeleton.sequences.size() ? index : SkeletonData::NONE;
}

uint32_t CM2Model::FindSequenceVariationCount(uint32_t id) const {
    const SkeletonData& skeleton = *this->m_shared->Model().skeleton;
    uint32_t count = 0;

    // No more than there are sequences: the variations of a file may come back to the first.
    for (uint16_t index = skeleton.FindSequence(id); index < skeleton.sequences.size() && count < skeleton.sequences.size(); index = skeleton.sequences[index].variationNext) {
        count++;
    }

    return count;
}

uint32_t CM2Model::GetSequenceVariationCount(uint32_t id) {
    this->EnsureInitialized();

    return this->FindSequenceVariationCount(id);
}

M2SequenceFallback* CM2Model::SequenceFallbackById(M2SequenceFallback* result, uint32_t id) {
    STORM_ASSERT(m_runtimeFlags & M2_FLAGS::M2_INITIALIZED);

    const SkeletonData& skeleton = *this->m_shared->Model().skeleton;
    uint32_t defaultId;

    if (this->HasSequence(ANIM_STAND)) {
        defaultId = ANIM_STAND;
    } else if (this->HasSequence(ANIM_CLOSED)) {
        defaultId = ANIM_CLOSED;
    } else {
        defaultId = skeleton.sequences.empty() ? INVALID_ANIMATION : skeleton.sequences[0].id;
    }

    int32_t direction = 1;
    int32_t reversals = 0;

    if (!this->HasSequence(id)) {
        Animations::Fallbacks fallbacks(id);

        do {
            const AnimationRow* row = fallbacks.Next();

            if (!row) {
                result->m_id = defaultId;
                result->m_mode = M2SequenceFallback::MODE_NORMAL;
                return result;
            }

            if (Animations::FallbackPlaysBackwards(*row)) {
                reversals += direction;
                direction = -direction;
            }

            if (Animations::FallbackHoldsLastFrame(*row)) {
                reversals += direction;
                direction = 0;
            }
        } while (!this->HasSequence(fallbacks.Id()));

        id = fallbacks.Id();

        if (direction <= 0) {
            result->m_id = id;

            if (direction >= 0) {
                result->m_mode = reversals > 0 ? M2SequenceFallback::MODE_REVERSE_FREEZE : M2SequenceFallback::MODE_FREEZE;
            } else {
                result->m_mode = M2SequenceFallback::MODE_REVERSE;
            }

            return result;
        }
    }

    result->m_id = id;
    result->m_mode = M2SequenceFallback::MODE_NORMAL;
    return result;
}

uint32_t CM2Model::GetBoneCount() const {
    // A model without bones moves as one.
    return std::max(this->m_shared->Model().skeleton->bones.Count(), 1u);
}

uint16_t CM2Model::FindBone(uint32_t boneId) const {
    const std::span<const uint16_t> keyBones = this->m_shared->Model().skeleton->keyBones;

    if (boneId == M2_KEY_BONE_NONE) {
        return 0;
    }

    return boneId < keyBones.size() ? keyBones[boneId] : SkeletonData::NONE;
}

BOOL CM2Model::HasBone(uint32_t boneId) {
    this->EnsureInitialized();

    return this->m_shared->Model().skeleton->bones.Count() && this->FindBone(boneId) != SkeletonData::NONE;
}

C3Vector CM2Model::GetBonePivot(uint32_t boneId) {
    if (!this->EnsureInitialized()) {
        return C3Vector(0.0f, 0.0f, 0.0f);
    }

    const std::span<const C3Vector> pivots = this->m_shared->Model().skeleton->bones.pivot;
    const uint16_t boneIndex = this->FindBone(boneId);

    STORM_ASSERT(boneIndex < this->GetBoneCount());

    if (boneIndex < pivots.size()) {
        return pivots[boneIndex];
    }

    return C3Vector(0.0f, 0.0f, 0.0f);
}

void CM2Model::SetBoneFlags(uint32_t boneId, uint32_t flags, uint32_t mask) {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        CM2ModelCall* call = new (__FILE__, __LINE__) CM2ModelCall();

        if (call) {
            call->m_type = EModelModQ::MODEL_SET_BONE_FLAGS;
            call->m_next = nullptr;
            call->m_time = this->m_scene->m_time;
            call->m_args[0] = boneId;
            call->m_args[1] = flags;
            call->m_args[2] = mask;
            *this->m_modelCallTail = call;
            this->m_modelCallTail = &call->m_next;
        }

        return;
    }

    const uint16_t index = this->FindBone(boneId);

    if (index < this->GetBoneCount()) {
        this->m_bones[index].flags = (mask & flags) | (static_cast<uint16_t>(this->m_bones[index].flags) & ~mask);
    }
}

int32_t CM2Model::GetBoneSequenceInfo(uint32_t boneId, M2BoneSequenceInfo& info) {
    if (!this->EnsureInitialized()) {
        return 0;
    }

    const uint16_t boneIndex = this->FindBone(boneId);

    STORM_ASSERT(boneIndex < this->GetBoneCount());

    if (boneIndex >= this->GetBoneCount()) {
        return 0;
    }

    M2ModelBone* bone = &this->m_bones[boneIndex];
    info.m_sequenceId = bone->sequenceId;
    info.m_variationIndex = bone->variationIndex;
    info.m_time = bone->sequence.m_startOffset + static_cast<uint32_t>((this->m_scene->m_time - bone->sequence.m_startTime) * bone->sequence.m_speed);
    info.m_speed = bone->sequence.m_speed;
    info.m_startTime = bone->sequence.m_startTime;
    info.m_endTime = bone->sequence.m_endTime;
    info.m_finished = bone->sequence.m_finished;

    uint16_t sequenceIndex = bone->sequence.m_sequenceIndex;

    if (sequenceIndex == 0xFFFF || info.m_time < this->m_shared->Model().skeleton->sequences[sequenceIndex].duration) {
        info.m_complete = 0;
    } else {
        info.m_complete = 1;
    }

    return 1;
}

uint32_t CM2Model::GetBoneSequenceId(uint32_t boneId) {
    if (!this->EnsureInitialized()) {
        return 0;
    }

    const uint16_t boneIndex = this->FindBone(boneId);

    STORM_ASSERT(boneIndex < this->GetBoneCount());

    if (boneIndex < this->GetBoneCount()) {
        return this->m_bones[boneIndex].sequenceId;
    }

    return 0;
}

uint32_t CM2Model::GetBoneSequenceAnimId(uint32_t boneId, uint32_t* variation) {
    if (variation) {
        *variation = 0;
    }

    if (!this->EnsureInitialized()) {
        return INVALID_ANIMATION;
    }

    const std::span<const ModelSequence> sequences = this->m_shared->Model().skeleton->sequences;
    const uint16_t boneIndex = this->FindBone(boneId);

    STORM_ASSERT(boneIndex < this->GetBoneCount());

    if (boneIndex >= this->GetBoneCount()) {
        return INVALID_ANIMATION;
    }

    uint16_t sequenceIndex = this->m_bones[boneIndex].sequence.m_sequenceIndex;

    if (sequenceIndex >= sequences.size()) {
        return INVALID_ANIMATION;
    }

    if (variation) {
        *variation = sequences[sequenceIndex].variation;
    }

    return sequences[sequenceIndex].id;
}

float CM2Model::GetBoneSequenceSpeed(uint32_t boneId) {
    if (!this->EnsureInitialized()) {
        return 1.0f;
    }

    const uint16_t boneIndex = this->FindBone(boneId);

    STORM_ASSERT(boneIndex < this->GetBoneCount());

    if (boneIndex < this->GetBoneCount()) {
        return this->m_bones[boneIndex].sequence.m_speed;
    }

    return 1.0f;
}

int32_t CM2Model::OnSequenceInterrupted(uint32_t boneId, uint16_t boneIndex) {
    M2SequenceCallback callback = this->m_sequenceCallback;
    M2ModelBone* bone = &this->m_bones[boneIndex];

    if (!callback || bone->sequence.m_sequenceIndex == 0xFFFF || bone->sequence.m_finished) {
        return 1;
    }

    const ModelBones& bones = this->m_shared->Model().skeleton->bones;

    if (boneIndex && bones.keyBone[boneIndex] == -1) {
        return 1;
    }

    uint32_t id = boneIndex >= bones.Count() || bones.parent[boneIndex] == ModelBones::NO_PARENT ? 0xFFFFFFFF : boneId;
    this->m_refCount++;
    callback(this, id, bone->sequenceId, 1, 0, this->m_sequenceCallbackParam);

    int32_t result = this->Release();

    return result ? 1 : result;
}

int32_t CM2Model::BoneHasParent(uint32_t boneId) {
    this->EnsureInitialized();

    const std::span<const uint16_t> parents = this->m_shared->Model().skeleton->bones.parent;
    const uint16_t boneIndex = this->FindBone(boneId);

    return boneIndex && boneIndex < parents.size() && parents[boneIndex] != ModelBones::NO_PARENT;
}

void CM2Model::SetupBoneSequence(uint16_t sequenceIndex, M2SequenceFallback fallback, uint32_t time, float speed, M2ModelBoneSeq* boneSequence) {
    const ModelSequence* const sequence = &this->m_shared->Model().skeleton->sequences[sequenceIndex];
    const int32_t minRepeat = static_cast<int32_t>(sequence->replayMin);
    int32_t random = rand();
    uint32_t startOffset = 0;
    uint32_t repeats = minRepeat + (static_cast<int32_t>(sequence->replayMax) - minRepeat) * random / 0x8000;
    repeats += repeats == 0;
    uint32_t duration = repeats * sequence->duration;

    if (fallback.m_mode == M2SequenceFallback::MODE_REVERSE || fallback.m_mode == M2SequenceFallback::MODE_REVERSE_FREEZE) {
        speed = -speed;
    }

    float invSpeed = 0.0f;

    if (speed < 0.0f) {
        startOffset = duration;
    }

    if (fallback.m_mode == M2SequenceFallback::MODE_FREEZE || fallback.m_mode == M2SequenceFallback::MODE_REVERSE_FREEZE) {
        speed = 0.0f;
    }

    if (fabsf(speed) > 0.0000099999997f) {
        invSpeed = 1.0f / speed;
    }

    CM2Scene* scene = this->m_scene;
    float absInvSpeed = fabsf(invSpeed);
    uint32_t startTime = scene->m_time - static_cast<uint32_t>(time * absInvSpeed);

    if (!((scene->m_flags & CM2Scene::SCENE_FLAGS::PROCESSING_CALLBACKS) != 0)) {
        startTime++;
    }

    boneSequence->m_sequenceIndex = sequenceIndex;
    boneSequence->m_startTime = startTime;
    boneSequence->m_repeatCount = repeats;
    boneSequence->m_finished = 0;
    boneSequence->m_endTime = static_cast<uint32_t>(absInvSpeed * duration) + startTime;
    boneSequence->m_startOffset = startOffset;
    boneSequence->m_speed = speed;
    boneSequence->m_invSpeed = invSpeed;
}

void CM2Model::SetPrimaryBoneSequence(uint16_t sequenceIndex, uint16_t boneIndex, M2SequenceFallback fallback, uint32_t time, float speed, int32_t blend) {
    M2ModelBone* bone = &this->m_bones[boneIndex];
    const ModelSequence* const sequence = &this->m_shared->Model().skeleton->sequences[sequenceIndex];

    if (blend) {
        if (!bone->sequence.m_finished || sequenceIndex != bone->sequence.m_sequenceIndex) {
            float weight = 0.0f;

            if (bone->secondarySequence.m_sequenceIndex != 0xFFFF) {
                float t = (bone->blendEndTime - this->m_scene->m_time) * bone->invBlendDuration;

                if (t >= 0.0f) {
                    weight = t <= 1.0f ? t * ((3.0f - (t + t)) * t) : 1.0f;
                }
            }

            if (bone->secondarySequence.m_sequenceIndex == 0xFFFF || weight * bone->blendWeightMax <= 0.5f) {
                bone->secondarySequence = bone->sequence;
                bone->blendEndTime = sequence->blendTimeIn + this->m_scene->m_time;
                bone->invBlendDuration = sequence->blendTimeIn ? 1.0f / sequence->blendTimeIn : 1.0f;
                bone->blendWeightMax = 1.0f;
            }
        }
    } else {
        bone->secondarySequence.m_sequenceIndex = 0xFFFF;
    }

    this->SetupBoneSequence(sequenceIndex, fallback, time, speed, &bone->sequence);

    if (bone->sequence.m_startTime == bone->sequence.m_endTime || ((sequence->flags & ModelSequence::F_NOT_LOOPING) && static_cast<int32_t>(bone->sequence.m_endTime - this->m_scene->m_time) <= 0)) {
        bone->sequence.m_finished = 1;
    }

    if (!bone->animListPrev) {
        bone->animListPrev = &this->m_animListHead;
        bone->activeNext = this->m_animListHead;

        if (this->m_animListHead != 0xFFFF) {
            this->m_bones[this->m_animListHead].animListPrev = &bone->activeNext;
        }

        this->m_animListHead = boneIndex;
    }
}

void CM2Model::SetSecondaryBoneSequence(uint16_t sequenceIndex, uint16_t boneIndex, M2SequenceFallback fallback, uint32_t time, float speed) {
    M2ModelBone* bone = &this->m_bones[boneIndex];
    uint32_t duration = this->m_shared->Model().skeleton->sequences[sequenceIndex].duration;

    bone->blendEndTime = duration + this->m_scene->m_time;
    bone->invBlendDuration = duration ? 1.0f / duration : 1.0f;
    bone->blendWeightMax = 0.75f;
    this->SetupBoneSequence(sequenceIndex, fallback, time, speed, &bone->secondarySequence);
}

void CM2Model::PickRandomSequenceVariation(uint32_t* variation, uint16_t* sequenceIndex) {
    *variation = 0;

    uint32_t count = 0;
    int32_t random = rand();
    uint16_t index = *sequenceIndex;

    const std::span<const ModelSequence> sequences = this->m_shared->Model().skeleton->sequences;

    while (index < sequences.size() && count < sequences.size()) {
        const ModelSequence* const sequence = &sequences[index];

        if (static_cast<uint32_t>(random) < sequence->frequency) {
            *sequenceIndex = index;
            *variation = count;
            return;
        }

        index = sequence->variationNext;
        random -= sequence->frequency;
        count++;
    }
}

void CM2Model::SetBoneSequenceTime(uint32_t boneId, uint32_t time) {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        CM2ModelCall* call = new (__FILE__, __LINE__) CM2ModelCall();

        if (call) {
            call->m_type = EModelModQ::MODEL_SET_BONE_SEQUENCE_TIME;
            call->m_next = nullptr;
            call->m_time = this->m_scene->m_time;
            call->m_args[0] = boneId;
            call->m_args[1] = time;
            *this->m_modelCallTail = call;
            this->m_modelCallTail = &call->m_next;
        }

        return;
    }

    const uint16_t index = this->FindBone(boneId);

    if (index >= this->GetBoneCount()) {
        return;
    }

    M2ModelBone* bone = &this->m_bones[index];
    uint16_t sequenceIndex = bone->sequence.m_sequenceIndex;

    if (sequenceIndex == 0xFFFF) {
        return;
    }

    float absInvSpeed = fabsf(bone->sequence.m_invSpeed);
    uint32_t duration = bone->sequence.m_repeatCount * this->m_shared->Model().skeleton->sequences[sequenceIndex].duration;
    uint32_t startTime = this->m_scene->m_time - static_cast<uint32_t>(time * absInvSpeed);
    bone->sequence.m_startTime = startTime;
    bone->sequence.m_endTime = startTime + static_cast<uint32_t>(absInvSpeed * duration);
}

void CM2Model::HoldSequenceEnd(uint32_t boneId) {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        return;
    }

    const uint16_t index = this->FindBone(boneId);
    const uint32_t now = std::max(this->m_scene->m_time, 1u);

    if (index < this->GetBoneCount() && this->m_bones[index].sequence.m_sequenceIndex != 0xFFFF) {
        // The animation that is over is not the one asked for last, whose keys are still read: that one plays once they are there.
        if (this->HasDeferredSequence(index, true)) {
            return;
        }

        M2ModelBoneSeq& state = this->m_bones[index].sequence;
        const ModelSequence& sequence = this->m_shared->Model().skeleton->sequences[state.m_sequenceIndex];
        // One that loops is at its start again at its full length. One that does not has its last keys there.
        const uint32_t loops = sequence.flags & ModelSequence::F_NOT_LOOPING ? 0 : 1;
        state.m_startOffset = sequence.duration && state.m_speed >= 0.0f ? sequence.duration - loops : 0;
        state.m_startTime = now;
        state.m_endTime = now + loops;
    }

    this->m_lastAnimTime = now;
}

void CM2Model::SetBoneSequenceSpeed(uint32_t boneId, float speed) {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        CM2ModelCall* call = new (__FILE__, __LINE__) CM2ModelCall();

        if (call) {
            call->m_type = EModelModQ::MODEL_SET_BONE_SEQUENCE_SPEED;
            call->m_next = nullptr;
            *reinterpret_cast<float*>(&call->m_args[1]) = speed;
            call->m_time = this->m_scene->m_time;
            call->m_args[0] = boneId;
            *this->m_modelCallTail = call;
            this->m_modelCallTail = &call->m_next;
        }

        return;
    }

    const uint16_t index = this->FindBone(boneId);

    if (index >= this->GetBoneCount()) {
        return;
    }

    M2ModelBone* bone = &this->m_bones[index];
    uint16_t sequenceIndex = bone->sequence.m_sequenceIndex;

    if (sequenceIndex == 0xFFFF) {
        return;
    }

    uint32_t now = this->m_scene->m_time;
    uint32_t duration = bone->sequence.m_repeatCount * this->m_shared->Model().skeleton->sequences[sequenceIndex].duration;
    float invSpeed = fabsf(speed) <= 0.0000099999997f ? 0.0f : 1.0f / speed;
    float absInvSpeed = fabsf(invSpeed);
    // One started in this frame starts a moment from now: what it has played is below zero.
    const int32_t elapsed = static_cast<int32_t>(static_cast<float>(static_cast<int32_t>(now - bone->sequence.m_startTime)) * bone->sequence.m_speed);
    const int32_t played = static_cast<int32_t>(static_cast<float>(elapsed + static_cast<int32_t>(bone->sequence.m_startOffset)) * absInvSpeed);
    const uint32_t startTime = now - static_cast<uint32_t>(played);
    bone->sequence.m_startTime = startTime;
    bone->sequence.m_endTime = static_cast<uint32_t>(startTime + absInvSpeed * duration);
    bone->sequence.m_speed = speed;
    bone->sequence.m_invSpeed = invSpeed;
}

void CM2Model::LoadSequence(uint32_t id) {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        CM2ModelCall* call = new (__FILE__, __LINE__) CM2ModelCall();

        if (call) {
            call->m_type = EModelModQ::MODEL_LOAD_SEQUENCE;
            call->m_next = nullptr;
            call->m_time = this->m_scene->m_time;
            call->m_args[0] = id;
            *this->m_modelCallTail = call;
            this->m_modelCallTail = &call->m_next;
        }

        return;
    }

    M2SequenceFallback fallback;
    this->SequenceFallbackById(&fallback, id);

    uint32_t key = fallback.m_id | (fallback.m_mode << M2SequenceFallback::MODE_KEY_SHIFT);
    const std::span<const ModelSequence> sequences = this->m_shared->Model().skeleton->sequences;

    size_t steps = 0;

    for (uint16_t index = this->m_shared->Model().skeleton->FindSequence(key); index < sequences.size() && steps < sequences.size(); index = sequences[index].variationNext, steps++) {
        if (this->m_shared->GetKeysState(index) == ModelKeysState::Apart) {
            this->m_shared->LoadLowPrioritySequence(index);
        }
    }
}

void CM2Model::SetBoneSets(std::span<const uint32_t> files) {
    JOBS_ASSERT_SERIAL();

    if (files.empty()) {
        this->m_boneSets.reset();
        return;
    }

    if (!this->m_boneSets) {
        this->m_boneSets = std::make_unique<ModelBoneSets>();
    }

    this->m_boneSets->Ask(files);
}

namespace {

/// The point the extra models are attached to: none that a file or the game knows, so that only SetExtraModels takes them away.
constexpr uint32_t EXTRA_MODEL_POINT = 0xFFFFFFFE;

void ShowSections(CM2Model& model, std::span<const uint32_t> sections) {
    model.SetGeometryVisible(0, UINT32_MAX, 0);

    for (const uint32_t section : sections) {
        model.SetGeometryVisible(section, section, 1);
    }
}

} // namespace

bool CM2Model::IsRefused() const {
    return this->m_shared->GetLoadState() == ModelLoadState::Refused;
}

void CM2Model::JoinExtraModel() {
    const uint32_t both = this->m_runtimeFlags & this->m_attachParent->m_runtimeFlags;

    if ((both & M2_FLAGS::M2_INITIALIZED) && !this->m_onBody->bones) {
        this->m_onBody->bones = ExtraModelBones::Of(*this->m_shared->Model().skeleton, *this->m_attachParent->m_shared->Model().skeleton);
    }
}

void CM2Model::SetExtraModels(std::span<const ExtraModel> models) {
    JOBS_ASSERT_SERIAL();

    for (CM2Model* model = this->m_attachList; model;) {
        CM2Model* const next = model->m_attachNext;

        if (model->IsExtraModel() && std::ranges::none_of(models, [model](const ExtraModel& wanted) { return wanted.IsSameModel(model->m_onBody->model); })) {
            model->DetachFromParent();
        }

        model = next;
    }

    for (const ExtraModel& wanted : models) {
        CM2Model* model = this->m_attachList;

        while (model && !(model->IsExtraModel() && wanted.IsSameModel(model->m_onBody->model))) {
            model = model->m_attachNext;
        }

        if (model) {
            if (model->m_onBody->model.sections != wanted.sections) {
                model->m_onBody->model.sections = wanted.sections;
                ShowSections(*model, wanted.sections);
            }

            continue;
        }

        if (!SFile::FileExists(FileKey(wanted.file))) {
            CGxDevice::Log("Extra model refused: %u: the file is not there", wanted.file);
            continue;
        }

        model = this->m_scene->CreateModel(FileKey(wanted.file), 0);

        if (!model) {
            continue;
        }

        model->m_onBody = std::make_unique<ExtraModelOnBody>();
        model->m_onBody->model = wanted;
        model->m_shared->FollowOtherBones();
        ShowSections(*model, wanted.sections);

        if (this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) {
            const std::span<const ModelTexture> textures = this->m_shared->Model().textures;

            for (size_t i = 0; i < textures.size(); i++) {
                // What the file of the body puts there is no texture of the look.
                if (textures[i].kind && this->m_textures[i] != this->m_shared->m_textures[i]) {
                    model->ReplaceTexture(textures[i].kind, this->m_textures[i]);
                }
            }

            for (const GivenTexture& given : this->m_otherTextures) {
                model->ReplaceTexture(given.kind, given.texture.get());
            }
        }

        for (const ExtraModelTexture& texture : wanted.textures) {
            CStatus status;
            const HTEXTURE file = texture.file.IsEmpty() ? TextureCreateSolid(CImVector(texture.plain, texture.plain, texture.plain, texture.plain)) : TextureCreate(texture.file, CGxTexFlags(GxTex_LinearMipLinear, 1, 1, 0, 0, 0, 1), &status, 0);
            model->ReplaceTexture(texture.kind, file);

            if (file) {
                TextureClose(file);
            }
        }

        model->AttachToParent(this, EXTRA_MODEL_POINT, nullptr, 1);
        model->JoinExtraModel();
        model->Release();
    }
}

void CM2Model::SetBoneProceduralTransform(uint32_t boneId, const C44Matrix& matrix) {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        CM2ModelCall* call = new (__FILE__, __LINE__) CM2ModelCall();

        if (call) {
            call->m_type = EModelModQ::MODEL_SET_BONE_PROCEDURAL_TRANSFORM;
            call->m_next = nullptr;
            call->m_time = this->m_scene->m_time;
            call->m_args[0] = boneId;
            memcpy(&call->m_args[1], &matrix, sizeof(C44Matrix));
            *this->m_modelCallTail = call;
            this->m_modelCallTail = &call->m_next;
        }

        return;
    }

    const uint16_t index = this->FindBone(boneId);

    if (index >= this->GetBoneCount()) {
        return;
    }

    M2ModelBone* bone = &this->m_bones[index];

    if (!bone->proceduralTransform) {
        bone->proceduralTransform = static_cast<C44Matrix*>(SIMD::AllocA16(sizeof(C44Matrix), __FILE__, __LINE__));
    }

    *bone->proceduralTransform = matrix;
}

BOOL CM2Model::HasAttachment(uint32_t id) {
    this->EnsureInitialized();

    return this->m_shared->Model().skeleton->FindAttachment(id) != SkeletonData::NONE;
}

C3Vector CM2Model::GetAttachmentPivot(uint32_t id) {
    this->EnsureInitialized();

    const SkeletonData& skeleton = *this->m_shared->Model().skeleton;
    const uint16_t index = skeleton.FindAttachment(id);

    return index != SkeletonData::NONE ? skeleton.attachments[index].position : C3Vector(0.0f, 0.0f, 0.0f);
}

void CM2Model::DetachFromParent() {
    STORM_ASSERT(m_attachParent);

    if (this->m_attachPrev) {
        *this->m_attachPrev = this->m_attachNext;
    }

    if (this->m_attachNext) {
        this->m_attachNext->m_attachPrev = this->m_attachPrev;
    }

    this->m_runtimeFlags &= ~M2_FLAGS::M2_ATTACHED_TO_ROOT;

    STORM_ASSERT((int) m_refCount > 0);
    bool release = this->m_refCount-- == 1;
    this->m_attachPrev = nullptr;
    this->m_attachNext = nullptr;
    this->m_attachParent = nullptr;
    this->m_attachmentId = MODEL_ATTACHMENT_ID::ATTACH_NONE;
    this->m_frameOfReference = nullptr;

    if (release) {
        STORM_ASSERT(g_modelPool);
        g_modelPool->Delete(this);
    }
}

void CM2Model::DetachAllChildrenById(uint32_t id) {
    CM2Model* model = this->m_attachList;

    while (model) {
        CM2Model* next = model->m_attachNext;

        if (model->m_attachmentId == id) {
            STORM_ASSERT(model->m_attachParent);

            if (model->m_attachPrev) {
                *model->m_attachPrev = model->m_attachNext;
            }

            if (model->m_attachNext) {
                model->m_attachNext->m_attachPrev = model->m_attachPrev;
            }

            model->m_runtimeFlags &= ~M2_FLAGS::M2_ATTACHED_TO_ROOT;

            STORM_ASSERT((int) model->m_refCount > 0);
            bool release = model->m_refCount-- == 1;
            model->m_attachPrev = nullptr;
            model->m_attachNext = nullptr;
            model->m_attachParent = nullptr;
            model->m_attachmentId = MODEL_ATTACHMENT_ID::ATTACH_NONE;
            model->m_frameOfReference = nullptr;

            if (release) {
                STORM_ASSERT(g_modelPool);
                g_modelPool->Delete(model);
            }
        }

        model = next;
    }
}

BOOL CM2Model::HasEvent(uint32_t id) {
    this->EnsureInitialized();

    return this->m_shared->Model().FindEvent(id) != nullptr;
}

C3Vector CM2Model::GetEventPivot(uint32_t id) {
    this->EnsureInitialized();

    const ModelEvent* const event = this->m_shared->Model().FindEvent(id);

    return event ? event->position : C3Vector(0.0f, 0.0f, 0.0f);
}

uint32_t CM2Model::GetEventSequenceTime(uint32_t sequenceId, uint32_t eventId) {
    this->EnsureInitialized();

    const ModelData& data = this->m_shared->Model();
    const uint16_t index = data.skeleton->FindSequence(sequenceId);
    const ModelEvent* const event = data.FindEvent(eventId);

    if (index == SkeletonData::NONE || !event) {
        return 0;
    }

    const std::span<const uint32_t> times = TimesOf(*this->m_shared, *event, index);

    return times.empty() ? 0 : times[0];
}

BOOL CM2Model::HasCamera(uint32_t id) {
    this->EnsureInitialized();

    const std::span<const uint16_t> lookup = this->m_shared->Model().cameraLookup;

    return id < lookup.size() && lookup[id] != 0xFFFF;
}

HCAMERA CM2Model::GetCameraById(uint32_t id) {
    if (!this->HasCamera(id)) {
        return nullptr;
    }

    return this->m_cameras[this->m_shared->Model().cameraLookup[id]].m_camera;
}

void CM2Model::SetEmittersEnabled(BOOL enabled) {
    if (this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) {
        const uint32_t count = this->GetParticleEmitterCount();

        for (uint32_t i = 0; i < count; i++) {
            CParticleEmitter2* emitter = this->m_particleEmitters[i];

            if (enabled) {
                emitter->m_flags |= CParticleEmitter2::RUNTIME_FLAGS::USER_ENABLED;
            } else {
                emitter->m_flags &= ~CParticleEmitter2::RUNTIME_FLAGS::USER_ENABLED;
            }
        }
    } else {
        CM2ModelCall* call = new (__FILE__, __LINE__) CM2ModelCall();

        if (call) {
            call->m_type = EModelModQ::MODEL_SET_EMITTERS_ENABLED;
            call->m_next = nullptr;
            call->m_time = this->m_scene->m_time;
            call->m_args[0] = enabled;
            *this->m_modelCallTail = call;
            this->m_modelCallTail = &call->m_next;
        }
    }
}

uint32_t CM2Model::GetNumGeometryBatches() {
    if (!this->EnsureInitialized()) {
        return 0;
    }

    return static_cast<uint32_t>(std::ranges::count_if(this->GetDrawnBatches(), [this](const ModelDrawnBatch& drawn) { return this->IsBatchShown(drawn.batch) && this->GetBatchAlpha(drawn.batch) >= LEAST_ALPHA; }));
}

uint32_t CM2Model::GetNumCombinableDoodadBatches() {
    if (!this->EnsureInitialized()) {
        return 0;
    }

    return static_cast<uint32_t>(std::ranges::count_if(this->GetDrawnBatches(), [this](const ModelDrawnBatch& drawn) {
        return this->IsBatchShown(drawn.batch) && this->GetBatchAlpha(drawn.batch) >= LEAST_ALPHA && this->IsBatchDoodadCompatible(drawn.batch);
    }));
}

uint32_t CM2Model::GetNumPrimitives() {
    if (!this->EnsureInitialized()) {
        return 0;
    }

    const ModelDraws& draws = this->m_shared->GetDraws();
    const std::span<const ModelSection> sections = this->GetDrawnSections();
    uint32_t primitives = 0;

    for (const ModelDrawnBatch& drawn : this->GetDrawnBatches()) {
        if (this->IsBatchShown(drawn.batch) && this->GetBatchAlpha(drawn.batch) >= LEAST_ALPHA) {
            primitives += sections[drawn.batch.section].indexCount / 3;
        }
    }

    for (uint32_t i = 0; i < draws.ribbons.size(); i++) {
        if (this->m_ribbons[i].m_visibilityTrack.m_currentValue) {
            primitives += this->m_ribbonEmitters[i]->GetNumPrimitives();
        }
    }

    for (uint32_t i = 0; i < draws.emitters.size(); i++) {
        if (this->m_particles[i].m_active && this->m_effectiveAlpha >= 0.0001f) {
            primitives += this->m_particleEmitters[i]->GetNumPrimitives();
        }
    }

    return primitives;
}

M2ModelBoneSeq::M2ModelBoneSeq() {
    this->m_speed = 0.0f;
    this->m_repeatCount = 1;
    this->m_invSpeed = 0.0f;
    this->m_finished = 1;
    this->m_pickRandomVariation = 1;
    this->m_currentTime = 0;
    this->m_animIndex = 0xFFFF;
    this->m_sourceBoneIndex = 0xFFFF;
    this->m_sequenceIndex = 0xFFFF;
    this->m_startTime = 0;
    this->m_endTime = 0;
    this->m_startOffset = 0;
}

M2ModelBone::M2ModelBone() {
    this->invBlendDuration = 0.0f;
    this->blendFactor = 0.0f;
    this->proceduralTransform = nullptr;
    this->flags = 0;
    this->blendWeightMax = 1.0f;
    this->sequenceId = INVALID_ANIMATION;
    this->variationIndex = 0;
    this->blendEndTime = 0;
    this->animListPrev = nullptr;
    this->activeNext = 0xFFFF;
}

CM2Model::CM2Model() {
    this->m_scaleSq = 0.0f;
    this->m_refCount = 1;
    this->m_runtimeFlags = (this->m_runtimeFlags & M2_FLAGS::M2_CONSTRUCTOR_KEEP_MASK) | M2_FLAGS::M2_CONSTRUCTOR_SET_MASK;
    this->m_creationFlags = 0;
    this->m_scenePrev = nullptr;
    this->m_sceneNext = nullptr;
    this->m_callbackPrev = nullptr;
    this->m_callbackNext = nullptr;
    this->m_loadedCallback = nullptr;
    this->m_loadedArg = nullptr;
    this->m_scene = nullptr;
    this->m_shared = nullptr;
    this->m_model30 = nullptr;
    this->m_modelCallList = nullptr;
    this->m_modelCallTail = nullptr;
    this->m_animatePrev = nullptr;
    this->m_animateNext = nullptr;
    this->m_attachParent = nullptr;
    this->m_attachments = nullptr;
    this->m_attachList = nullptr;
    this->m_attachPrev = nullptr;
    this->m_attachNext = nullptr;
    this->m_lastAnimTime = 0;
    this->m_drawPrev = nullptr;
    this->m_drawNext = nullptr;
    this->m_loops = nullptr;
    this->m_loopOrigin = 0;
    this->m_sequenceCallback = nullptr;
    this->m_sequenceCallbackParam = 0;
    this->m_lastEmitterTime = 0;
    this->m_uint90 = 0;
    this->m_bones = nullptr;
    this->m_boneMatrices = nullptr;
    this->m_skinSections = nullptr;
    this->m_colors = nullptr;
    this->m_textures = nullptr;
    this->m_textureWeights = nullptr;
    this->m_textureTransforms = nullptr;
    this->m_textureMatrices = nullptr;
    this->m_animListHead = 0xFFFF;
    this->m_attachmentIndex = 0xFFFF;
    this->m_frameStamp = 0xFFFFFFFF;
    this->m_attachmentId = MODEL_ATTACHMENT_ID::ATTACH_NONE;
    this->m_worldTransform.a0 = 1.0f;
    this->m_worldTransform.b1 = 1.0f;
    this->m_worldTransform.c2 = 1.0f;
    this->m_worldTransform.d3 = 1.0f;
    this->m_worldTransform.a1 = 0.0f;
    this->m_worldTransform.a2 = 0.0f;
    this->m_worldTransform.a3 = 0.0f;
    this->m_worldTransform.b0 = 0.0f;
    this->m_worldTransform.b2 = 0.0f;
    this->m_worldTransform.b3 = 0.0f;
    this->m_worldTransform.c0 = 0.0f;
    this->m_worldTransform.c1 = 0.0f;
    this->m_worldTransform.c3 = 0.0f;
    this->m_worldTransform.d0 = 0.0f;
    this->m_worldTransform.d1 = 0.0f;
    this->m_worldTransform.d2 = 0.0f;
    this->m_matrixF4.a0 = 1.0f;
    this->m_matrixF4.b1 = 1.0f;
    this->m_matrixF4.c2 = 1.0f;
    this->m_matrixF4.d3 = 1.0f;
    this->m_matrixF4.a1 = 0.0f;
    this->m_matrixF4.a2 = 0.0f;
    this->m_matrixF4.a3 = 0.0f;
    this->m_matrixF4.b0 = 0.0f;
    this->m_matrixF4.b2 = 0.0f;
    this->m_matrixF4.b3 = 0.0f;
    this->m_matrixF4.c0 = 0.0f;
    this->m_matrixF4.c1 = 0.0f;
    this->m_matrixF4.c3 = 0.0f;
    this->m_matrixF4.d0 = 0.0f;
    this->m_matrixF4.d1 = 0.0f;
    this->m_matrixF4.d2 = 0.0f;
    this->m_frameOfReferenceMatrix.a0 = 1.0f;
    this->m_frameOfReferenceMatrix.b1 = 1.0f;
    this->m_frameOfReferenceMatrix.c2 = 1.0f;
    this->m_frameOfReferenceMatrix.d3 = 1.0f;
    this->m_frameOfReferenceMatrix.a1 = 0.0f;
    this->m_frameOfReferenceMatrix.a2 = 0.0f;
    this->m_frameOfReferenceMatrix.a3 = 0.0f;
    this->m_frameOfReferenceMatrix.b0 = 0.0f;
    this->m_frameOfReferenceMatrix.b2 = 0.0f;
    this->m_frameOfReferenceMatrix.b3 = 0.0f;
    this->m_frameOfReferenceMatrix.c0 = 0.0f;
    this->m_frameOfReferenceMatrix.c1 = 0.0f;
    this->m_frameOfReferenceMatrix.c3 = 0.0f;
    this->m_frameOfReferenceMatrix.d0 = 0.0f;
    this->m_frameOfReferenceMatrix.d1 = 0.0f;
    this->m_frameOfReferenceMatrix.d2 = 0.0f;
    this->m_frameOfReference = nullptr;
    this->m_fadeAlpha = 1.0f;
    this->m_baseAlpha = 1.0f;
    this->m_diffuseTintR = 1.0f;
    this->m_diffuseTintG = 1.0f;
    this->m_diffuseTintB = 1.0f;
    this->m_emissiveTintR = 0.0f;
    this->m_emissiveTintG = 0.0f;
    this->m_emissiveTintB = 0.0f;
    this->m_effectiveAlpha = 1.0f;
    this->m_alpha = 1.0f;
    this->m_diffuseColor.x = 1.0f;
    this->m_diffuseColor.y = 1.0f;
    this->m_diffuseColor.z = 1.0f;
    this->m_emissiveColor.x = 0.0f;
    this->m_emissiveColor.y = 0.0f;
    this->m_emissiveColor.z = 0.0f;
    this->m_drawCallback = nullptr;
    this->m_drawArg = nullptr;
    this->unk_01B8 = 1.0f;
    this->m_eventCallback = nullptr;
    this->m_eventCallbackParam = 0;
    this->m_lights = nullptr;
    this->m_currentLighting = nullptr;
    this->m_lightingCallback = nullptr;
    this->m_lightingArg = nullptr;
    this->m_cameras = nullptr;
    this->m_ribbons = nullptr;
    this->m_ribbonEmitters = nullptr;
    this->m_particles = nullptr;
    this->m_particleEmitters = nullptr;
    this->m_particlePrev = nullptr;
    this->m_particleNext = nullptr;
    this->m_optGeo = nullptr;
    this->m_materials = nullptr;
    this->m_materialReplacements = 0;
    this->m_materialsFrame = -1;
    this->m_materialsFixed = false;
    this->m_groupPass = 0;
    this->m_groupNumber = 0;
    this->m_fileProgramsFrame = -1;
    this->m_lastFilePrograms = FilePrograms::NotAsked;
    this->m_hitTestMode = HIT_TEST_RENDER;
    this->m_hitTestPrev = nullptr;
    this->m_hitTestNext = nullptr;
    this->m_hitTestOwner = nullptr;
    this->m_hitTestGroup = 0;

#ifdef TOUNDRA_DEBUG_FEATURES
    this->m_debugBounds = DEBUG_BOUNDS_NONE;
    this->m_debugCollision = 0;
    this->m_debugUnselectableColor = 0;
#endif
}

void CM2Model::FreeInternalResources() {
    M2ModelBone* bones = this->m_bones;

    if (!bones) {
        return;
    }

    this->m_bones = nullptr;

    if (this->m_loops) {
        this->m_loops = nullptr;
    }

    if (this->m_skinSections) {
        this->m_skinSections = nullptr;
    }

    if (this->m_colors) {
        this->m_colors = nullptr;
    }

    if (this->m_textureWeights) {
        this->m_textureWeights = nullptr;
    }

    if (this->m_textureTransforms) {
        this->m_textureTransforms = nullptr;
    }

    if (this->m_attachments) {
        this->m_attachments = nullptr;
    }

    if (this->m_lights) {
        for (uint32_t i = 0; i < this->m_shared->Model().lights.size(); i++) {
            this->m_lights[i].m_light.Unlink();
        }

        this->m_lights = nullptr;
    }

    if (this->m_cameras) {
        this->m_cameras = nullptr;
    }

    if (this->m_ribbons) {
        this->m_ribbons = nullptr;
    }

    if (this->m_particles) {
        this->m_particles = nullptr;
    }

    SMemFree(bones, __FILE__, __LINE__, 0);
}

CAaSphere CM2Model::GetCurrentBoundingSphere() {
    CAaSphere result;

    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) || !(this->m_runtimeFlags & M2_FLAGS::M2_WORLD_TRANSFORM_VALID)) {
        result.c = C3Vector(0.0f, 0.0f, 0.0f);
        result.r = 0.0f;
        return result;
    }

    if (this->IsExtraModel()) {
        return this->m_attachParent->GetCurrentBoundingSphere();
    }

    const ModelData& data = this->m_shared->Model();
    const uint16_t sequence = this->m_bones->sequence.m_sequenceIndex;

    if (!data.emitters.empty() || sequence >= data.skeleton->sequences.size()) {
        C44Matrix matrix = this->m_attachParent ? this->m_matrixF4 * this->m_scene->m_viewInv : this->m_worldTransform;
        const CAaBox& extent = data.bounds;
        C3Vector center((extent.b.x + extent.t.x) * 0.5f, (extent.t.y + extent.b.y) * 0.5f, 0.5f * (extent.t.z + extent.b.z));
        float radius = CMath::sqrt_(matrix.a2 * matrix.a2 + matrix.a1 * matrix.a1 + matrix.a0 * matrix.a0) * data.radius;
        result.c = center * matrix;
        result.r = radius;
        return result;
    }

    const CAaBox& bounds = data.SequenceBounds(sequence);
    const float radius = data.skeleton->sequences[sequence].radius;
    CAaSphere spheres[2];
    spheres[0].r = 0.0f;
    spheres[1].r = 0.0f;

    C44Matrix matrix = this->m_attachParent ? this->m_matrixF4 * this->m_scene->m_viewInv : this->m_worldTransform;

    if (fnotequal(radius, 0.0f)) {
        C3Vector center((bounds.t.x + bounds.b.x) * 0.5f, (bounds.t.y + bounds.b.y) * 0.5f, 0.5f * (bounds.t.z + bounds.b.z));
        spheres[0].c = center * matrix;
    }

    spheres[0].r = CMath::sqrt_(matrix.a1 * matrix.a1 + matrix.a2 * matrix.a2 + matrix.a0 * matrix.a0) * radius;

    if (!this->m_ribbonEmitters) {
        return spheres[0];
    }

    CAaBox box;
    box.b = C3Vector(FLT_MAX, FLT_MAX, FLT_MAX);
    box.t = C3Vector(-FLT_MAX, -FLT_MAX, -FLT_MAX);

    const uint32_t ribbonCount = static_cast<uint32_t>(data.ribbons.size());

    for (uint32_t i = 0; i < ribbonCount; i++) {
        const CAaBox& ribbonBox = this->m_ribbonEmitters[i]->GetWorldBounds();
        C3Vector top;
        top.x = box.t.x > ribbonBox.t.x ? box.t.x : ribbonBox.t.x;
        top.y = box.t.y > ribbonBox.t.y ? box.t.y : ribbonBox.t.y;
        top.z = box.t.z > ribbonBox.t.z ? box.t.z : ribbonBox.t.z;
        C3Vector bottom;
        bottom.x = box.b.x < ribbonBox.b.x ? box.b.x : ribbonBox.b.x;
        bottom.y = box.b.y < ribbonBox.b.y ? box.b.y : ribbonBox.b.y;
        bottom.z = box.b.z < ribbonBox.b.z ? box.b.z : ribbonBox.b.z;
        box.t = top;
        box.b = bottom;
    }

    if (box.t.x < box.b.x && box.b.y > box.t.y && box.t.z < box.b.z) {
        return spheres[0];
    }

    spheres[1].c.x = (box.t.x + box.b.x) * 0.5f;
    spheres[1].c.y = (box.t.y + box.b.y) * 0.5f;
    spheres[1].c.z = (box.t.z + box.b.z) * 0.5f;
    spheres[1].r = 0.5f * CMath::sqrt_((box.t.x - box.b.x) * (box.t.x - box.b.x) + (box.t.z - box.b.z) * (box.t.z - box.b.z) + (box.t.y - box.b.y) * (box.t.y - box.b.y));

    if (fabsf(spheres[0].r) >= 0.00000023841858f) {
        return CAaSphere::BoundingAccurate(spheres, 2);
    }

    return spheres[1];
}

void CM2Model::SetGeometryVisible(uint32_t first, uint32_t last, BOOL visible) {
    if (this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) {
        const std::span<const ModelSection> sections = this->m_shared->GetSkin()->sections;
        BOOL changed = 0;

        for (uint32_t i = 0; i < sections.size(); i++) {
            uint32_t id = sections[i].id;

            if (first <= id && id <= last) {
                uint32_t* section = &this->m_skinSections[i];

                if ((*section == 0) != (visible == 0)) {
                    *section = visible;
                    changed = 1;
                }
            }
        }

        if (changed) {
            this->UnoptimizeVisibleGeometry();
        }
    } else {
        CM2ModelCall* call = new (__FILE__, __LINE__) CM2ModelCall();

        if (call) {
            call->m_type = EModelModQ::MODEL_SET_GEOMETRY_VISIBLE;
            call->m_next = nullptr;
            call->m_time = this->m_scene->m_time;
            call->m_args[0] = first;
            call->m_args[1] = last;
            call->m_args[2] = visible;
            *this->m_modelCallTail = call;
            this->m_modelCallTail = &call->m_next;
        }
    }
}

void CM2Model::ReplaceMissingGeometry(uint32_t missing, uint32_t instead) {
    if (this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) {
        const ModelSkin& skin = *this->m_shared->GetSkin();
        const bool isStock = std::ranges::any_of(skin.batches, [](const ModelBatch& batch) { return (batch.flags & ModelBatch::F_STOCK_EFFECT) != 0; });

        if (!isStock && std::ranges::none_of(skin.sections, [missing](const ModelSection& section) { return section.id == missing; })) {
            this->SetGeometryVisible(instead, instead, 1);
        }

        return;
    }

    CM2ModelCall* const call = new (__FILE__, __LINE__) CM2ModelCall();

    if (call) {
        call->m_type = EModelModQ::MODEL_REPLACE_MISSING_GEOMETRY;
        call->m_next = nullptr;
        call->m_time = this->m_scene->m_time;
        call->m_args[0] = missing;
        call->m_args[1] = instead;
        *this->m_modelCallTail = call;
        this->m_modelCallTail = &call->m_next;
    }
}

void CM2Model::SetGeosetVisibilityRange(uint32_t first, uint32_t last, BOOL visible) {
    if (this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) {
        const std::span<const ModelSection> sections = this->m_shared->GetSkin()->sections;
        BOOL changed = 0;

        for (uint32_t i = 0; i < sections.size(); i++) {
            if (first <= i && i <= last) {
                uint32_t* section = &this->m_skinSections[i];

                if ((*section == 0) != (visible == 0)) {
                    *section = visible;
                    changed = 1;
                }
            }
        }

        if (changed) {
            this->UnoptimizeVisibleGeometry();
        }
    } else {
        CM2ModelCall* call = new (__FILE__, __LINE__) CM2ModelCall();

        if (call) {
            call->m_type = EModelModQ::MODEL_SET_GEOSET_VISIBILITY_RANGE;
            call->m_next = nullptr;
            call->m_time = this->m_scene->m_time;
            call->m_args[0] = first;
            call->m_args[1] = last;
            call->m_args[2] = visible;
            *this->m_modelCallTail = call;
            this->m_modelCallTail = &call->m_next;
        }
    }
}

void CM2Model::OptimizeVisibleGeometry() {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        CM2ModelCall* call = new (__FILE__, __LINE__) CM2ModelCall();

        if (call) {
            call->m_type = EModelModQ::MODEL_OPTIMIZE_VISIBLE_GEOSETS;
            call->m_next = nullptr;
            call->m_time = this->m_scene->m_time;
            *this->m_modelCallTail = call;
            this->m_modelCallTail = &call->m_next;
        }

        return;
    }

    this->UnoptimizeVisibleGeometry();
    this->m_joinsVisible = true;
    this->m_runtimeFlags &= ~M2_FLAGS::M2_UNKNOWN_10;

    const ModelDraws& draws = this->m_shared->GetDraws();
    const std::span<const ModelSection> sections = this->m_shared->GetSkin()->sections;
    auto joined = std::make_unique<M2ModelOptGeo>();
    /// Where the indices of each section of the file were first put among those of the model.
    std::vector<uint32_t> firstIndices(sections.size(), ModelDraws::NONE);
    uint32_t last = ModelDraws::NONE;
    uint32_t shown = 0;
    uint32_t indexCount = 0;

    for (uint32_t place = 0; place < draws.numbers.size(); place++) {
        const ModelBatch& inFile = this->m_shared->GetSkin()->batches[place];

        if (!this->m_skinSections[inFile.section]) {
            continue;
        }

        const uint32_t part = draws.numbers[place];

        // It is drawn as a part of another, and lies between those it separates all the same.
        if (part == ModelDraws::NONE) {
            last = ModelDraws::NONE;
            continue;
        }

        const ModelDrawnBatch& drawn = draws.drawn.batches[part];
        const ModelSection& section = sections[drawn.batch.section];
        shown++;

        if (last != ModelDraws::NONE && CanBeJoined(draws.drawn, drawn.batch, draws.drawn.batches[last].batch, sections)) {
            ModelSection& whole = joined->m_skinSections.back();
            const uint32_t end = std::max(whole.firstVertex + whole.vertexCount, section.firstVertex + section.vertexCount);
            whole.firstVertex = std::min(whole.firstVertex, section.firstVertex);
            whole.vertexCount = end - whole.firstVertex;
            whole.indexCount += section.indexCount;
            whole.boneCount = std::max(whole.boneCount, section.boneCount);
            whole.boneInfluences = std::max(whole.boneInfluences, section.boneInfluences);
            joined->m_batchRanges.back().m_last = part;
        } else {
            uint32_t& firstIndex = firstIndices[drawn.batch.section];

            if (firstIndex == ModelDraws::NONE) {
                firstIndex = indexCount;
            }

            const uint16_t number = static_cast<uint16_t>(joined->m_skinSections.size());
            joined->m_batches.push_back(drawn);
            joined->m_batches.back().batch.section = number;
            joined->m_skinSections.push_back(section);
            joined->m_skinSections.back().id = number;
            joined->m_skinSections.back().firstIndex = firstIndex;
            joined->m_batchRanges.push_back({ part, part });
            last = part;
        }

        indexCount += section.indexCount;
    }

    if (shown <= joined->m_batches.size()) {
        return;
    }

    joined->m_indexPool = g_theGxDevicePtr->PoolCreate(GxPoolTarget_Index, GxPoolUsage_Static, sizeof(uint16_t) * indexCount, GxPoolHintBit_Unk0, this->m_shared->m_fileNameWithoutPath);
    joined->m_indexBuf = g_theGxDevicePtr->BufCreate(joined->m_indexPool, sizeof(uint16_t), indexCount, 0);
    this->m_optGeo = joined.release();

    if (!this->m_optGeo->m_indexPool || !this->m_optGeo->m_indexBuf) {
        this->UnoptimizeVisibleGeometry();
    }
}

void CM2Model::GetSequenceInfo(uint32_t id, uint32_t variation, M2SequenceInfo& info) {
    M2SequenceFallback fallback;
    fallback.m_id = INVALID_ANIMATION;
    fallback.m_mode = M2SequenceFallback::MODE_NORMAL;

    if (this->EnsureInitialized()) {
        this->SequenceFallbackById(&fallback, id);
    }

    info.m_fallbackMode = fallback.m_mode;
    info.m_animId = fallback.m_id;

    const uint16_t index = this->FindSequenceIndex(fallback.m_id, variation);

    if (index == 0xFFFF) {
        info.m_moveSpeed = 0.0f;
        info.m_flags = 0;
        info.m_duration = 0;
        info.m_bounds.b = C3Vector(0.0f, 0.0f, 0.0f);
        info.m_bounds.t = C3Vector(0.0f, 0.0f, 0.0f);
        info.m_center = C3Vector(0.0f, 0.0f, 0.0f);
        info.m_radius = 0.0f;
        return;
    }

    const ModelSequence* const sequence = &this->m_shared->Model().skeleton->sequences[index];
    info.m_flags = sequence->flags;
    info.m_duration = sequence->duration;
    float moveSpeed = sequence->moveSpeed;
    info.m_moveSpeed = moveSpeed;

    if (this->m_runtimeFlags & M2_FLAGS::M2_WORLD_TRANSFORM_VALID) {
        if (this->m_attachParent) {
            const C44Matrix& m = this->m_matrixF4;
            const C44Matrix& v = this->m_scene->m_viewInv;
            float z = v.a2 * m.a0 + (v.b2 * m.a1 + v.d2 * m.a3 + v.c2 * m.a2);
            float y = v.c1 * m.a2 + m.a3 * v.d1 + m.a1 * v.b1 + v.a1 * m.a0;
            float x = v.c0 * m.a2 + v.d0 * m.a3 + m.a1 * v.b0 + v.a0 * m.a0;
            info.m_moveSpeed = CMath::sqrt_(x * x + y * y + z * z) * moveSpeed;
        } else {
            const C44Matrix& m = this->m_worldTransform;
            info.m_moveSpeed = moveSpeed * CMath::sqrt_(m.a2 * m.a2 + m.a1 * m.a1 + m.a0 * m.a0);
        }
    }

    const CAaBox& bounds = this->m_shared->Model().SequenceBounds(index);
    info.m_bounds = bounds;
    info.m_center.x = (bounds.b.x + bounds.t.x) * 0.5f;
    info.m_center.y = (bounds.t.y + bounds.b.y) * 0.5f;
    info.m_center.z = 0.5f * (bounds.t.z + bounds.b.z);
    info.m_radius = sequence->radius;
}

uint32_t CM2Model::GetNumBatches() {
    if (!this->EnsureInitialized()) {
        return 0;
    }

    uint32_t batches = this->GetNumGeometryBatches();
    const ModelDraws& draws = this->m_shared->GetDraws();

    for (uint32_t i = 0; i < draws.ribbons.size(); i++) {
        M2ModelRibbon* ribbon = &this->m_ribbons[i];

        if (ribbon->m_visibilityTrack.m_currentValue) {
            float alpha = this->m_effectiveAlpha;

            if (!draws.ribbons[i].alpha.sequences.empty()) {
                alpha *= ribbon->m_alphaTrack.m_currentValue;
            }

            if (alpha >= 0.0001f) {
                batches += this->m_ribbonEmitters[i]->GetNumBatches();
            }
        }

    }

    for (uint32_t i = 0; i < draws.emitters.size(); i++) {
        if (this->m_particles[i].m_active && this->m_effectiveAlpha >= 0.0001f) {
            batches += this->m_particleEmitters[i]->GetNumBatches();
        }
    }

    return batches;
}

void CM2Model::SetWorldTransform(const C3Vector& position, float rotation, float scale, const C3Vector& up, uint32_t modelFlags) {
    C44Matrix& transform = this->m_worldTransform;
    transform.Identity();
    transform.RotateAroundZ(rotation);
    transform.d0 = position.x;
    transform.d1 = position.y;
    transform.d2 = position.z;

    C44Matrix original = transform;

    if (modelFlags == CM2Model::USE_MODEL_ALIGNMENT) {
        modelFlags = this->m_shared->Model().flags;
    }

    C3Vector& rowA = *reinterpret_cast<C3Vector*>(&transform.a0);
    C3Vector& rowB = *reinterpret_cast<C3Vector*>(&transform.b0);
    C3Vector& rowC = *reinterpret_cast<C3Vector*>(&transform.c0);

    switch (modelFlags & ModelData::F_TILT_MASK) {
        case ModelData::F_TILT_X: {
            float x = rowA.x;
            rowB.x = -rowA.y;
            rowB.y = x;
            rowB.z = 0.0f;
            rowB.NormalizeSafe();
            float ax = rowB.y * up.z - up.y * rowB.z;
            float ay = up.x * rowB.z - rowB.x * up.z;
            rowA.x = ax;
            rowA.y = ay;
            rowA.z = up.y * rowB.x - up.x * rowB.y;
            rowA.NormalizeSafe();
            float cx = rowA.y * rowB.z - rowB.y * rowA.z;
            float cy = rowB.x * rowA.z - rowB.z * rowA.x;
            rowC.x = cx;
            rowC.y = cy;
            rowC.z = rowB.y * rowA.x - rowA.y * rowB.x;
            break;
        }

        case ModelData::F_TILT_MASK: {
            ComputeWorldTransformBasis(&transform, up);
            break;
        }
    }

    if (this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) {
        M2BoneSequenceInfo state;
        this->GetBoneSequenceInfo(M2_KEY_BONE_NONE, state);

        if (state.m_sequenceId != INVALID_ANIMATION) {
            M2SequenceInfo info;
            info.m_bounds.b = C3Vector(0.0f, 0.0f, 0.0f);
            info.m_bounds.t = C3Vector(0.0f, 0.0f, 0.0f);
            info.m_center = C3Vector(0.0f, 0.0f, 0.0f);
            info.m_radius = 0.0f;
            this->GetSequenceInfo(state.m_sequenceId, state.m_variationIndex, info);

            float blend = 0.0f;
            uint32_t alignmentFlags = info.m_flags & ModelSequence::F_UP_MASK;
            BOOL apply = FALSE;

            if (alignmentFlags == ModelSequence::F_BLEND_TO_UP || alignmentFlags == ModelSequence::F_BLEND_FROM_UP) {
                float speed = state.m_speed;

                if (speed == 0.0f) {
                    blend = 1.0f;
                } else if (speed > 0.0f) {
                    int32_t halfDuration = (state.m_endTime - state.m_startTime) >> 1;
                    float t = FloatToInt64(state.m_time / speed) / static_cast<float>(halfDuration);

                    if (t >= 0.0f && t >= 1.0f) {
                        t = 1.0f;
                    } else if (t < 0.0f) {
                        t = 0.0f;
                    }

                    blend = t;
                }

                if (info.m_flags & ModelSequence::F_BLEND_FROM_UP) {
                    blend = 1.0f - blend;
                }

                apply = blend > 0.0f;
            } else if (alignmentFlags == ModelSequence::F_ALIGN_TO_UP) {
                blend = 1.0f;
                apply = TRUE;
            }

            if (apply) {
                ComputeWorldTransformBasis(&original, up);
                transform = original * blend + transform * (1.0f - blend);
            }
        }
    }

    transform.Scale(scale);
    this->m_runtimeFlags |= M2_FLAGS::M2_WORLD_TRANSFORM_VALID;
}

BOOL CM2Model::HasDeferredSequence(uint16_t boneIndex, bool primary) {
    TSList<CM2SequenceLoad>& loads = this->m_shared->Whole().m_sequenceLoads;

    for (CM2SequenceLoad* load = loads.Head(); !loads.IsEnd(load); load = loads.RawNext(load)) {
        for (CM2SequencePlayBack* playback = load->m_playbacks.Head(); !load->m_playbacks.IsEnd(playback); playback = load->m_playbacks.RawNext(playback)) {
            if (playback->m_model == this && playback->m_boneIndex == boneIndex && ((playback->m_flags & CM2SequencePlayBack::FLAGS::PRIMARY) != 0) == primary) {
                return 1;
            }
        }
    }

    return 0;
}

int32_t __stdcall CM2Model::SequenceCallback(M2SequenceCallback callback, CM2Model* model, uint32_t boneId, uint32_t sequenceId, int32_t interrupted, uint32_t time, uint32_t sequenceIndex, uint32_t startTime, uint64_t param) {
    if (CM2Model::s_callbacks.Count() >= 0x10000) {
        STORM_ASSERT(0);
        return 0;
    }

    M2ModelCallback* entry = CM2Model::s_callbacks.New();

    if (!entry) {
        return 0;
    }

    STORM_ASSERT(sequenceId != static_cast<uint32_t>(0xffffffff));

    entry->m_callback = reinterpret_cast<void*>(callback);
    entry->m_model = model;
    entry->m_boneId = boneId;
    entry->m_id = sequenceId;
    entry->m_value = interrupted;
    entry->m_time = time;
    entry->m_args[0] = sequenceIndex;
    entry->m_args[1] = startTime;
    entry->m_type = M2ModelCallback::SEQUENCE;
    entry->m_param = param;
    return 1;
}

uint32_t CM2Model::ProcessSequenceCallback(uint32_t boneIndex, uint32_t frame, uint32_t time, uint32_t lastFrame) {
    const ModelBones& bones = this->m_shared->Model().skeleton->bones;
    M2ModelBone* bone = &this->m_bones[boneIndex];

    if (!boneIndex || bones.keyBone[boneIndex] != -1) {
        if (frame - time != lastFrame) {
            CM2Model::s_callbacks.SetCount(0);
            lastFrame = frame - time;
        }

        const bool isRoot = boneIndex >= bones.Count() || bones.parent[boneIndex] == ModelBones::NO_PARENT;
        const uint32_t boneId = isRoot ? M2_KEY_BONE_NONE : static_cast<uint32_t>(bones.keyBone[boneIndex]);
        CM2Model::SequenceCallback(this->m_sequenceCallback, this, boneId, bone->sequenceId, 0, time, bone->sequence.m_sequenceIndex, bone->sequence.m_startTime, this->m_sequenceCallbackParam);
    }

    return lastFrame;
}

void CM2Model::GetCollisionFacets(const CAaBox& box, const C44Matrix& transform, TSGrowableArray<CFacet>& facets) {
    if (!this->EnsureInitialized()) {
        return;
    }

    const ModelData& data = this->m_shared->Model();
    const std::span<const C3Vector> sourcePositions = data.collisionPositions;
    const uint32_t positionCount = static_cast<uint32_t>(sourcePositions.size());
    // Kept for their memory; several threads ask at the same time.
    static thread_local std::vector<C3Vector> t_positions;
    static thread_local std::vector<uint32_t> t_codes;

    if (t_positions.size() < positionCount) {
        t_positions.resize(positionCount);
        t_codes.resize(positionCount);
    }

    C3Vector* const positions = t_positions.data();
    uint32_t* const codes = t_codes.data();

    for (uint32_t i = 0; i < positionCount; i++) {
        C3Vector* position = &positions[i];
        *position = sourcePositions[i] * transform;
        uint32_t* code = &codes[i];
        *code = 0;

        if (box.b.x <= position->x) {
            if (box.t.x < position->x) {
                *code = 2;
            }
        } else {
            *code = 1;
        }

        if (box.b.y <= position->y) {
            if (box.t.y < position->y) {
                *code |= 8;
            }
        } else {
            *code |= 4;
        }

        if (box.b.z <= position->z) {
            if (box.t.z < position->z) {
                *code |= 0x20;
            }
        } else {
            *code |= 0x10;
        }
    }

    C33Matrix rotation(transform);
    float length = rotation.a1 * rotation.a1 + rotation.a2 * rotation.a2 + rotation.a0 * rotation.a0;

    if (length > 0.00000023841858f) {
        float scale = CMath::sqrtinv_(length);
        rotation.a0 = rotation.a0 * scale;
        rotation.a1 = rotation.a1 * scale;
        rotation.a2 = rotation.a2 * scale;
    }

    length = rotation.b2 * rotation.b2 + rotation.b1 * rotation.b1 + rotation.b0 * rotation.b0;

    if (length > 0.00000023841858f) {
        float scale = CMath::sqrtinv_(length);
        rotation.b0 = rotation.b0 * scale;
        rotation.b1 = rotation.b1 * scale;
        rotation.b2 = rotation.b2 * scale;
    }

    length = rotation.c2 * rotation.c2 + rotation.c1 * rotation.c1 + rotation.c0 * rotation.c0;

    if (0.00000023841858f < length) {
        float scale = CMath::sqrtinv_(length);
        rotation.c0 = rotation.c0 * scale;
        rotation.c1 = rotation.c1 * scale;
        rotation.c2 = rotation.c2 * scale;
    }

    uint32_t count = facets.Count();

    for (uint32_t i = 0; i < data.collisionNormals.size(); i++) {
        const uint16_t* const indices = &data.collisionIndices[i * 3];

        if (!(codes[indices[1]] & codes[indices[2]] & codes[indices[0]])) {
            count++;
        }
    }

    facets.Reserve(count, 0);

    for (uint32_t i = 0; i < data.collisionNormals.size(); i++) {
        const uint16_t* const indices = &data.collisionIndices[i * 3];

        if (codes[indices[1]] & codes[indices[2]] & codes[indices[0]]) {
            continue;
        }

        CFacet* facet = facets.New();
        facet->vertices[0] = positions[indices[0]];
        facet->vertices[1] = positions[indices[1]];
        facet->vertices[2] = positions[indices[2]];

#if defined(TOUNDRA_ASSERTIONS)
        // Assertion builds only (12213 M2Model.cpp:5153-5155).
        for (uint32_t v = 0; v < 3; v++) {
            const C3Vector& vertex = facet->vertices[v];

            if (!CMath::finite_(vertex.x) || !CMath::finite_(vertex.y) || !CMath::finite_(vertex.z)) {
                SErrPrepareAppFatal(__FILE__, __LINE__);
                SErrDisplayAppFatal("GetCollisionFacets: bad vertex (%f,%f,%f)", vertex.x, vertex.y, vertex.z);
            }
        }
#endif

        const C3Vector& normal = data.collisionNormals[i];
        facet->plane.n.x = normal.y * rotation.b0 + normal.z * rotation.c0 + normal.x * rotation.a0;
        facet->plane.n.y = normal.z * rotation.c1 + normal.x * rotation.a1 + normal.y * rotation.b1;
        facet->plane.n.z = normal.x * rotation.a2 + normal.y * rotation.b2 + normal.z * rotation.c2;

#if defined(TOUNDRA_ASSERTIONS)
        // Assertion builds only: 12213 checks the rotated normal with the vertex message (M2Model.cpp:5158).
        if (!CMath::finite_(facet->plane.n.x) || !CMath::finite_(facet->plane.n.y) || !CMath::finite_(facet->plane.n.z)) {
            SErrPrepareAppFatal(__FILE__, __LINE__);
            SErrDisplayAppFatal("GetCollisionFacets: bad vertex (%f,%f,%f)", facet->plane.n.x, facet->plane.n.y, facet->plane.n.z);
        }
#endif

        facet->plane.d = -(facet->vertices[0].z * facet->plane.n.z + facet->vertices[0].y * facet->plane.n.y + facet->vertices[0].x * facet->plane.n.x);

#if defined(TOUNDRA_ASSERTIONS)
        // Assertion builds only (12213 M2Model.cpp:5163).
        if (!CMath::finite_(facet->plane.d)) {
            SErrPrepareAppFatal(__FILE__, __LINE__);
            SErrDisplayAppFatal("GetCollisionFacets: bad plane eq (%f,%f,%f,%f)", facet->plane.n.x, facet->plane.n.y, facet->plane.n.z, facet->plane.d);
        }
#endif
    }
}

C3Vector CM2Model::GetWorldPosition() {
    this->Animate();
    return *reinterpret_cast<const C3Vector*>(&this->m_matrixF4.d0) * this->m_scene->m_viewInv;
}

void CM2Model::ForceAnimate() {
    if (this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) {
        this->m_frameStamp = this->m_scene->m_frameStamp - 1;
        this->Animate();
    }
}

uint32_t CM2Model::ProcessEventCallbacks(uint32_t boneIndex, uint32_t sequenceIndex, uint32_t timeOffset, uint32_t period, uint32_t startTime, uint32_t endTime, uint32_t callbackTime) {
    if (!this->m_eventCallback) {
        return endTime;
    }

    const ModelData& data = this->m_shared->Model();
    const ModelBones& bones = data.skeleton->bones;
    M2ModelBone* bone = &this->m_bones[boneIndex];

    if (data.skeleton->sequences[sequenceIndex].flags & ModelSequence::F_NOT_LOOPING) {
        period = 0;
    }

    for (const ModelEvent& event : data.events) {
        const std::span<const uint32_t> times = TimesOf(*this->m_shared, event, sequenceIndex);

        if (times.empty()) {
            continue;
        }

        if (boneIndex) {
            uint16_t parentIndex = bones.parent[event.bone];

            if (parentIndex != 0xFFFF && parentIndex != boneIndex) {
                while (parentIndex != 0xFFFF) {
                    parentIndex = bones.parent[parentIndex];

                    if (parentIndex == boneIndex) {
                        break;
                    }
                }

                if (parentIndex == 0xFFFF) {
                    continue;
                }
            }
        }

        uint32_t offset = timeOffset;

        do {
            for (const uint32_t moment : times) {
                int32_t key = moment - bone->sequence.m_startOffset;
                uint32_t time = offset + bone->sequence.m_startTime + static_cast<int32_t>(key * bone->sequence.m_invSpeed);

                if (static_cast<int32_t>(time - startTime) > 0 && static_cast<int32_t>(time - endTime) <= 0) {
                    if (time != endTime) {
                        CM2Model::s_callbacks.SetCount(0);
                        endTime = time;
                    }

                    this->Animate();

                    C3Vector position = event.position * this->m_boneMatrices[event.bone] * this->m_scene->m_viewInv;

                    if (CM2Model::s_callbacks.Count() < 0x10000) {
                        M2ModelCallback* entry = CM2Model::s_callbacks.New();

                        if (entry) {
                            STORM_ASSERT(event.id != static_cast<uint32_t>(0xffffffff));
                            entry->m_boneId = bones.keyBone[event.bone];
                            entry->m_callback = reinterpret_cast<void*>(this->m_eventCallback);
                            entry->m_value = event.data;
                            entry->m_id = event.id;
                            entry->m_type = M2ModelCallback::EVENT;
                            entry->m_model = this;
                            *reinterpret_cast<C3Vector*>(entry->m_args) = position;
                            entry->m_time = callbackTime - time;
                            entry->m_param = this->m_eventCallbackParam;
                        }
                    } else {
                        STORM_ASSERT(0);
                    }
                }
            }

            offset += period;
        } while (period && static_cast<int32_t>(offset + bone->sequence.m_startTime - endTime) <= 0);
    }

    return endTime;
}

C3Vector CM2Model::GetAttachmentPosition(uint32_t id) {
    if (!this->EnsureInitialized()) {
        return this->GetWorldPosition();
    }

    const SkeletonData& skeleton = *this->m_shared->Model().skeleton;
    const uint16_t index = skeleton.FindAttachment(id);
    STORM_ASSERT(index != SkeletonData::NONE);

    if (index == SkeletonData::NONE) {
        return this->GetWorldPosition();
    }

    this->Animate();
    STORM_ASSERT(m_scene);

    return skeleton.attachments[index].position * this->m_boneMatrices[skeleton.attachments[index].bone] * this->m_scene->m_viewInv;
}

C44Matrix CM2Model::GetAttachmentWorldTransform(uint32_t id) {
    if (!this->EnsureInitialized()) {
        return this->GetAnimatedWorldTransform();
    }

    const SkeletonData& skeleton = *this->m_shared->Model().skeleton;
    const uint16_t index = skeleton.FindAttachment(id);

    this->Animate();

    C44Matrix transform;

    if (index == SkeletonData::NONE) {
        transform = *this->m_boneMatrices;
    } else {
        transform = this->m_boneMatrices[skeleton.attachments[index].bone];
        transform.Translate(skeleton.attachments[index].position);
    }

    transform *= this->m_scene->m_viewInv;
    return transform;
}

float CM2Model::GetAttachmentWorldScale(uint32_t id) {
    if (!this->EnsureInitialized()) {
        return 1.0f;
    }

    const SkeletonData& skeleton = *this->m_shared->Model().skeleton;
    const uint16_t index = skeleton.FindAttachment(id);

    this->Animate();

    const C44Matrix& transform = this->m_boneMatrices[index == SkeletonData::NONE ? 0 : skeleton.attachments[index].bone];

    return CMath::sqrt_(transform.a2 * transform.a2 + transform.a1 * transform.a1 + transform.a0 * transform.a0);
}

const CM2Model* CM2Model::GetSurfaceParent() const {
    const bool isOwn = this->IsOnOtherUnit() || ((this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) && (this->m_shared->Model().flags & ModelData::F_OWN_TINT_ONLY));
    return isOwn ? nullptr : this->m_attachParent;
}

void CM2Model::AttachToParent(CM2Model* parent, uint32_t id, const C3Vector* position, int32_t attachToRoot) {
    STORM_ASSERT(parent);

    if (this->m_attachParent) {
        this->DetachFromParent();
    }

    if (this->m_animatePrev) {
        *this->m_animatePrev = this->m_animateNext;

        if (this->m_animateNext) {
            this->m_animateNext->m_animatePrev = this->m_animatePrev;
        }

        this->m_animatePrev = nullptr;
        this->m_animateNext = nullptr;
    }

    uint32_t index;

    if (parent->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) {
        index = parent->m_shared->Model().skeleton->FindAttachment(id);

        if (index == 0xFFFF && !attachToRoot) {
            return;
        }
    } else {
        index = 0xFFFF;
    }

    this->m_attachmentIndex = index;
    this->m_attachmentId = id;
    this->m_attachParent = parent;
    this->m_onOtherUnit = false;
    this->m_runtimeFlags = ((this->m_runtimeFlags & ~M2_FLAGS::M2_ATTACHED_TO_ROOT) | ((attachToRoot != 0) << M2_BITS::M2_BIT_ATTACHED_TO_ROOT)) | M2_FLAGS::M2_ATTACHED_DRAW_AND_PARTICLES_MASK;

    this->m_attachPrev = &parent->m_attachList;
    this->m_attachNext = parent->m_attachList;

    if (parent->m_attachList) {
        parent->m_attachList->m_attachPrev = &this->m_attachNext;
    }

    parent->m_attachList = this;

    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) || !(this->m_runtimeFlags & M2_FLAGS::M2_ATTACHMENTS_LOADED)) {
        for (CM2Model* model = parent; model; model = model->m_attachParent) {
            model->m_runtimeFlags &= ~M2_FLAGS::M2_ATTACHMENTS_LOADED;
        }
    }

    if (!(this->m_runtimeFlags & M2_FLAGS::M2_DRAWABLE)) {
        for (CM2Model* model = parent; model; model = model->m_attachParent) {
            model->m_runtimeFlags &= ~M2_FLAGS::M2_ATTACHMENTS_DRAWABLE;
        }
    }

    if (position && (this->m_attachParent->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) && this->m_attachmentIndex != 0xFFFF) {
        C44Matrix transform = parent->GetAttachmentWorldTransform(id);
        float scale = CMath::sqrt_(transform.a1 * transform.a1 + transform.a2 * transform.a2 + transform.a0 * transform.a0);
        transform = transform.AffineInverse(scale);

        if (!(this->m_runtimeFlags & M2_FLAGS::M2_WORLD_TRANSFORM_VALID)) {
            this->m_worldTransform.Identity();
        }

        C3Vector local = *position * transform;
        this->m_worldTransform.d0 = local.x;
        this->m_worldTransform.d1 = local.y;
        this->m_runtimeFlags |= M2_FLAGS::M2_WORLD_TRANSFORM_VALID;
        this->m_worldTransform.d2 = local.z;
    }

    this->m_refCount++;
}

C3Vector CM2Model::GetEventPosition(uint32_t id) {
    if (!this->EnsureInitialized()) {
        return C3Vector(0.0f, 0.0f, 0.0f);
    }

    const ModelEvent* const event = this->m_shared->Model().FindEvent(id);

    if (!event) {
        return C3Vector(0.0f, 0.0f, 0.0f);
    }

    this->Animate();
    return event->position * this->m_boneMatrices[event->bone] * this->m_scene->m_viewInv;
}

C44Matrix CM2Model::GetEventWorldTransform(uint32_t id) {
    if (!this->EnsureInitialized()) {
        return C44Matrix();
    }

    const ModelEvent* const event = this->m_shared->Model().FindEvent(id);

    if (!event) {
        return C44Matrix();
    }

    this->Animate();

    C44Matrix transform = this->m_boneMatrices[event->bone];
    transform.Translate(event->position);
    transform *= this->m_scene->m_viewInv;
    return transform;
}

void CM2Model::SetBoneSequenceDeferred(uint16_t sequenceIndex, uint16_t boneIndex, uint32_t time, float speed, M2SequenceFallback fallback, int32_t blend, int32_t primary, int32_t pickRandom) {
    CM2SequencePlayBack* playback;
    const ModelKeysState state = this->m_shared->GetKeysState(sequenceIndex);

    if (state == ModelKeysState::Refused) {
        return;
    }

    if (state == ModelKeysState::Loading) {
        uint16_t index = sequenceIndex;

        while (true) {
            TSList<CM2SequenceLoad>& loads = this->m_shared->Whole().m_sequenceLoads;

            for (CM2SequenceLoad* load = loads.Head(); !loads.IsEnd(load); load = loads.RawNext(load)) {
                if (load->m_sequenceIndex != index) {
                    continue;
                }

                for (playback = load->m_playbacks.Head(); !load->m_playbacks.IsEnd(playback); playback = load->m_playbacks.RawNext(playback)) {
                    if (playback->m_model == this) {
                        goto found;
                    }
                }

                playback = load->m_playbacks.NewNode(TSLIST_LINK_BEFORE, 0, 0);
                playback->m_model = this;
                goto found;
            }

            index = this->m_shared->Model().skeleton->sequences[index].aliasNext;

            if (index == sequenceIndex) {
                return;
            }
        }
    } else {
        CM2SequenceLoad* load = this->m_shared->LoadLowPrioritySequence(sequenceIndex);

        if (!load) {
            return;
        }

        playback = load->m_playbacks.NewNode(TSLIST_LINK_BEFORE, 0, 0);
        playback->m_model = this;
    }

found:
    playback->m_speed = speed;
    playback->m_boneIndex = boneIndex;
    playback->m_time = time;
    playback->m_fallback = fallback;
    playback->m_flags = CM2SequencePlayBack::FLAGS::NONE;

    if (blend) {
        playback->m_flags = CM2SequencePlayBack::FLAGS::BLEND;
    }

    if (primary) {
        playback->m_flags |= CM2SequencePlayBack::FLAGS::PRIMARY;
    }

    if (pickRandom) {
        playback->m_flags |= CM2SequencePlayBack::FLAGS::PICK_RANDOM_VARIATION;
    }
}

void CM2Model::CancelAllDeferredSequences() {
    TSList<CM2SequenceLoad>& loads = this->m_shared->Whole().m_sequenceLoads;

    if (!(this->m_shared->Whole().m_flags & CM2Shared::SHARED_FLAGS::FLAG_SEQUENCE_CALLBACK)) {
        for (CM2SequenceLoad* load = loads.Head(); !loads.IsEnd(load); load = loads.RawNext(load)) {
            CM2SequencePlayBack* playback = load->m_playbacks.Head();

            while (!load->m_playbacks.IsEnd(playback)) {
                if (playback->m_model == this) {
                    playback = load->m_playbacks.DeleteNode(playback);
                } else {
                    playback = load->m_playbacks.RawNext(playback);
                }
            }
        }
    } else {
        for (CM2SequenceLoad* load = loads.Head(); !loads.IsEnd(load); load = loads.RawNext(load)) {
            for (CM2SequencePlayBack* playback = load->m_playbacks.Head(); !load->m_playbacks.IsEnd(playback); playback = load->m_playbacks.RawNext(playback)) {
                if (playback->m_model == this) {
                    playback->m_flags |= CM2SequencePlayBack::FLAGS::CANCELED;
                }
            }
        }
    }
}

void CM2Model::CancelDeferredSequences(uint16_t boneIndex, bool primary) {
    TSList<CM2SequenceLoad>& loads = this->m_shared->Whole().m_sequenceLoads;

    if (!(this->m_shared->Whole().m_flags & CM2Shared::SHARED_FLAGS::FLAG_SEQUENCE_CALLBACK)) {
        for (CM2SequenceLoad* load = loads.Head(); !loads.IsEnd(load); load = loads.RawNext(load)) {
            CM2SequencePlayBack* playback = load->m_playbacks.Head();

            while (!load->m_playbacks.IsEnd(playback)) {
                if (playback->m_model == this && playback->m_boneIndex == boneIndex && ((playback->m_flags & CM2SequencePlayBack::FLAGS::PRIMARY) != 0) == primary) {
                    playback = load->m_playbacks.DeleteNode(playback);
                } else {
                    playback = load->m_playbacks.RawNext(playback);
                }
            }
        }
    } else {
        for (CM2SequenceLoad* load = loads.Head(); !loads.IsEnd(load); load = loads.RawNext(load)) {
            for (CM2SequencePlayBack* playback = load->m_playbacks.Head(); !load->m_playbacks.IsEnd(playback); playback = load->m_playbacks.RawNext(playback)) {
                if (playback->m_model == this && playback->m_boneIndex == boneIndex && ((playback->m_flags & CM2SequencePlayBack::FLAGS::PRIMARY) != 0) == primary) {
                    playback->m_flags |= CM2SequencePlayBack::FLAGS::CANCELED;
                }
            }
        }
    }
}

void CM2Model::CallSequenceCallback(M2ModelCallback* entry) {
    const std::span<const ModelSequence> sequences = this->m_shared->Model().skeleton->sequences;
    const uint32_t boneId = entry->m_boneId;
    const uint16_t boneIndex = this->FindBone(boneId);

    if (boneIndex >= this->GetBoneCount()) {
        return;
    }

    M2ModelBone* bone = &this->m_bones[boneIndex];
    uint16_t sequenceIdx = bone->sequence.m_sequenceIndex;
    uint32_t startTime = bone->sequence.m_startTime;

    if (entry->m_args[1] != startTime || entry->m_args[0] != sequenceIdx) {
        return;
    }

    STORM_ASSERT(sequenceIdx != static_cast<uint16_t>(0xffff));

    if (sequenceIdx == 0xFFFF) {
        return;
    }

    const ModelSequence* const sequence = &sequences[sequenceIdx];

    if (sequence->flags & ModelSequence::F_NOT_LOOPING) {
        bone->sequence.m_finished = 1;
    }

    M2SequenceCallback callback = reinterpret_cast<M2SequenceCallback>(entry->m_callback);

    if (callback) {
        callback(entry->m_model, entry->m_boneId, entry->m_id, entry->m_value, entry->m_time, entry->m_param);

        if (startTime != bone->sequence.m_startTime || sequenceIdx != bone->sequence.m_sequenceIndex) {
            return;
        }
    }

    if ((sequence->flags & ModelSequence::F_NOT_LOOPING) || !bone->sequence.m_pickRandomVariation || (!sequence->variation && sequence->variationNext == 0xFFFF)) {
        return;
    }

    float speed = bone->sequence.m_speed;
    M2SequenceFallback fallback;
    this->SequenceFallbackById(&fallback, entry->m_id);
    uint16_t sequenceIndex = this->FindSequenceIndex(fallback.m_id, 0);
    uint32_t variation;
    this->PickRandomSequenceVariation(&variation, &sequenceIndex);

    STORM_ASSERT(sequenceIndex != static_cast<uint16_t>(0xffff));

    uint32_t time;

    if (fequal(speed, 1.0f)) {
        time = entry->m_time;
    } else {
        time = static_cast<uint32_t>(entry->m_time * bone->sequence.m_invSpeed);
    }

    if (this->m_shared->GetKeysState(sequenceIndex) == ModelKeysState::Here) {
        float currentSpeed = bone->sequence.m_speed;
        bone->sequenceId = entry->m_id;
        bone->variationIndex = variation;
        this->SetPrimaryBoneSequence(sequenceIndex, boneIndex, fallback, time, currentSpeed, 1);
    } else if (!this->HasDeferredSequence(boneIndex, true)) {
        this->SetBoneSequenceDeferred(sequenceIndex, boneIndex, time, bone->sequence.m_speed, fallback, 1, 1, 1);
    }
}

void CM2Model::CallCallbacks() {
    uint32_t count = CM2Model::s_callbacks.Count();

    for (uint32_t i = 0; i < count; i++) {
        M2ModelCallback* entry = &CM2Model::s_callbacks.m_data[i];

        if (entry->m_type == M2ModelCallback::SEQUENCE) {
            this->CallSequenceCallback(entry);
        } else if (entry->m_type == M2ModelCallback::EVENT) {
            M2EventCallback callback = reinterpret_cast<M2EventCallback>(entry->m_callback);
            callback(entry->m_model, entry->m_boneId, entry->m_id, entry->m_value, reinterpret_cast<const C3Vector*>(entry->m_args), entry->m_time, entry->m_param);
        }
    }

    CM2Model::s_callbacks.SetCount(0);
}

int32_t CM2Model::ProcessCallbacks() {
    if (this->m_lastAnimTime || !(this->m_runtimeFlags & M2_FLAGS::M2_UNKNOWN_400000)) {
        return 1;
    }

    CM2Scene* scene = this->m_scene;
    uint32_t now = scene->m_time;
    uint32_t start = now - scene->m_timeDelta;
    const std::span<const ModelSequence> sequences = this->m_shared->Model().skeleton->sequences;

    if (!scene->m_timeDelta) {
        return 1;
    }

    uint32_t current;

    do {
        STORM_ASSERT(s_callbacks.Count() == 0);

        uint16_t boneIndex = this->m_animListHead;
        current = now;

        while (boneIndex != 0xFFFF) {
            M2ModelBone* bone = &this->m_bones[boneIndex];

            if (!bone->sequence.m_finished) {
                float speed = fabsf(bone->sequence.m_invSpeed);
                uint16_t sequenceIndex = bone->sequence.m_sequenceIndex;
                STORM_ASSERT(static_cast<uint16_t>(0xffff) != sequenceIndex);
                const ModelSequence* const sequence = &sequences[sequenceIndex];
                uint32_t duration;

                if (fabsf(speed - 1.0f) >= 0.00000023841858f) {
                    duration = static_cast<uint32_t>(speed * sequence->duration);
                } else {
                    duration = sequence->duration;
                }

                if (duration) {
                    uint32_t loopStart;
                    uint32_t loopEnd;
                    int32_t finished;

                    if (sequence->flags & ModelSequence::F_NOT_LOOPING) {
                        loopEnd = bone->sequence.m_endTime;
                        loopStart = 0;
                        finished = static_cast<int32_t>(loopEnd - current) <= 0;
                    } else {
                        uint32_t from = bone->sequence.m_startTime;

                        if (static_cast<int32_t>(start - from) >= 0) {
                            from = start;
                        }

                        uint32_t loops = (from - bone->sequence.m_startTime) / duration;
                        loopStart = duration * loops;
                        loopEnd = duration * (loops + 1) + bone->sequence.m_startTime - 1;
                        finished = static_cast<int32_t>(loopEnd - start) > 0 && static_cast<int32_t>(loopEnd - current) <= 0;
                    }

                    current = this->ProcessEventCallbacks(boneIndex, sequenceIndex, loopStart, duration, start, current, now);

                    if (finished) {
                        current = this->ProcessSequenceCallback(boneIndex, now, now - loopEnd, current);
                    }
                }
            }

            boneIndex = this->m_bones[boneIndex].activeNext;
        }

        if (!CM2Model::s_callbacks.Count()) {
            break;
        }

        this->CallCallbacks();

        if (this->m_refCount == 1) {
            return 0;
        }

        start = current;
    } while (static_cast<int32_t>(current - now) < 0);

    return 1;
}

void CM2Model::ProcessCallbacksRecursive() {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        return;
    }

    this->m_refCount++;

    if (this->ProcessCallbacks()) {
        for (CM2Model* child = this->m_attachList; child; child = child->m_attachNext) {
            bool hidden;

            if (child->m_attachmentIndex == 0xFFFF) {
                hidden = !(child->m_runtimeFlags & M2_FLAGS::M2_ATTACHED_TO_ROOT);
            } else {
                hidden = this->m_attachments[child->m_attachmentIndex].m_currentValue == 0;
            }

            if (!hidden) {
                child->ProcessCallbacksRecursive();
            }
        }
    }

    STORM_ASSERT((int) m_refCount > 0);
    if (this->m_refCount-- == 1) {
        STORM_ASSERT(g_modelPool);
        g_modelPool->Delete(this);
    }
}

CM2Model::~CM2Model() {
    CM2Model* model30 = this->m_model30;

    STORM_ASSERT(!model30 || (int) model30->m_refCount > 0);

    if (model30 && model30->m_refCount-- == 1) {
        STORM_ASSERT(g_modelPool);
        g_modelPool->Delete(model30);
    }

    this->CancelAllDeferredSequences();

    if (this->m_callbackPrev) {
        *this->m_callbackPrev = this->m_callbackNext;

        if (this->m_callbackNext) {
            this->m_callbackNext->m_callbackPrev = this->m_callbackPrev;
        } else {
            this->m_shared->m_callbackListTail = this->m_callbackPrev;
        }

        this->m_callbackPrev = nullptr;
        this->m_callbackNext = nullptr;
    }

    STORM_ASSERT(m_scene);

    if (this->m_animatePrev) {
        *this->m_animatePrev = this->m_animateNext;
    }

    if (this->m_animateNext) {
        this->m_animateNext->m_animatePrev = this->m_animatePrev;
    }

    if (this->m_drawPrev) {
        *this->m_drawPrev = this->m_drawNext;
    }

    if (this->m_drawNext) {
        this->m_drawNext->m_drawPrev = this->m_drawPrev;
    }

    if (this->m_particlePrev) {
        *this->m_particlePrev = this->m_particleNext;
    }

    if (this->m_particleNext) {
        this->m_particleNext->m_particlePrev = this->m_particlePrev;
    }

    if (this->m_hitTestPrev) {
        *this->m_hitTestPrev = this->m_hitTestNext;
    }

    if (this->m_hitTestNext) {
        this->m_hitTestNext->m_hitTestPrev = this->m_hitTestPrev;
    }

    ModelSight::Forget(*this);
    this->DetachFromScene();

    if (this->m_shared) {
        this->EndLevelFade();
        this->FreeExternalResources();
        this->FreeInternalResources();
        this->m_shared->Release();
        this->m_shared = nullptr;
    }

    while (this->m_attachList) {
        CM2Model* child = this->m_attachList;

        STORM_ASSERT(child->m_attachParent);

        if (child->m_attachPrev) {
            *child->m_attachPrev = child->m_attachNext;
        }

        if (child->m_attachNext) {
            child->m_attachNext->m_attachPrev = child->m_attachPrev;
        }

        child->m_runtimeFlags &= ~M2_FLAGS::M2_ATTACHED_TO_ROOT;
        STORM_ASSERT((int) child->m_refCount > 0);
        bool release = child->m_refCount-- == 1;
        child->m_attachPrev = nullptr;
        child->m_attachNext = nullptr;
        child->m_attachParent = nullptr;
        child->m_attachmentId = MODEL_ATTACHMENT_ID::ATTACH_NONE;
        child->m_frameOfReference = nullptr;

        if (release) {
            STORM_ASSERT(g_modelPool);
            g_modelPool->Delete(child);
        }
    }

    if (this->m_attachPrev) {
        *this->m_attachPrev = this->m_attachNext;
    }

    if (this->m_attachNext) {
        this->m_attachNext->m_attachPrev = this->m_attachPrev;
    }

    while (this->m_modelCallList) {
        CM2ModelCall* call = this->m_modelCallList;
        this->m_modelCallList = call->m_next;

        if (!call->m_type && call->m_args[1]) {
            HandleClose(reinterpret_cast<HOBJECT>(call->m_args[1]));
        }

        delete call;
    }

    this->UnoptimizeVisibleGeometry();
    SIMD::FreeA16(this->m_boneMatrices);
    SIMD::FreeA16(this->m_textureMatrices);
    this->m_attachParent = nullptr;
    this->m_currentLighting = nullptr;
}

void CM2Model::UnsetBoneSequence(uint32_t boneId, int32_t blend, int32_t primary) {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        CM2ModelCall* call = new (__FILE__, __LINE__) CM2ModelCall();

        if (call) {
            call->m_type = EModelModQ::MODEL_UNSET_BONE_SEQUENCE;
            call->m_next = nullptr;
            call->m_time = this->m_scene->m_time;
            call->m_args[0] = boneId;
            call->m_args[1] = blend;
            call->m_args[2] = primary;
            *this->m_modelCallTail = call;
            this->m_modelCallTail = &call->m_next;
        }

        return;
    }

    if (this->m_runtimeFlags & M2_FLAGS::M2_UNKNOWN_800) {
        blend = 0;
    }

    const std::span<const uint16_t> parents = this->m_shared->Model().skeleton->bones.parent;
    const uint16_t boneIndex = this->FindBone(boneId);

    if (boneIndex >= parents.size() || !boneIndex || parents[boneIndex] == ModelBones::NO_PARENT || !this->OnSequenceInterrupted(boneId, boneIndex)) {
        return;
    }

    this->CancelDeferredSequences(boneIndex, primary != 0);
    M2ModelBone* bone = &this->m_bones[boneIndex];

    if (primary) {
        if (bone->animListPrev) {
            *bone->animListPrev = bone->activeNext;
        }

        if (bone->activeNext != 0xFFFF) {
            STORM_ASSERT(bone->activeNext < parents.size());
            this->m_bones[bone->activeNext].animListPrev = bone->animListPrev;
        }

        bone->animListPrev = nullptr;
        bone->activeNext = 0xFFFF;

        if (blend) {
            float weight;

            if (bone->secondarySequence.m_sequenceIndex != 0xFFFF) {
                float t = (bone->blendEndTime - this->m_scene->m_time) * bone->invBlendDuration;

                if (t < 0.0f) {
                    weight = 0.0f;
                } else if (t <= 1.0f) {
                    weight = t * ((3.0f - (t + t)) * t);
                } else {
                    weight = 1.0f;
                }
            }

            if (bone->secondarySequence.m_sequenceIndex == 0xFFFF || weight * bone->blendWeightMax <= 0.5f) {
                bone->secondarySequence = bone->sequence;
                bone->invBlendDuration = 0.0066666668f;
                bone->blendEndTime = this->m_scene->m_time + 150;
                bone->blendWeightMax = 1.0f;
            }
        } else {
            bone->secondarySequence.m_sequenceIndex = 0xFFFF;
        }

        bone->sequence.m_speed = 0.0f;
        bone->sequence.m_sequenceIndex = 0xFFFF;
        bone->sequence.m_invSpeed = 0.0f;
        bone->sequenceId = INVALID_ANIMATION;
        bone->variationIndex = 0;
        bone->sequence.m_startTime = 0;
        bone->sequence.m_endTime = 0;
        bone->sequence.m_startOffset = 0;
    } else {
        bone->secondarySequence.m_sequenceIndex = 0xFFFF;
        bone->secondarySequence.m_speed = 0.0f;
        bone->secondarySequence.m_startTime = 0;
        bone->secondarySequence.m_invSpeed = 0.0f;
        bone->secondarySequence.m_endTime = 0;
        bone->secondarySequence.m_startOffset = 0;
    }
}

void CM2Model::SetBoneSequence(uint32_t boneId, uint32_t sequenceId, uint32_t variation, uint32_t time, float speed, int32_t blend, int32_t primary) {
    if (sequenceId == INVALID_ANIMATION) {
        this->UnsetBoneSequence(boneId, blend, primary);
        return;
    }

    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        CM2ModelCall* call = new (__FILE__, __LINE__) CM2ModelCall();

        if (call) {
            call->m_type = EModelModQ::MODEL_SET_BONE_SEQUENCE;
            call->m_next = nullptr;
            call->m_time = this->m_scene->m_time;
            *reinterpret_cast<float*>(&call->m_args[4]) = speed;
            call->m_args[0] = boneId;
            call->m_args[2] = variation;
            call->m_args[3] = time;
            call->m_args[5] = blend;
            call->m_args[1] = sequenceId;
            call->m_args[6] = primary;
            *this->m_modelCallTail = call;
            this->m_modelCallTail = &call->m_next;
        }

        return;
    }

    if (this->m_runtimeFlags & M2_FLAGS::M2_UNKNOWN_800) {
        blend = 0;
    }

    const uint16_t boneIndex = this->FindBone(boneId);

    if (boneIndex >= this->GetBoneCount()) {
        return;
    }

    M2SequenceFallback fallback;
    this->SequenceFallbackById(&fallback, sequenceId);

#ifdef TOUNDRA_DEBUG_FEATURES
    // Debug feature: the anim debug log (see s_debugSequenceCallback).
    if (CM2Model::s_debugSequenceCallback) {
        CM2Model::s_debugSequenceCallback(this, boneId, sequenceId, fallback.m_id);
    }
#endif

    int32_t pickRandom = variation == M2_RANDOM_VARIATION;
    uint16_t index = this->FindSequenceIndex(fallback.m_id, variation != M2_RANDOM_VARIATION ? variation : 0);

    if (index == 0xFFFF) {
        pickRandom = 1;
        index = this->m_shared->Model().skeleton->FindSequence(fallback.m_id);

        if (index == SkeletonData::NONE) {
            // The skeleton has no sequence at all.
            return;
        }

        this->PickRandomSequenceVariation(&variation, &index);
    } else if (pickRandom) {
        this->PickRandomSequenceVariation(&variation, &index);
    }

    if (this->m_shared->GetKeysState(index) != ModelKeysState::Here) {
        this->SetBoneSequenceDeferred(index, boneIndex, time, speed, fallback, blend, primary, pickRandom);
        return;
    }

    if (!this->OnSequenceInterrupted(boneId, boneIndex)) {
        return;
    }

    this->CancelDeferredSequences(boneIndex, primary != 0);
    M2ModelBone* bone = &this->m_bones[boneIndex];

    if (primary) {
        bone->sequenceId = sequenceId;
        bone->variationIndex = variation;
        this->SetPrimaryBoneSequence(index, boneIndex, fallback, time, speed, blend);
        bone->sequence.m_pickRandomVariation = pickRandom;
    } else {
        this->SetSecondaryBoneSequence(index, boneIndex, fallback, time, speed);
        bone->secondarySequence.m_pickRandomVariation = pickRandom;
    }
}

/// The first key of the first sequence, or null when the file of the model holds none.
static const float* FirstKey(const ModelTrack<float>& track) {
    return !track.sequences.empty() && !track.sequences[0].values.empty() ? &track.sequences[0].values[0] : nullptr;
}

int32_t CM2Model::InitializeLoaded() {
    STORM_ASSERT(m_shared->m_flags & CM2Shared::SHARED_FLAGS::FLAG_MODEL_LOADED);
    STORM_ASSERT(m_shared->m_flags & CM2Shared::SHARED_FLAGS::FLAG_SKIN_LOADED);

    CM2Shared* shared = this->m_shared;

    if (!(shared->m_flags & CM2Shared::SHARED_FLAGS::FLAG_MODEL_LOADED) || !(shared->m_flags & CM2Shared::SHARED_FLAGS::FLAG_SKIN_LOADED)) {
        return 1;
    }

    STORM_ASSERT((m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) == 0);

    shared->MakeDraws();
    const ModelDraws& draws = shared->GetDraws();
    const ModelData& model = shared->Model();
    const SkeletonData& skeleton = *model.skeleton;
    const uint32_t boneCount = this->GetBoneCount();
    const uint32_t loopCount = static_cast<uint32_t>(skeleton.globalLoops.size());
    const uint32_t sectionCount = static_cast<uint32_t>(shared->GetSkin()->sections.size());
    uint32_t emitterBytes = 0;

    for (const ModelEmitter& emitter : draws.emitters) {
        switch (emitter.emitterType) {
            case ModelEmitter::TYPE_PLANE:
                emitterBytes += sizeof(CPlaneParticleEmitter);
                break;

            case ModelEmitter::TYPE_SPHERE:
                emitterBytes += sizeof(CSphereParticleEmitter);
                break;

            case ModelEmitter::TYPE_SPLINE:
                emitterBytes += sizeof(CSplineParticleEmitter);
                break;
        }
    }

    const uint32_t ribbonCount = static_cast<uint32_t>(draws.ribbons.size());
    const uint32_t ribbonOffset = static_cast<uint32_t>(sectionCount * sizeof(uint32_t)
        + model.textures.size() * sizeof(HTEXTURE)
        + loopCount * sizeof(uint32_t)
        + boneCount * sizeof(M2ModelBone)
        + model.emitters.size() * sizeof(M2ModelParticle)
        + draws.emitters.size() * sizeof(CParticleEmitter2*)
        + model.lights.size() * sizeof(M2ModelLight)
        + model.textureWeights.size() * sizeof(M2ModelTrack<float>)
        + skeleton.attachments.size() * sizeof(M2ModelTrack<uint8_t>)
        + model.ribbons.size() * sizeof(M2ModelRibbon)
        + ribbonCount * sizeof(CRibbonEmitter*)
        + model.colors.size() * sizeof(M2ModelColor)
        + model.textureTransforms.size() * sizeof(M2ModelTextureTransform)
        + model.cameras.size() * sizeof(M2ModelCamera));
    uint32_t emitterOffset = ribbonOffset + ribbonCount * sizeof(CRibbonEmitter);

    uint8_t* memory = static_cast<uint8_t*>(SMemAlloc(emitterBytes + emitterOffset, __FILE__, __LINE__, 0));

    if (!memory) {
        return 0;
    }

    uint8_t* cursor = memory;

    {
        this->m_bones = reinterpret_cast<M2ModelBone*>(cursor);
        cursor += boneCount * sizeof(M2ModelBone);

        for (uint32_t i = 0; i < boneCount; i++) {
            new (&this->m_bones[i]) M2ModelBone();
        }

        for (uint32_t i = 0; i < boneCount; i++) {
            this->m_bones[i].flags = i < skeleton.bones.Count() ? skeleton.bones.flags[i] : 0;
        }

        this->m_boneMatrices = static_cast<C44Matrix*>(SIMD::AllocA16(boneCount * sizeof(C44Matrix), __FILE__, __LINE__));

        if (!this->m_boneMatrices) {
            return 0;
        }

        for (uint32_t i = 0; i < boneCount; i++) {
            this->m_boneMatrices[i].Identity();
        }

        this->BonesChanged();
    }

    if (loopCount) {
        this->m_loops = static_cast<uint32_t*>(static_cast<void*>(cursor));
        cursor += loopCount * sizeof(uint32_t);

        for (uint32_t i = 0; i < loopCount; i++) {
            new (&this->m_loops[i]) uint32_t(0);
        }
    }

    if (sectionCount) {
        CM2Model* source = this->m_model30;
        this->m_skinSections = reinterpret_cast<uint32_t*>(cursor);
        cursor += sectionCount * sizeof(uint32_t);

        if (source) {
            memcpy(this->m_skinSections, source->m_skinSections, sectionCount * sizeof(uint32_t));
        } else {
            for (uint32_t i = 0; i < sectionCount; i++) {
                new (&this->m_skinSections[i]) uint32_t(1);
            }
        }
    }

    if (!model.colors.empty()) {
        this->m_colors = reinterpret_cast<M2ModelColor*>(cursor);
        cursor += model.colors.size() * sizeof(M2ModelColor);

        for (uint32_t i = 0; i < model.colors.size(); i++) {
            new (&this->m_colors[i]) M2ModelColor();
        }
    }

    if (!model.textures.empty()) {
        this->m_textures = reinterpret_cast<HTEXTURE*>(cursor);
        cursor += model.textures.size() * sizeof(HTEXTURE);

        for (uint32_t i = 0; i < model.textures.size(); i++) {
            HTEXTURE texture = this->m_model30 ? this->m_model30->m_textures[i] : this->m_shared->m_textures[i];
            this->m_textures[i] = texture ? reinterpret_cast<HTEXTURE>(HandleDuplicate(reinterpret_cast<HOBJECT>(texture))) : nullptr;
        }
    }

    if (this->m_model30) {
        this->m_otherTextures = this->m_model30->m_otherTextures;
    }

    if (!model.textureWeights.empty()) {
        this->m_textureWeights = reinterpret_cast<M2ModelTrack<float>*>(cursor);
        cursor += model.textureWeights.size() * sizeof(M2ModelTrack<float>);

        for (uint32_t i = 0; i < model.textureWeights.size(); i++) {
            new (&this->m_textureWeights[i]) M2ModelTrack<float>();
        }
    }

    if (!model.textureTransforms.empty()) {
        this->m_textureTransforms = reinterpret_cast<M2ModelTextureTransform*>(cursor);
        cursor += model.textureTransforms.size() * sizeof(M2ModelTextureTransform);

        for (uint32_t i = 0; i < model.textureTransforms.size(); i++) {
            new (&this->m_textureTransforms[i]) M2ModelTextureTransform();
        }

        this->m_textureMatrices = static_cast<C44Matrix*>(SIMD::AllocA16(model.textureTransforms.size() * sizeof(C44Matrix), __FILE__, __LINE__));

        if (!this->m_textureMatrices) {
            return 0;
        }
    }

    if (!skeleton.attachments.empty()) {
        this->m_attachments = reinterpret_cast<M2ModelTrack<uint8_t>*>(cursor);
        cursor += skeleton.attachments.size() * sizeof(M2ModelTrack<uint8_t>);

        for (uint32_t i = 0; i < skeleton.attachments.size(); i++) {
            new (&this->m_attachments[i]) M2ModelTrack<uint8_t>();
        }

        for (uint32_t i = 0; i < skeleton.attachments.size(); i++) {
            this->m_attachments[i].m_currentValue = 1;
        }
    }

    if (!model.lights.empty()) {
        this->m_lights = reinterpret_cast<M2ModelLight*>(cursor);
        cursor += model.lights.size() * sizeof(M2ModelLight);

        for (uint32_t i = 0; i < model.lights.size(); i++) {
            const ModelLight& lightData = model.lights[i];
            M2ModelLight* light = new (&this->m_lights[i]) M2ModelLight();
            light->m_light.Initialize(this->m_scene);
            light->m_light.SetLightType(static_cast<M2LIGHTTYPE>(lightData.type));
            light->m_ambientIntensityTrack.m_currentValue = 1.0f;
            light->m_diffuseIntensityTrack.m_currentValue = 1.0f;
            light->m_visibilityTrack.m_currentValue = 1;
            light->m_enabled = !model.extras || model.extras->Shines(i);
        }
    }

    if (!model.cameras.empty()) {
        this->m_cameras = reinterpret_cast<M2ModelCamera*>(cursor);
        cursor += model.cameras.size() * sizeof(M2ModelCamera);

        for (uint32_t i = 0; i < model.cameras.size(); i++) {
            new (&this->m_cameras[i]) M2ModelCamera();
        }

        for (uint32_t i = 0; i < model.cameras.size(); i++) {
            const ModelCamera& cameraData = model.cameras[i];
            HCAMERA camera = CameraCreate();

            if (!(cameraData.fieldOfView > 0.0f) || cameraData.fieldOfView >= PI) {
                DebugLog("\"%s\", %s = %g", "shared->fieldOfView > 0.0f && shared->fieldOfView < PI", "shared->fieldOfView", static_cast<double>(cameraData.fieldOfView));
                break;
            }

            if (cameraData.farClip <= cameraData.nearClip) {
                DebugLog("\"%s\", %s = %g, %s = %g", "shared->nearClip < shared->farClip", "shared->nearClip", static_cast<double>(cameraData.nearClip), "shared->farClip", static_cast<double>(cameraData.farClip));
                break;
            }

            DataMgrSetFloat(std::bit_cast<HDATAMGR>(camera), 4, cameraData.fieldOfView);
            DataMgrSetFloat(std::bit_cast<HDATAMGR>(camera), 3, cameraData.nearClip);
            DataMgrSetFloat(std::bit_cast<HDATAMGR>(camera), 2, cameraData.farClip);
            this->m_cameras[i].m_camera = camera;
        }
    }

    if (!model.ribbons.empty()) {
        this->m_ribbons = reinterpret_cast<M2ModelRibbon*>(cursor);
        cursor += model.ribbons.size() * sizeof(M2ModelRibbon);

        for (uint32_t i = 0; i < model.ribbons.size(); i++) {
            new (&this->m_ribbons[i]) M2ModelRibbon();
            this->m_ribbons[i].m_visibilityTrack.m_currentValue = 1;
            this->m_ribbons[i].m_alphaTrack.m_currentValue = 1.0f;
        }
    }

    if (ribbonCount) {
        this->m_ribbonEmitters = reinterpret_cast<CRibbonEmitter**>(cursor);
        cursor += ribbonCount * sizeof(CRibbonEmitter*);
        memset(this->m_ribbonEmitters, 0, ribbonCount * sizeof(CRibbonEmitter*));

        uint8_t* emitterMemory = memory + ribbonOffset;

        for (uint32_t i = 0; i < ribbonCount; i++) {
            const ModelRibbon& ribbonData = draws.ribbons[i];
            CRibbonEmitter* emitter = new (emitterMemory) CRibbonEmitter();
            emitterMemory += sizeof(CRibbonEmitter);
            this->m_ribbonEmitters[i] = emitter;

            static TSGrowableArray<HTEXTURE> s_ribbonTextures;
            static TSGrowableArray<CRibbonMat> s_ribbonMaterials;
            static TSGrowableArray<uint32_t> s_ribbonTextureTypes;

            const uint32_t named = static_cast<uint32_t>(std::ranges::count_if(ribbonData.textures, [&](uint16_t texture) { return texture < model.textures.size(); }));
            // The textures of a newer ribbon are multiplied, which the programs of the game cannot do: they put the first one on it.
            const uint32_t layers = ribbonData.newer ? std::min(named, 1u) : named;
            // The keys in a file of their own are not counted, as it may come later than the model: no file seen has such keys for a ribbon.
            const auto moves = [](const auto& track) { return std::ranges::any_of(track.sequences, [](const auto& keys) { return keys.times.size() > 1; }); };
            emitter->SetNewer(ribbonData.newer, moves(ribbonData.color) || moves(ribbonData.alpha));
            s_ribbonTextures.SetCount(layers);
            s_ribbonMaterials.SetCount(layers);
            s_ribbonTextureTypes.SetCount(layers);

            for (uint32_t j = 0, layer = 0; j < ribbonData.textures.size() && layer < layers; j++) {
                const uint16_t texture = ribbonData.textures[j];

                if (texture >= model.textures.size()) {
                    continue;
                }

                const ModelFileMaterial material = j < ribbonData.materials.size() && ribbonData.materials[j] < model.materials.size() ? model.materials[ribbonData.materials[j]] : ModelFileMaterial();
                CRibbonMat* ribbonMaterial = &s_ribbonMaterials.m_data[layer];
                s_ribbonTextures.m_data[layer] = this->m_shared->m_textures[texture];
                s_ribbonTextureTypes.m_data[layer] = model.textures[texture].kind;
                ribbonMaterial->lit = !(material.flags & ModelFileMaterial::F_UNLIT);
                ribbonMaterial->m_fogged = !(material.flags & ModelFileMaterial::F_UNFOGGED);
                ribbonMaterial->m_depthTest = !(material.flags & ModelFileMaterial::F_NO_DEPTH_TEST);
                ribbonMaterial->m_depthWrite = !(material.flags & ModelFileMaterial::F_NO_DEPTH_WRITE);
                ribbonMaterial->m_cull = !(material.flags & ModelFileMaterial::F_TWO_SIDED);
                ribbonMaterial->blendMode = s_ribbonBlendModes[material.blend];
                layer++;
            }

            CAaRect texCoords;
            texCoords.minX = 0.0f;
            texCoords.minY = 0.0f;
            texCoords.maxX = 1.0f;
            texCoords.maxY = 1.0f;

            CImVector color;
            color.b = 0xFF;
            color.g = 0xFF;
            color.r = 0xFF;
            color.a = 0xFF;

            this->m_ribbonEmitters[i]->Initialize(ribbonData.edgesPerSecond, ribbonData.edgeLifetime, color, s_ribbonTextures, s_ribbonMaterials, s_ribbonTextureTypes, texCoords, ribbonData.textureRows, ribbonData.textureCols);
            this->m_ribbonEmitters[i]->SetGravity(ribbonData.gravity);
            this->m_ribbonEmitters[i]->SetDataEnabled(0);
        }
    }

    if (!model.emitters.empty()) {
        this->m_particles = reinterpret_cast<M2ModelParticle*>(cursor);
        cursor += model.emitters.size() * sizeof(M2ModelParticle);

        for (uint32_t i = 0; i < model.emitters.size(); i++) {
            new (&this->m_particles[i]) M2ModelParticle();
            this->m_particles[i].m_visibilityTrack.m_currentValue = 1;
        }
    }

    if (!draws.emitters.empty()) {
        this->m_particleEmitters = reinterpret_cast<CParticleEmitter2**>(cursor);
        memset(this->m_particleEmitters, 0, draws.emitters.size() * sizeof(CParticleEmitter2*));

        uint8_t* emitterMemory = memory + emitterOffset;

        for (uint32_t i = 0; i < draws.emitters.size(); i++) {
            const ModelEmitter& particleData = draws.emitters[i];

            if (particleData.emitterType == ModelEmitter::TYPE_PLANE) {
                this->m_particleEmitters[i] = new (emitterMemory) CPlaneParticleEmitter();
                emitterMemory += sizeof(CPlaneParticleEmitter);
            } else if (particleData.emitterType == ModelEmitter::TYPE_SPHERE) {
                this->m_particleEmitters[i] = new (emitterMemory) CSphereParticleEmitter();
                emitterMemory += sizeof(CSphereParticleEmitter);
            } else if (particleData.emitterType == ModelEmitter::TYPE_SPLINE) {
                this->m_particleEmitters[i] = new (emitterMemory) CSplineParticleEmitter();
                emitterMemory += sizeof(CSplineParticleEmitter);
            }

            CParticleEmitter2* emitter = this->m_particleEmitters[i];
            emitter->m_flags &= ~CParticleEmitter2::RUNTIME_FLAGS::DATA_EMITTING;

            if (const float* emissionRate = FirstKey(particleData.emissionRate)) {
                emitter->SetEmissionRate(*emissionRate);
            }

            emitter->m_particle.emissionRateVariation = particleData.emissionRateVariation;

            if (const float* speed = FirstKey(particleData.speed)) {
                emitter->m_particle.speed = *speed;
            }

            if (const float* variation = FirstKey(particleData.variation)) {
                emitter->m_particle.variation = *variation;
            }

            if (const float* latitude = FirstKey(particleData.latitude)) {
                emitter->SetLatitude(*latitude);
            }

            if (const float* longitude = FirstKey(particleData.longitude)) {
                emitter->SetLongitude(*longitude);
            }

            if (const float* gravity = FirstKey(particleData.gravity)) {
                emitter->m_particle.gravity = ModelFileParticles::Gravity(particleData, *gravity);
            }

            if (const float* life = FirstKey(particleData.life)) {
                emitter->m_particle.life = *life;
            }

            emitter->m_particle.lifeVariation = particleData.lifeVariation;

            if (const float* width = FirstKey(particleData.width)) {
                emitter->SetWidth(*width);
            }

            if (const float* length = FirstKey(particleData.length)) {
                emitter->SetHeight(*length);
            }

            if (const float* zSource = FirstKey(particleData.zSource)) {
                emitter->SetZsource(*zSource);
            }

            // The extras of a newer file give the z source, and its record a number that is none.
            if (particleData.hasExtras) {
                emitter->SetZsource(particleData.extraZSource);
            }

            if (particleData.newer) {
                emitter->m_fileEmitter = &particleData;
            }

            const uint32_t particleFlags = particleData.flags;

            if (particleFlags & ModelEmitter::F_LOCAL_SPACE) {
                emitter->m_flags |= CParticleEmitter2::RUNTIME_FLAGS::LOCAL_SPACE;
            } else {
                emitter->m_flags &= ~CParticleEmitter2::RUNTIME_FLAGS::LOCAL_SPACE;
            }

            if (particleFlags & ModelEmitter::F_INHERIT_VELOCITY) {
                emitter->m_flags |= CParticleEmitter2::RUNTIME_FLAGS::INHERIT_VELOCITY;
            }

            if (particleFlags & ModelEmitter::F_TRANSFORM_SCALE) {
                emitter->m_flags |= CParticleEmitter2::RUNTIME_FLAGS::TRANSFORM_SCALE;
            }

            if (particleFlags & ModelEmitter::F_EMIT_ALONG_MOTION) {
                emitter->m_flags |= CParticleEmitter2::RUNTIME_FLAGS::EMIT_ALONG_MOTION;
            }

            if (particleFlags & ModelEmitter::F_USE_BILLBOARD_AXIS) {
                emitter->m_flags |= CParticleEmitter2::RUNTIME_FLAGS::USE_BILLBOARD_AXIS;
            }

            if (particleData.emitterType == ModelEmitter::TYPE_SPHERE) {
                if (particleFlags & ModelEmitter::F_KILL_OUTWARD_PARTICLES) {
                    emitter->m_flags |= CParticleEmitter2::RUNTIME_FLAGS::KILL_OUTWARD_PARTICLES;
                }

                if (particleFlags & ModelEmitter::F_SPHERE_Z_VELOCITY) {
                    emitter->m_flags |= CParticleEmitter2::RUNTIME_FLAGS::SPHERE_Z_VELOCITY;
                }
            }

            if (particleFlags & ModelEmitter::F_RANDOM_SPIN_DIRECTION) {
                emitter->m_flags |= CParticleEmitter2::RUNTIME_FLAGS::RANDOM_SPIN_DIRECTION;
            }

            if (particleFlags & ModelEmitter::F_PROJECT) {
                emitter->m_flags |= CParticleEmitter2::RUNTIME_FLAGS::PROJECT;
            }

            if (particleFlags & ModelEmitter::F_FOLLOW) {
                emitter->m_flags |= CParticleEmitter2::RUNTIME_FLAGS::FOLLOW;
            }

            if (particleFlags & ModelEmitter::F_BURST) {
                emitter->m_flags &= ~CParticleEmitter2::RUNTIME_FLAGS::DATA_EMITTING;
            }

            if (particleFlags & ModelEmitter::F_SCALE_VARIATION) {
                emitter->m_flags |= CParticleEmitter2::RUNTIME_FLAGS::SCALE_VARIATION;
            }

            emitter->SetParticleStyle(particleFlags & ModelEmitter::F_HEAD, particleFlags & ModelEmitter::F_TAIL, particleData.tailLength, particleFlags & ModelEmitter::F_CLAMP_TAIL);

            CParticleMat material;
            material.flags = CParticleMat::FLAGS::DEFAULT;
            material.blendMode = GxBlend_Opaque;

            switch (particleData.blend) {
                case M2PARTICLEBLEND_OPAQUE:
                    material.blendMode = GxBlend_Opaque;
                    material.flags |= CParticleMat::FLAGS::DEPTH_WRITE;
                    break;

                case M2PARTICLEBLEND_ALPHA_KEY:
                    material.blendMode = GxBlend_AlphaKey;
                    material.flags |= CParticleMat::FLAGS::DEPTH_WRITE;
                    break;

                case M2PARTICLEBLEND_ALPHA:
                    material.blendMode = GxBlend_Alpha;
                    material.flags &= ~CParticleMat::FLAGS::DEPTH_WRITE;
                    break;

                case M2PARTICLEBLEND_NO_ALPHA_ADD:
                    material.blendMode = GxBlend_NoAlphaAdd;
                    material.flags &= ~CParticleMat::FLAGS::DEPTH_WRITE;
                    break;

                case M2PARTICLEBLEND_ADD:
                    material.blendMode = GxBlend_Add;
                    material.flags &= ~CParticleMat::FLAGS::DEPTH_WRITE;
                    break;

                case M2PARTICLEBLEND_MOD:
                    material.blendMode = GxBlend_Mod;
                    material.flags &= ~CParticleMat::FLAGS::DEPTH_WRITE;
                    break;

                case M2PARTICLEBLEND_MOD2X:
                    material.blendMode = GxBlend_Mod2x;
                    material.flags &= ~CParticleMat::FLAGS::DEPTH_WRITE;
                    break;

                default:
                    // A newer file has more blends than the game. None of them writes depth: their particles go with the blended ones,
                    // and no sum: the order of the scene is kept for them.
                    if (particleData.newer) {
                        material.blendMode = GxBlend_Alpha;
                        material.flags &= ~CParticleMat::FLAGS::DEPTH_WRITE;
                    }

                    break;
            }

            material.flags = (material.flags & ~CParticleMat::FLAGS::LIT) | ((particleFlags & ModelEmitter::F_UNLIT) ? CParticleMat::FLAGS::NONE : CParticleMat::FLAGS::LIT);
            material.flags = (material.flags & ~CParticleMat::FLAGS::FOGGED) | ((particleFlags & ModelEmitter::F_UNFOGGED) ? CParticleMat::FLAGS::NONE : CParticleMat::FLAGS::FOGGED);

            if (particleFlags & ModelEmitter::F_SORT_PARTICLES) {
                emitter->m_flags |= CParticleEmitter2::RUNTIME_FLAGS::SORT_PARTICLES;
            }

            if (particleFlags & ModelEmitter::F_VELOCITY_ALIGNED_HEAD) {
                emitter->m_flags |= CParticleEmitter2::RUNTIME_FLAGS::VELOCITY_ALIGNED_HEAD;
            }

            emitter->SetTextureDimensions(particleData.rows, particleData.cols);

            if (particleFlags & ModelEmitter::F_RANDOM_TEXTURE) {
                emitter->SetChooseRandomTexture(TRUE);
            }

            emitter->SetMaterial(material, particleData.textures[0] < model.textures.size() ? this->m_shared->m_textures[particleData.textures[0]] : nullptr);
            emitter->m_particle.colorTrack = &particleData.colorTrack;
            emitter->m_particle.scaleTrack = &particleData.scaleTrack;
            emitter->m_particle.alphaTrack = &particleData.alphaTrack;
            emitter->m_particle.scaleVariationX = particleData.scaleVariation.x;
            emitter->m_particle.scaleVariationY = particleData.scaleVariation.y;
            emitter->m_particle.headCellTrack = &particleData.headCells;
            emitter->m_particle.tailCellTrack = &particleData.tailCells;

            CM2Model* source = this->m_model30;

            if (source && (source->m_particleEmitters[i]->m_flags & CParticleEmitter2::RUNTIME_FLAGS::PROP_PARTICLE_COLOR_SET)) {
                CImVector color0;
                CImVector color1;
                CImVector color2;
                source->m_particleEmitters[i]->GetReplacementColors(color0, color1, color2);
                emitter->SetParticleColors(color0, color1, color2);
            }

            emitter->m_twinkleFPS = particleData.twinkleSpeed;
            emitter->m_twinkleOnOff = particleData.twinklePercent;
            emitter->SetTwinkleScale(CRange(particleData.twinkleScaleMin, particleData.twinkleScaleMax));
            emitter->m_ivelScale = particleData.inheritVelocityScale;
            emitter->m_tumbleBaseX = particleData.tumble.b.x;
            emitter->m_tumbleSpanX = particleData.tumble.t.x - particleData.tumble.b.x;
            emitter->m_tumbleBaseY = particleData.tumble.b.y;
            emitter->m_tumbleSpanY = particleData.tumble.t.y - particleData.tumble.b.y;
            emitter->m_tumbleBaseZ = particleData.tumble.b.z;
            emitter->m_tumbleSpanZ = particleData.tumble.t.z - particleData.tumble.b.z;
            emitter->m_drag = particleData.drag;
            emitter->m_particle.initialSpin = particleData.baseSpin;
            emitter->m_particle.initialSpinVariation = particleData.baseSpinVariation;
            emitter->m_particle.spin = particleData.spin;
            emitter->m_particle.spinVariation = particleData.spinVariation;
            emitter->m_windVectorX = particleData.wind.x;
            emitter->m_windVectorY = particleData.wind.y;
            emitter->m_windTime = particleData.windTime;
            emitter->m_windVectorZ = particleData.wind.z;
            emitter->SetFollowParams(particleData.followSpeed1, particleData.followScale1, particleData.followSpeed2, particleData.followScale2);
            emitter->m_priorityPlane = particleData.priorityPlane;

            if (particleData.emitterType == ModelEmitter::TYPE_SPLINE) {
                static_cast<CSplineParticleEmitter*>(emitter)->SetSpline(particleData.spline.data(), static_cast<uint32_t>(particleData.spline.size()));
            }

            // A file by its number that is not there is none: one by its name is drawn as the model of errors.
            if (const FileKey file = model.File(particleData.geometryModel); !file.IsNumber() || SFile::FileExists(file)) {
                emitter->SetModel(this->m_scene, file);
            }

            if (const FileKey file = model.File(particleData.recursionModel); !file.IsEmpty() && (!file.IsNumber() || SFile::FileExists(file))) {
                emitter->CreateChildEmittersFromModel(this->m_scene, file);
            }

            emitter->DetermineIfSimple();
        }
    }

    uint32_t optimize = 0;

    if (this->m_shared->DrawsInGroups() && (!this->m_model30 || (this->m_model30->m_runtimeFlags & M2_FLAGS::M2_UNKNOWN_10))) {
        optimize = 1;
    }

    CM2Model* source = this->m_model30;
    this->m_runtimeFlags = (this->m_runtimeFlags & ~M2_FLAGS::M2_UNKNOWN_10) | (optimize << M2_BITS::M2_BIT_UNKNOWN_10);

    if (source) {
        STORM_ASSERT((int) source->m_refCount > 0);
        if (source->m_refCount-- == 1) {
            STORM_ASSERT(g_modelPool);
            g_modelPool->Delete(source);
        }

        this->m_model30 = nullptr;
    }

    CM2Model** link = &this->m_attachList;

    while (*link) {
        CM2Model* child = *link;
        uint32_t id = child->m_attachmentId;
        const uint16_t index = skeleton.FindAttachment(id);

        if (index != 0xFFFF || (child->m_runtimeFlags & M2_FLAGS::M2_ATTACHED_TO_ROOT)) {
            child->m_attachmentIndex = index;
            link = &(*link)->m_attachNext;
        } else {
            child->DetachFromParent();
        }
    }

    if (boneCount == 1 && !this->m_onBody && skeleton.sequences.size() <= 1 && model.lights.empty() && model.cameras.empty() && model.ribbons.empty() && model.emitters.empty() && model.colors.empty()) {
        const uint32_t boneFlags = skeleton.bones.Count() ? skeleton.bones.flags[0] : 0;

        if (!(boneFlags & (ModelBones::F_MOVES | ModelBones::F_BILLBOARDS))) {
            this->m_runtimeFlags |= M2_FLAGS::M2_STATIC_SINGLE_BONE_OPTIMIZED;
        }
    }

    this->m_runtimeFlags = (this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZE_KEEP_MASK) | M2_FLAGS::M2_INITIALIZE_SET_MASK;

    // The bones of the two files are there now: those of an extra model go with those of its body.
    if (this->IsExtraModel()) {
        this->JoinExtraModel();
    }

    for (CM2Model* child = this->m_attachList; child; child = child->m_attachNext) {
        if (child->IsExtraModel()) {
            child->JoinExtraModel();
        }
    }

    M2SequenceFallback fallback;
    STORM_ASSERT(m_scene);
    uint16_t standId = this->SequenceFallbackById(&fallback, ANIM_STAND)->m_id;

    this->EnsureInitialized();


    if (!skeleton.sequences.empty()) {
        const uint32_t sequenceId = this->HasSequence(standId) ? ANIM_STAND : skeleton.sequences[0].id;
        this->SetBoneSequence(M2_KEY_BONE_NONE, sequenceId, M2_RANDOM_VARIATION, 0, 1.0f, 0, 1);
    }

    if (this->m_sequenceCallback || skeleton.sequences.size() > 1 || (this->m_eventCallback && !model.events.empty())) {
        this->m_runtimeFlags |= M2_FLAGS::M2_UNKNOWN_400000;
    }

    uint32_t time = this->m_scene->m_time;

    while (this->m_modelCallList) {
        CM2ModelCall* call = this->m_modelCallList;
        this->m_scene->m_time = call->m_time;

        switch (call->m_type) {
            case EModelModQ::MODEL_REPLACE_TEXTURE:
                this->ReplaceTexture(call->m_args[0], reinterpret_cast<HTEXTURE>(call->m_args[1]));
                break;

            case EModelModQ::MODEL_SET_GEOMETRY_VISIBLE:
                this->SetGeometryVisible(call->m_args[0], call->m_args[1], call->m_args[2]);
                break;

            case EModelModQ::MODEL_REPLACE_MISSING_GEOMETRY:
                this->ReplaceMissingGeometry(call->m_args[0], call->m_args[1]);
                break;

            case EModelModQ::MODEL_SET_GEOSET_VISIBILITY_RANGE:
                this->SetGeosetVisibilityRange(call->m_args[0], call->m_args[1], call->m_args[2]);
                break;

            case EModelModQ::MODEL_OPTIMIZE_VISIBLE_GEOSETS:
                this->OptimizeVisibleGeometry();
                break;

            case EModelModQ::MODEL_SET_BONE_FLAGS:
                this->SetBoneFlags(call->m_args[0], call->m_args[1], call->m_args[2]);
                break;

            case EModelModQ::MODEL_SET_BONE_SEQUENCE:
                this->SetBoneSequence(call->m_args[0], call->m_args[1], call->m_args[2], call->m_args[3], *reinterpret_cast<float*>(&call->m_args[4]), call->m_args[5], call->m_args[6]);
                break;

            case EModelModQ::MODEL_UNSET_BONE_SEQUENCE:
                this->UnsetBoneSequence(call->m_args[0], call->m_args[1], call->m_args[2]);
                break;

            case EModelModQ::MODEL_SET_BONE_SEQUENCE_TIME:
                this->SetBoneSequenceTime(call->m_args[0], call->m_args[1]);
                break;

            case EModelModQ::MODEL_SET_BONE_SEQUENCE_SPEED:
                this->SetBoneSequenceSpeed(call->m_args[0], *reinterpret_cast<float*>(&call->m_args[1]));
                break;

            case EModelModQ::MODEL_SET_BONE_PROCEDURAL_TRANSFORM:
                this->SetBoneProceduralTransform(call->m_args[0], *reinterpret_cast<C44Matrix*>(&call->m_args[1]));
                break;

            case EModelModQ::MODEL_SET_LIGHT_ENABLED:
                this->SetLightEnabled(call->m_args[0], call->m_args[1]);
                break;

            case EModelModQ::MODEL_REPLACE_PARTICLE_COLOR:
                this->ReplaceParticleColor(call->m_args[0], *reinterpret_cast<CImVector*>(&call->m_args[1]), *reinterpret_cast<CImVector*>(&call->m_args[2]), *reinterpret_cast<CImVector*>(&call->m_args[3]));
                break;

            case EModelModQ::MODEL_SET_EMITTERS_ENABLED:
                this->SetEmittersEnabled(call->m_args[0]);
                break;

            case EModelModQ::MODEL_SET_RIBBONS_ENABLED:
                this->SetRibbonsEnabled(call->m_args[0]);
                break;

            case EModelModQ::MODEL_LOAD_SEQUENCE:
                this->LoadSequence(call->m_args[0]);
                break;

            case EModelModQ::MODEL_NUM_COMMANDS:
            case EModelModQ::MODEL_COMMAND_NOT_QUEUED: // Never in the list.
                break;
        }

        this->m_modelCallList = call->m_next;

        if (!call->m_type && call->m_args[1]) {
            HandleClose(reinterpret_cast<HOBJECT>(call->m_args[1]));
        }

        delete call;
    }

    this->m_scene->m_time = time;
    this->UpdateLoaded();
    this->m_runtimeFlags &= ~M2_FLAGS::M2_UNKNOWN_800;
    return 1;
}

void CM2Model::AttachToScene(CM2Scene* scene) {
    STORM_ASSERT(scene);

    this->DetachFromScene();

    this->m_scenePrev = &scene->m_modelList;
    this->m_scene = scene;
    this->m_sceneNext = scene->m_modelList;
    scene->m_modelList = this;

    if (this->m_sceneNext) {
        this->m_sceneNext->m_scenePrev = &this->m_sceneNext;
    }

    if (this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) {
        const SkeletonData& skeleton = *this->m_shared->Model().skeleton;

        for (uint32_t i = 0; i < this->m_shared->Model().lights.size(); i++) {
            this->m_lights[i].m_light.Initialize(scene);
        }

        if (!skeleton.sequences.empty()) {
            M2SequenceFallback fallback;
            uint32_t sequenceId = this->HasSequence(this->SequenceFallbackById(&fallback, ANIM_STAND)->m_id) ? ANIM_STAND : skeleton.sequences[0].id;
            this->SetBoneSequence(M2_KEY_BONE_NONE, sequenceId, M2_RANDOM_VARIATION, 0, 1.0f, 0, 1);
        }
    } else {
        for (CM2ModelCall* call = this->m_modelCallList; call; call = call->m_next) {
            call->m_time += this->m_scene->m_time;
        }
    }
}

void CM2Model::AttachToSceneRecursive(CM2Scene* scene) {
    this->AttachToScene(scene);

    for (CM2Model* child = this->m_attachList; child; child = child->m_attachNext) {
        child->AttachToSceneRecursive(scene);
    }
}

bool CM2Model::InitializeIfLoaded() {
    if (!(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        const uint32_t loaded = CM2Shared::SHARED_FLAGS::FLAG_MODEL_LOADED | CM2Shared::SHARED_FLAGS::FLAG_SKIN_LOADED;

        if (!(this->m_creationFlags & INSTANCE_FLAGS::INSTANCE_INITIALIZE_ON_DEMAND) || (this->m_shared->m_flags & loaded) != loaded) {
            return false;
        }

        this->InitializeLoaded();
    }

    return true;
}

int32_t CM2Model::Initialize(CM2Scene* scene, CM2Shared* shared, CM2Model* source, uint32_t flags) {
    this->AttachToScene(scene);
    this->m_lastEmitterTime = this->m_scene->m_time;
    STORM_ASSERT(shared);
    this->m_shared = shared;
    shared->AddRef();
    this->m_model30 = source;

    if (source) {
        source->m_refCount++;

        // At once: the copy may be given a look of its own before it is loaded.
        if (source->m_boneSets) {
            this->m_boneSets = std::make_unique<ModelBoneSets>(*source->m_boneSets);
        }

        if (source->m_onBody) {
            this->m_onBody = std::make_unique<ExtraModelOnBody>(*source->m_onBody);
        }
    }

    this->m_creationFlags = flags;
    this->m_modelCallTail = &this->m_modelCallList;
    this->m_loopOrigin = this->m_scene->m_time;

    if (this->m_model30) {
        for (CM2Model* child = this->m_model30->m_attachList; child; child = child->m_attachNext) {
            CM2Model* copy = this->m_scene->DuplicateModel(child, 0);

            if (copy) {
                copy->AttachToParent(this, child->m_attachmentId, nullptr, child->IsExtraModel());

                STORM_ASSERT((int) copy->m_refCount > 0);
                if (copy->m_refCount-- == 1) {
                    STORM_ASSERT(g_modelPool);
                    g_modelPool->Delete(copy);
                }
            }
        }
    }

    return this->m_shared->CallbackWhenLoaded(this);
}

void CM2Model::SetWorldTransform(const C44Matrix& matrix) {
    this->m_runtimeFlags |= M2_FLAGS::M2_WORLD_TRANSFORM_VALID;
    this->m_worldTransform = matrix;
}

void CM2Lighting::Reset() {
    this->m_sunAmbient = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_sunDiffuse = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_sunSpecular = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_sunDir = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_redDirectionSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_greenDirectionSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_blueDirectionSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_luminanceDirectionSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_diffuseColorSum = C3Vector(0.0f, 0.0f, 0.0f);
}

CAaBox CM2Model::GetBoundingBox() {
    if (!(this->m_shared->m_flags & CM2Shared::SHARED_FLAGS::FLAG_MODEL_LOADED)) {
        this->WaitForLoad(nullptr);
    }

    return this->m_shared->Model().bounds;
}

CAaSphere CM2Model::GetBoundingSphere() {
    if (!(this->m_shared->m_flags & CM2Shared::SHARED_FLAGS::FLAG_MODEL_LOADED)) {
        this->WaitForLoad(nullptr);
    }

    return SphereOf(this->m_shared->Model().bounds, this->m_shared->Model().radius);
}

C44Matrix CM2Model::GetAnimatedWorldTransform() {
    this->Animate();

    return this->m_matrixF4 * this->m_scene->m_viewInv;
}

CM2Lighting::CM2Lighting(const CAaSphere& sphere) {
    this->m_sphere4.c.x = 0.0f;
    this->m_sphere4.r = 0.0f;
    this->m_sphere4.c.y = 0.0f;
    this->m_sphere4.c.z = 0.0f;
    this->m_redDirectionSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_greenDirectionSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_blueDirectionSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_luminanceDirectionSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_diffuseColorSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_sunAmbient = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_sunDiffuse = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_sunSpecular = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_sunDir = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_fogColor = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_liquidPlane.n.x = 0.0f;
    this->m_liquidPlane.n.y = 0.0f;
    this->m_liquidPlane.n.z = 1.0f;
    this->m_liquidPlane.d = 0.0f;
    this->Initialize(nullptr, sphere);
}

CM2Lighting::CM2Lighting(const C3Vector& position) {
    this->m_sphere4.c.x = 0.0f;
    this->m_sphere4.r = 0.0f;
    this->m_sphere4.c.y = 0.0f;
    this->m_sphere4.c.z = 0.0f;
    this->m_redDirectionSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_greenDirectionSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_blueDirectionSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_luminanceDirectionSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_diffuseColorSum = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_sunAmbient = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_sunDiffuse = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_sunSpecular = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_sunDir = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_fogColor = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_liquidPlane.n.x = 0.0f;
    this->m_liquidPlane.n.y = 0.0f;
    this->m_liquidPlane.n.z = 1.0f;
    this->m_liquidPlane.d = 0.0f;

    CAaSphere sphere;
    sphere.c = position;
    sphere.r = 0.0f;
    this->Initialize(nullptr, sphere);
}

void M2SequenceInfo::Clear() {
    this->m_bounds.b.x = 0.0f;
    this->m_bounds.b.y = 0.0f;
    this->m_bounds.b.z = 0.0f;
    this->m_bounds.t.x = 0.0f;
    this->m_bounds.t.y = 0.0f;
    this->m_bounds.t.z = 0.0f;
    this->m_center = C3Vector(0.0f, 0.0f, 0.0f);
    this->m_radius = 0.0f;
}

uint32_t CM2Model::GetBillboardBoneCount() const {
    if (this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) {
        return this->m_shared->m_billboardBoneCount;
    }

    return 0;
}
