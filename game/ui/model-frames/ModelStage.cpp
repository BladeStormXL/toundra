#include "game/ui/model-frames/ModelStage.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <tuple>
#include <utility>
#include "engine/base/Handle.h"
#include "engine/graphics/camera/Camera.h"
#include "engine/models/M2Cache.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "engine/models/M2Shared.h"
#include "engine/models/data/ModelData.h"
#include "game/data/db2/CreatureLooks.h"
#include "game/entities/appearance/CharacterComponent.h"
#include "game/entities/appearance/CharacterOutfit.h"

namespace {

/// How long the particles of a model that was taken off may last.
constexpr uint32_t LONGEST_LEAVE_MS = 30000;

/// The fields of a camera of the client.
enum : uint32_t {
    CAMERA_FAR_CLIP = 2,
    CAMERA_NEAR_CLIP = 3,
    CAMERA_FIELD_OF_VIEW = 4,
    CAMERA_ROLL = 5,
    CAMERA_ROTATION = 6,
    CAMERA_POSITION = 7,
    CAMERA_TARGET = 8,
};

bool HasLiveEmitters(CM2Model& model) {
    if (model.HasLiveParticles() || model.HasLiveRibbons()) {
        return true;
    }

    for (CM2Model* child = model.m_attachList; child; child = child->m_attachNext) {
        if (HasLiveEmitters(*child)) {
            return true;
        }
    }

    return false;
}

void StopEmitters(CM2Model& model) {
    model.SetEmittersEnabled(0);
    model.SetRibbonsEnabled(0);

    for (CM2Model* child = model.m_attachList; child; child = child->m_attachNext) {
        StopEmitters(*child);
    }
}

/// Has a model and all that hangs on it take the pose of now at the next Animate, though they have one of this picture.
void ForgetPose(CM2Model& model) {
    model.m_frameStamp = model.m_scene->m_frameStamp - 1;

    for (CM2Model* child = model.m_attachList; child; child = child->m_attachNext) {
        ForgetPose(*child);
    }
}

/// Null for a row of a matrix that a scale made too short or too long to be one.
std::optional<C3Vector> Direction(float x, float y, float z) {
    if (!std::isnormal(x * x + y * y + z * z)) {
        return std::nullopt;
    }

    C3Vector direction(x, y, z);
    direction.Normalize();
    return direction;
}

} // namespace

// ---- A model

StageModel::~StageModel() {
    if (m_component) {
        CCharacterComponent::FreeComponent(m_component);
    }

    if (!m_model) {
        return;
    }

    if (m_model->m_attachParent) {
        m_model->DetachFromParent();
    }

    m_model->Release();
}

bool StageModel::IsDressed() {
    return !m_component || m_component->RenderPrep(0);
}

bool StageModel::HasPart(uint32_t keyBone) const {
    return keyBone == M2_KEY_BONE_NONE || m_model->HasBone(keyBone);
}

bool StageModel::IsSamePart(uint32_t keyBone, uint32_t other) const {
    return keyBone == other || (this->IsRead() && m_model->FindBone(keyBone) == m_model->FindBone(other));
}

void StageModel::Start(const Part& part) {
    const StageAnimation& animation = part.animation;
    // Nothing goes over into the first pose anybody sees.
    const bool isBlended = animation.isBlended && m_state == State::Ready;
    const uint16_t bone = m_model->FindBone(animation.keyBone);

    if (isBlended && bone < m_model->GetBoneCount()) {
        // A sequence that is over would not go over into itself.
        m_model->m_bones[bone].sequence.m_finished = 0;
    }

    m_model->SetBoneSequence(animation.keyBone, animation.id, animation.variation, animation.start, animation.speed, isBlended, 1);
}

void StageModel::Hold(uint16_t bone, uint32_t time) {
    M2ModelBoneSeq& sequence = m_model->m_bones[bone].sequence;
    sequence.m_startTime = sequence.m_endTime = m_model->m_scene->m_time;
    sequence.m_startOffset = time;
    sequence.m_speed = sequence.m_invSpeed = 0.0f;
    sequence.m_finished = 1;
    sequence.m_pickRandomVariation = 0;
}

StageModel::Course StageModel::Follow(Part& part) {
    const uint16_t bone = m_model->FindBone(part.animation.keyBone);

    if (bone >= m_model->GetBoneCount() || m_model->m_shared->Model().skeleton->sequences.empty()) {
        return Course::Ended;
    }

    return part.isPlaying ? this->FollowPlaying(part.animation, bone) : this->FollowStart(part, bone);
}

StageModel::Course StageModel::FollowStart(Part& part, uint16_t bone) {
    if (m_model->HasDeferredSequence(bone, true)) {
        return Course::Goes;
    }

    const SkeletonData& skeleton = *m_model->m_shared->Model().skeleton;
    M2ModelBoneSeq& playing = m_model->m_bones[bone].sequence;
    M2SequenceFallback found;
    m_model->SequenceFallbackById(&found, part.animation.id);

    if (playing.m_sequenceIndex >= skeleton.sequences.size() || skeleton.sequences[playing.m_sequenceIndex].id != found.m_id) {
        // Of two parts that wait for one file the client starts one. And without a file that can be read nothing plays.
        const uint16_t index = skeleton.FindSequence(found.m_id);

        if (part.isRetried || index == SkeletonData::NONE || m_model->m_shared->GetKeysState(index) != ModelKeysState::Here) {
            return Course::Ended;
        }

        part.isRetried = true;
        this->Start(part);
        return Course::Goes;
    }

    part.isPlaying = true;

    if (const int32_t ahead = static_cast<int32_t>(playing.m_startTime - m_model->m_scene->m_time); ahead > 0) {
        // The client starts it a moment from now. A loop has no pose before its start.
        playing.m_startTime -= ahead;
        playing.m_endTime -= ahead;
    }

    if (part.animation.speed == 0.0f) {
        // The client itself forgets the start at that speed. An animation that stands for another by one pose has its own.
        if (found.m_mode == M2SequenceFallback::MODE_NORMAL) {
            this->Hold(bone, part.animation.start);
        }

        return Course::Quiet;
    }

    if (part.animation.isOnce) {
        playing.m_pickRandomVariation = 0;
    }

    return this->FollowPlaying(part.animation, bone);
}

StageModel::Course StageModel::FollowPlaying(const StageAnimation& animation, uint16_t bone) {
    const std::span<const ModelSequence> sequences = m_model->m_shared->Model().skeleton->sequences;
    const M2ModelBoneSeq& playing = m_model->m_bones[bone].sequence;
    const uint32_t now = m_model->m_scene->m_time;

    if (playing.m_sequenceIndex >= sequences.size()) {
        return Course::Ended;
    }

    const ModelSequence& sequence = sequences[playing.m_sequenceIndex];

    if ((sequence.flags & ModelSequence::F_NOT_LOOPING) || playing.m_speed == 0.0f) {
        // It stays at its end by itself.
        return static_cast<int32_t>(playing.m_endTime - now) <= 0 ? Course::Ended : Course::Goes;
    }

    if (!animation.isOnce) {
        return Course::Quiet;
    }

    const float played = static_cast<float>(static_cast<int32_t>(now - playing.m_startTime)) * std::fabs(playing.m_speed);

    if (played < static_cast<float>(sequence.duration)) {
        return Course::Goes;
    }

    // At its very end it would be at its start again.
    this->Hold(bone, playing.m_speed < 0.0f || !sequence.duration ? 0 : sequence.duration - 1);
    return Course::Ended;
}

void StageModel::Show(bool isShown) {
    const uint32_t flags = m_model->m_attachParent ? M2_FLAGS::M2_ATTACHED_DRAW_AND_PARTICLES_MASK : M2_FLAGS::M2_DRAW_ENABLED | M2_FLAGS::M2_PARTICLES_ENABLED;
    m_model->m_runtimeFlags = isShown ? m_model->m_runtimeFlags | flags : m_model->m_runtimeFlags & ~flags;
}

// ---- The stage

ModelStage::ModelStage(CSimpleModel& frame) : m_frame(&frame), m_scene(*frame.GetScene()) {
    frame.SetStage(this);
}

ModelStage::~ModelStage() {
    this->Leave();

    if (m_camera) {
        HandleClose(std::bit_cast<HOBJECT>(m_camera));
    }
}

void ModelStage::Leave() {
    m_isSeen = false;
    m_notices.clear();

    while (!m_models.empty()) {
        this->Erase(m_models.begin()->first);
    }

    if (CSimpleModel* const frame = std::exchange(m_frame, nullptr)) {
        frame->SetStage(nullptr);
    }
}

HCAMERA ModelStage::GetCamera() const {
    return m_isSeen ? m_camera : nullptr;
}

void ModelStage::SetFrameAlpha(float alpha) {
    m_frameAlpha = alpha;

    for (auto& [number, model] : m_models) {
        if (model.m_model) {
            model.m_model->SetFadeAlpha(this->AlphaOf(model.m_place));
        }
    }
}

float ModelStage::AlphaOf(const StagePlace& place) const {
    // What stands on another fades with it.
    return place.parent ? place.alpha : place.alpha * m_frameAlpha;
}

void ModelStage::SetCamera(const StageCamera& camera) {
    if (!m_camera) {
        m_camera = CameraCreate();
    }

    const HDATAMGR data = std::bit_cast<HDATAMGR>(m_camera);
    DataMgrSetCoord(data, CAMERA_POSITION, camera.position);
    DataMgrSetCoord(data, CAMERA_TARGET, camera.target);
    DataMgrSetFloat(data, CAMERA_FIELD_OF_VIEW, camera.fieldOfView);
    DataMgrSetFloat(data, CAMERA_NEAR_CLIP, camera.nearClip);
    DataMgrSetFloat(data, CAMERA_FAR_CLIP, camera.farClip);
    DataMgrSetFloat(data, CAMERA_ROLL, camera.roll);
    // The view rolls around where it looks only when the camera is told which way that is.
    DataMgrSetFloat(data, CAMERA_ROTATION, std::atan2(camera.target.y - camera.position.y, camera.target.x - camera.position.x));
}

StageModel* ModelStage::Find(uint64_t number) {
    const auto found = m_models.find(number);
    return found != m_models.end() && !found->second.m_leaving ? &found->second : nullptr;
}

StageModel* ModelStage::FindReady(uint64_t number) {
    StageModel* const model = this->Find(number);
    return model && model->m_state == StageModel::State::Ready ? model : nullptr;
}

bool ModelStage::Has(uint64_t number) {
    return this->Find(number) != nullptr;
}

StageModel& ModelStage::Add(uint64_t number, CM2Model* model) {
    if (model) {
        model->m_lightingCallback = &CSimpleModel::LightingCallback;
        model->m_lightingArg = m_frame;
        model->SetFadeAlpha(m_frameAlpha);
        model->SetWorldTransform(C44Matrix());
    }

    return m_models.emplace(std::piecewise_construct, std::forward_as_tuple(number), std::forward_as_tuple(model)).first->second;
}

StageModel& ModelStage::AddFile(uint64_t number, const char* file) {
    // Asked first: the scene shows a cube in place of a file that is not there.
    CM2Shared* const shared = m_scene.m_cache->CreateShared(file, 0);
    StageModel& added = this->Add(number, shared ? m_scene.CreateModel(file, 0) : nullptr);

    if (shared) {
        shared->Release();
    }

    return added;
}

bool ModelStage::AddDisplay(uint64_t number, uint32_t display, const CharacterOutfit* outfit) {
    const CreatureDisplayRow* const row = CreatureLooks::FindDisplay(static_cast<int32_t>(display));
    const CreatureModelRow* const body = row ? CreatureLooks::ModelOf(*row) : nullptr;

    if (!body) {
        return false;
    }

    StageModel& added = this->AddFile(number, body->modelName);

    if (CM2Model* const model = added.m_model) {
        // As a creature of the world.
        CCharacterComponent::ApplyMonsterGeosets(model, row);
        CCharacterComponent::ReplaceMonsterSkin(model, row, body);
        added.m_component = CharacterOutfits::DressDisplay(*model, *row, *body, outfit);
    }

    return true;
}

bool ModelStage::StandsOn(uint64_t number, uint64_t other) const {
    for (uint64_t at = number; at; at = m_models.at(at).m_place.parent) {
        if (at == other) {
            return true;
        }
    }

    return false;
}

bool ModelStage::Place(uint64_t number, const StagePlace& place) {
    StageModel& model = *this->Find(number);

    if (place.parent) {
        const StageModel* const parent = this->Find(place.parent);

        if (!parent || this->StandsOn(place.parent, number) || (parent->IsRead() && !parent->m_model->HasAttachment(place.point))) {
            return false;
        }
    }

    const bool isElsewhere = place.parent != model.m_place.parent || place.point != model.m_place.point;
    model.m_place = place;

    if (!model.m_model) {
        return true;
    }

    if (isElsewhere && model.m_model->m_attachParent) {
        model.m_model->DetachFromParent();
    }

    model.m_model->SetWorldTransform(place.matrix);
    model.m_model->SetFadeAlpha(this->AlphaOf(place));
    this->Join(model);
    return true;
}

void ModelStage::Join(StageModel& model) {
    // Not before it can be drawn: a model waits for all that hangs on it.
    if (!model.m_place.parent || model.m_state != StageModel::State::Ready || model.m_model->m_attachParent) {
        return;
    }

    const StageModel& parent = m_models.at(model.m_place.parent);

    if (parent.IsRead() && parent.m_model->HasAttachment(model.m_place.point)) {
        model.m_model->AttachToParent(parent.m_model, model.m_place.point, nullptr, 0);
    }
}

void ModelStage::ForgetPart(uint64_t number, StageModel& model, uint32_t keyBone) {
    std::erase_if(m_notices, [&](const StageNotice& notice) { return notice.model == number && notice.what == StageNotice::What::Ended && model.IsSamePart(notice.keyBone, keyBone); });
    std::erase_if(model.m_parts, [&](const StageModel::Part& part) { return model.IsSamePart(part.animation.keyBone, keyBone); });
}

bool ModelStage::Animate(uint64_t number, const StageAnimation& animation) {
    StageModel& model = *this->Find(number);

    if (model.IsRead() && !model.HasPart(animation.keyBone)) {
        return false;
    }

    this->ForgetPart(number, model, animation.keyBone);
    model.m_parts.push_back({ animation });

    if (model.IsRead()) {
        model.Start(model.m_parts.back());
    }

    return true;
}

bool ModelStage::Release(uint64_t number, uint32_t keyBone, bool isBlended) {
    StageModel& model = *this->Find(number);

    // The whole has nothing it could do again.
    if (model.IsRead() && (!model.HasPart(keyBone) || model.IsSamePart(keyBone, M2_KEY_BONE_NONE))) {
        return false;
    }

    this->ForgetPart(number, model, keyBone);

    if (model.IsRead()) {
        model.m_model->UnsetBoneSequence(keyBone, isBlended, 1);
    }

    return true;
}

void ModelStage::Remove(uint64_t number, bool letEnd) {
    const StageModel* const model = this->FindReady(number);

    if (!letEnd || !model || !this->IsSeen(*model)) {
        this->Erase(number);
        return;
    }

    std::vector<uint64_t> unread;

    for (auto& [other, standing] : m_models) {
        if (standing.m_leaving || !this->StandsOn(other, number)) {
            continue;
        }

        if (standing.m_state == StageModel::State::Ready) {
            standing.m_leaving = 0;
        } else {
            unread.push_back(other);
        }
    }

    for (const uint64_t other : unread) {
        this->Erase(other);
    }

    StopEmitters(*model->m_model);
}

void ModelStage::Erase(uint64_t number) {
    std::vector<uint64_t> standing;

    for (const auto& [other, model] : m_models) {
        if (model.m_place.parent == number) {
            standing.push_back(other);
        }
    }

    for (const uint64_t other : standing) {
        this->Erase(other);
    }

    m_models.erase(number);
}

void ModelStage::EraseGone(uint32_t milliseconds) {
    std::vector<uint64_t> gone;

    for (auto& [number, model] : m_models) {
        if (!model.m_leaving) {
            continue;
        }

        *model.m_leaving += milliseconds;
        const bool goesWithParent = model.m_place.parent && m_models.at(model.m_place.parent).m_leaving;

        if (!goesWithParent && (*model.m_leaving > LONGEST_LEAVE_MS || !this->IsSeen(model) || !HasLiveEmitters(*model.m_model))) {
            gone.push_back(number);
        }
    }

    for (const uint64_t number : gone) {
        this->Erase(number);
    }
}

void ModelStage::EraseLeaving() {
    const auto isLeaving = [](const auto& entry) { return entry.second.m_leaving.has_value(); };

    for (auto found = std::ranges::find_if(m_models, isLeaving); found != m_models.end(); found = std::ranges::find_if(m_models, isLeaving)) {
        this->Erase(found->first);
    }
}

void ModelStage::ReadModel(uint64_t number, StageModel& model) {
    using enum StageModel::State;

    if (model.m_state == Coming) {
        if (!model.m_model || model.m_model->m_shared->GetLoadState() == ModelLoadState::Refused) {
            model.m_state = Never;
            m_notices.push_back({ number, StageNotice::What::Never, M2_KEY_BONE_NONE });
            return;
        }

        if (!model.m_model->IsLoaded(0, 0)) {
            return;
        }

        model.m_state = Read;

        for (const StageModel::Part& part : std::exchange(model.m_parts, {})) {
            // Only now it is known which of them are one part: the last one given counts.
            if (model.HasPart(part.animation.keyBone)) {
                this->ForgetPart(number, model, part.animation.keyBone);
                model.m_parts.push_back(part);
            }
        }

        for (const StageModel::Part& part : model.m_parts) {
            model.Start(part);
        }
    }

    if (model.m_state == Read && model.m_model->IsDrawable(0, 1) && model.IsDressed()) {
        model.m_state = Ready;
        m_notices.push_back({ number, StageNotice::What::Ready, M2_KEY_BONE_NONE });
    }
}

void ModelStage::Update() {
    if (!m_frame) {
        return;
    }

    for (auto& [number, model] : m_models) {
        this->ReadModel(number, model);
    }

    if (!this->IsShown()) {
        // No time passes there: its particles would never end.
        this->EraseLeaving();
    }
}

std::optional<StageNotice> ModelStage::TakeNotice() {
    if (m_notices.empty()) {
        return std::nullopt;
    }

    const StageNotice notice = m_notices.front();
    m_notices.pop_front();
    return notice;
}

bool ModelStage::IsShown() const {
    return m_frame && m_frame->IsVisible() && !m_frame->m_model;
}

bool ModelStage::IsSeen(const StageModel& model) const {
    if (!m_isSeen || !this->IsShown()) {
        return false;
    }

    for (const StageModel* at = &model;; at = &m_models.at(at->m_place.parent)) {
        if (at->m_state != StageModel::State::Ready || at->m_place.isHidden || (at->m_place.parent && !at->m_model->m_attachParent)) {
            return false;
        }

        if (!at->m_place.parent) {
            return true;
        }
    }
}

void ModelStage::Prepare(StageModel& model) {
    if (model.m_state != StageModel::State::Ready) {
        return;
    }

    this->Join(model);
    const bool isShown = m_camera && !model.m_place.isHidden && model.IsDressed();
    model.Show(isShown);

    // What hangs on another is animated with it, and what waits for its parent is nowhere yet.
    const bool isAnimated = isShown && !model.m_place.parent;
    model.m_model->SetAnimating(isAnimated);
    m_isSeen = m_isSeen || isAnimated;
}

void ModelStage::Rest() {
    m_isSeen = false;

    for (auto& [number, model] : m_models) {
        if (model.m_state == StageModel::State::Ready) {
            model.Show(false);
            model.m_model->SetAnimating(0);
        }
    }
}

void ModelStage::Advance(uint32_t milliseconds) {
    m_isSeen = false;

    for (auto& [number, model] : m_models) {
        this->Prepare(model);
    }

    m_scene.AdvanceTime(milliseconds);

    // After the time moved and before the bones do: what is held at its end never shows its start again.
    for (auto& [number, model] : m_models) {
        this->FollowParts(number, model);
    }

    this->EraseGone(milliseconds);
}

void ModelStage::FollowParts(uint64_t number, StageModel& model) {
    if (!model.IsRead()) {
        return;
    }

    std::erase_if(model.m_parts, [&](StageModel::Part& part) {
        const StageModel::Course course = model.Follow(part);

        if (course == StageModel::Course::Ended && !model.m_leaving) {
            m_notices.push_back({ number, StageNotice::What::Ended, part.animation.keyBone });
        }

        return course != StageModel::Course::Goes;
    });
}

// ---- What is asked of a model

bool ModelStage::Pose(StageModel& model) {
    this->Join(model);
    CM2Model* root = model.m_model;

    if (model.m_place.parent && !root->m_attachParent) {
        return false;
    }

    while (root->m_attachParent) {
        root = root->m_attachParent;
    }

    // An animation given since the last picture has not found its pose yet.
    for (auto& [number, other] : m_models) {
        this->FollowParts(number, other);
    }

    ForgetPose(*root);
    model.m_model->Animate();
    return true;
}

std::optional<StageCamera> ModelStage::CameraOf(uint64_t number, uint32_t index) {
    StageModel* const model = this->FindReady(number);

    if (!model || index >= model->m_model->m_shared->Model().cameras.size() || !model->m_model->m_cameras[index].m_camera || !this->Pose(*model)) {
        return std::nullopt;
    }

    const ModelCamera& file = model->m_model->m_shared->Model().cameras[index];
    const M2ModelCamera& now = model->m_model->m_cameras[index];
    const C44Matrix toStage = model->m_model->m_matrixF4 * m_scene.m_viewInv;
    StageCamera camera;
    camera.position = (now.m_positionTrack.m_currentValue + file.positionBase) * toStage;
    camera.target = (now.m_targetTrack.m_currentValue + file.targetPositionBase) * toStage;
    camera.roll = now.m_rollTrack.m_currentValue;
    camera.fieldOfView = file.fieldOfViewTrack.sequences.empty() ? file.fieldOfView : now.m_fieldOfViewTrack.m_currentValue;
    camera.nearClip = file.nearClip;
    camera.farClip = file.farClip;
    return camera;
}

std::optional<StagePoint> ModelStage::PointOf(uint64_t number, uint32_t point) {
    StageModel* const model = this->FindReady(number);

    if (!model || !model->m_model->HasAttachment(point) || !this->Pose(*model)) {
        return std::nullopt;
    }

    const C44Matrix matrix = model->m_model->GetAttachmentWorldTransform(point);
    const std::optional<C3Vector> forward = Direction(matrix.a0, matrix.a1, matrix.a2);
    const std::optional<C3Vector> up = Direction(matrix.c0, matrix.c1, matrix.c2);

    if (!forward || !up || !std::isfinite(matrix.d0 + matrix.d1 + matrix.d2)) {
        return std::nullopt;
    }

    return StagePoint{ C3Vector(matrix.d0, matrix.d1, matrix.d2), *forward, *up };
}

std::optional<uint32_t> ModelStage::LengthOf(uint64_t number, uint16_t animation, uint32_t variation) {
    const StageModel* const model = this->FindReady(number);
    const uint16_t index = model ? model->m_model->FindSequenceIndex(animation, variation == M2_RANDOM_VARIATION ? 0 : static_cast<int32_t>(variation)) : SkeletonData::NONE;
    return index == SkeletonData::NONE ? std::nullopt : std::optional(model->m_model->m_shared->Model().skeleton->sequences[index].duration);
}

bool ModelStage::HasBone(uint64_t number, uint32_t keyBone) {
    const StageModel* const model = this->FindReady(number);
    return model && model->m_model->HasBone(keyBone);
}
