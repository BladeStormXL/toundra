#include "game/ui/model-frames/ModelStage.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <span>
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
#include "game/entities/units/Types.h"
#include "game/ui/character-select/CharacterCreation.h"
#include "game/ui/character-select/CharacterSelection.h"
#include "game/ui/character-select/CSimpleModelFFX.h"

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
    if (this->IsOfClient()) {
        return;
    }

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

    if (this->IsOfClient() && std::ranges::find(m_animated, animation.keyBone) == m_animated.end()) {
        m_animated.push_back(animation.keyBone);
    }
}

void StageModel::GiveBackAnimations() {
    // A part goes on with the bone above it. One without, as that of the whole, is given what the whole does, both from now on.
    const auto parts = std::ranges::partition(m_animated, [this](uint32_t keyBone) { return !m_model->BoneHasParent(keyBone); });

    if (parts.begin() != m_animated.begin()) {
        m_model->SetBoneSequence(M2_KEY_BONE_NONE, ANIM_STAND, 0, 0, 1.0f, 1, 1);
    }

    for (const uint32_t keyBone : std::span(m_animated.begin(), parts.begin())) {
        if (!this->IsSamePart(keyBone, M2_KEY_BONE_NONE)) {
            m_model->SetBoneSequence(keyBone, ANIM_STAND, 0, 0, 1.0f, 1, 1);
        }
    }

    for (const uint32_t keyBone : parts) {
        m_model->UnsetBoneSequence(keyBone, 0, 1);
    }

    m_animated.clear();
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

ModelStage::ModelStage(CSimpleModelFFX& frame, uint64_t background, uint64_t character) : m_frame(&frame), m_scene(*frame.GetScene()), m_background(background), m_character(character) {
    m_models.try_emplace(background, ClientModel::Background);
    StageModel& standing = m_models.try_emplace(character, ClientModel::Character).first->second;
    standing.m_place = this->CharacterPlace();
    standing.m_isPlaced = true;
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
    this->GiveBack();

    while (!m_models.empty()) {
        this->Erase(m_models.begin()->first);
    }

    m_notices.clear();

    if (CSimpleModel* const frame = std::exchange(m_frame, nullptr)) {
        frame->SetStage(nullptr);
    }
}

HCAMERA ModelStage::GetCamera() const {
    return m_isSeen || this->IsWithModel() ? m_camera : nullptr;
}

void ModelStage::SetFrameAlpha(float alpha) {
    m_frameAlpha = alpha;

    for (auto& [number, model] : m_models) {
        if (model.m_model) {
            model.m_model->SetFadeAlpha(this->AlphaOf(model));
        }
    }
}

bool ModelStage::IsRoot(const StageModel& model) const {
    if (!model.m_place.parent) {
        return true;
    }

    const StageModel& parent = m_models.at(model.m_place.parent);
    return model.m_client == ClientModel::Character && parent.m_client == ClientModel::Background && parent.IsRead() && !parent.m_model->HasAttachment(model.m_place.point);
}

float ModelStage::AlphaOf(const StageModel& model) const {
    // What stands on another fades with it.
    return this->IsRoot(model) ? model.m_place.alpha * m_frameAlpha : model.m_place.alpha;
}

C44Matrix ModelStage::MatrixOf(const StageModel& model) const {
    const C44Matrix& given = model.m_place.matrix;

    if (model.m_client != ClientModel::Character) {
        return given;
    }

    // The scripts of the screen turn it further.
    C44Matrix turn;
    turn.RotateAroundZ(CCharacterCreation::m_charFacing);
    C44Matrix turned = given * turn;
    turned.d0 = given.d0;
    turned.d1 = given.d1;
    turned.d2 = given.d2;
    return turned;
}

bool ModelStage::SetBlur(std::span<const uint64_t> behind, float strength) {
    if (!std::ranges::all_of(behind, [this](uint64_t number) { return this->Has(number); })) {
        return false;
    }

    m_blur = strength;

    for (auto& [number, model] : m_models) {
        // One that leaves cannot be named any more: it stays as it was.
        if (model.m_leaving) {
            continue;
        }

        model.m_isInBack = std::ranges::find(behind, number) != behind.end();
    }

    return true;
}

float ModelStage::GetBlur() const {
    return std::ranges::any_of(m_models, [](const auto& entry) { return entry.second.m_isInBack; }) ? m_blur : 0.0f;
}

bool ModelStage::IsInBack(const CM2Model& model) const {
    // What a model wears hangs on it without a number of its own.
    for (const CM2Model* at = &model; at; at = at->m_attachParent) {
        const auto found = std::ranges::find_if(m_models, [at](const auto& entry) { return entry.second.m_model == at; });

        if (found != m_models.end()) {
            return found->second.m_isInBack;
        }
    }

    return false;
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

size_t ModelStage::GetCount() const {
    return static_cast<size_t>(std::ranges::count_if(m_models, [](const auto& entry) { return !entry.second.IsOfClient(); }));
}

bool ModelStage::Has(uint64_t number) {
    const StageModel* const model = this->Find(number);
    return model && (!model->IsOfClient() || model->m_isAsked);
}

StageModel& ModelStage::Add(uint64_t number, CM2Model* model) {
    if (model) {
        if (this->IsWithModel()) {
            // As the character that is made there.
            model->m_lightingCallback = &CCharacterSelection::GenericLightingCallback;
            model->m_lightingArg = static_cast<CSimpleModelFFX*>(m_frame)->m_lightArray2;
        } else {
            model->m_lightingCallback = &CSimpleModel::LightingCallback;
            model->m_lightingArg = m_frame;
        }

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
    added.m_display = display;

    if (outfit) {
        added.m_outfit = *outfit;
    }

    if (added.m_model) {
        this->DressDisplay(added, *row, *body);
    }

    return true;
}

void ModelStage::DressDisplay(StageModel& model, const CreatureDisplayRow& row, const CreatureModelRow& body) {
    // As a creature of the world.
    CCharacterComponent::ApplyMonsterGeosets(model.m_model, &row);
    CCharacterComponent::ReplaceMonsterSkin(model.m_model, &row, &body);
    model.m_component = CharacterOutfits::DressDisplay(*model.m_model, row, body, model.m_outfit ? &*model.m_outfit : nullptr);
}

bool ModelStage::Wear(uint64_t number, const CharacterClothes* clothes) {
    StageModel& model = *this->Find(number);

    if (model.m_client == ClientModel::Character) {
        // Those it is made with again wait there.
        CCharacterCreation::SetClothes(clothes);
        return true;
    }

    if (!model.m_component) {
        return false;
    }

    if (clothes) {
        CharacterOutfits::Wear(model.m_component, *clothes);
        return true;
    }

    const CreatureDisplayRow* const row = CreatureLooks::FindDisplay(static_cast<int32_t>(model.m_display));
    const CreatureModelRow* const body = row ? CreatureLooks::ModelOf(*row) : nullptr;

    if (!body) {
        return false;
    }

    CharacterOutfits::TakeOff(model.m_component);
    CharacterOutfits::EmptyHands(*model.m_model);
    this->DressDisplay(model, *row, *body);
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

        if (!parent || model.m_client == ClientModel::Background || this->StandsOn(place.parent, number)) {
            return false;
        }

        // The character stands in the middle of a background without that point.
        const bool needsPoint = model.m_client != ClientModel::Character || parent->m_client != ClientModel::Background;

        if (needsPoint && parent->IsRead() && !parent->m_model->HasAttachment(place.point)) {
            return false;
        }
    }

    model.m_place = place;
    model.m_isPlaced = true;
    this->Settle(model);
    this->Join(model);
    return true;
}

bool ModelStage::HangsRight(const StageModel& model) const {
    if (this->IsRoot(model)) {
        return !model.m_model->m_attachParent;
    }

    return model.m_model->m_attachParent == m_models.at(model.m_place.parent).m_model && model.m_model->m_attachmentId == model.m_place.point;
}

void ModelStage::Settle(StageModel& model) {
    if (!model.m_model || !model.m_isPlaced) {
        return;
    }

    if (model.m_model->m_attachParent && !this->HangsRight(model)) {
        model.m_model->DetachFromParent();
    }

    model.m_model->SetWorldTransform(this->MatrixOf(model));
    model.m_model->SetFadeAlpha(this->AlphaOf(model));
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

void ModelStage::KeepCharacter(uint64_t number) {
    if (StageModel* const character = number != m_character ? this->Find(m_character) : nullptr; character && this->StandsOn(m_character, number)) {
        character->m_place = this->CharacterPlace();
        this->Settle(*character);
        this->Join(*character);
    }
}

bool ModelStage::Remove(uint64_t number, bool letEnd) {
    StageModel& removed = *this->Find(number);

    if (removed.IsOfClient()) {
        return false;
    }

    removed.m_isAwaited = letEnd;
    this->KeepCharacter(number);
    const StageModel* const model = this->FindReady(number);

    if (!letEnd || !model || !this->IsSeen(*model)) {
        this->Erase(number);
        return true;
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
    return true;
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

    if (m_models.at(number).m_isAwaited) {
        m_notices.push_back({ number, StageNotice::What::Gone, M2_KEY_BONE_NONE });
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
        if (!model.m_model && model.IsOfClient()) {
            return;
        }

        if (!model.m_model || model.m_model->m_shared->GetLoadState() == ModelLoadState::Refused) {
            model.m_state = Never;
            this->Tell(number, model, StageNotice::What::Never, M2_KEY_BONE_NONE);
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

    // What stands on the background is not waited for: the client hangs its character there before it is read.
    if (model.m_state == Read && model.m_model->IsDrawable(0, model.m_client != ClientModel::Background) && model.IsDressed()) {
        model.m_state = Ready;
        this->Tell(number, model, StageNotice::What::Ready, M2_KEY_BONE_NONE);
    }
}

void ModelStage::Tell(uint64_t number, const StageModel& model, StageNotice::What what, uint32_t keyBone) {
    if (!model.IsOfClient() || model.m_isAsked) {
        m_notices.push_back({ number, what, keyBone });
    }
}

void ModelStage::Update() {
    if (!m_frame) {
        return;
    }

    this->FindClientModels();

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
    return m_frame && m_frame->IsVisible() && (this->IsWithModel() || !m_frame->m_model);
}

bool ModelStage::IsSeen(const StageModel& model) const {
    if (!m_isSeen || !this->IsShown()) {
        return false;
    }

    for (const StageModel* at = &model;; at = &m_models.at(at->m_place.parent)) {
        if (at->m_state != StageModel::State::Ready || at->m_place.isHidden) {
            return false;
        }

        if (this->IsRoot(*at)) {
            return true;
        }

        if (!at->m_model->m_attachParent) {
            return false;
        }
    }
}

void ModelStage::PrepareModel(StageModel& model) {
    if (model.IsOfClient()) {
        this->Settle(model);

        // The client draws it as soon as it can be, and has hung it on its background by then.
        if (!model.IsRead()) {
            return;
        }
    } else if (model.m_state != StageModel::State::Ready) {
        return;
    }

    this->Join(model);
    const bool isShown = (m_camera || this->IsWithModel()) && !model.m_place.isHidden && (model.IsOfClient() || model.IsDressed());
    model.Show(isShown);

    // What hangs on another is animated with it, and what waits for its parent is nowhere yet.
    const bool isAnimated = isShown && this->IsRoot(model);
    model.m_model->SetAnimating(isAnimated);
    m_isSeen = m_isSeen || isAnimated;
}

void ModelStage::Rest() {
    m_isSeen = false;

    for (auto& [number, model] : m_models) {
        if (!model.IsOfClient() && model.m_state == StageModel::State::Ready) {
            model.Show(false);
            model.m_model->SetAnimating(0);
        }
    }
}

void ModelStage::Prepare() {
    m_isSeen = false;
    this->FindClientModels();

    // One the client made again has what the last one had before anybody sees it.
    for (const uint64_t number : { m_background, m_character }) {
        if (StageModel* const model = this->Find(number)) {
            this->ReadModel(number, *model);
        }
    }

    for (auto& [number, model] : m_models) {
        this->PrepareModel(model);
    }
}

void ModelStage::Follow(uint32_t milliseconds) {
    // Before the bones move: what is held at its end never shows its start again.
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

// ---- The models of the client

StagePlace ModelStage::CharacterPlace() const {
    return { .parent = m_background, .point = MODEL_ATTACHMENT_ID::ATTACH_SHIELD };
}

std::optional<uint64_t> ModelStage::AskFor(ClientModel client) {
    for (auto& [number, model] : m_models) {
        if (!model.IsOfClient() || model.m_client != client) {
            continue;
        }

        if (!std::exchange(model.m_isAsked, true)) {
            if (model.m_state == StageModel::State::Ready) {
                this->Tell(number, model, StageNotice::What::Ready, M2_KEY_BONE_NONE);
            } else if (model.m_state == StageModel::State::Never) {
                this->Tell(number, model, StageNotice::What::Never, M2_KEY_BONE_NONE);
            }
        }

        return number;
    }

    return std::nullopt;
}

void ModelStage::FindClientModels() {
    if (StageModel* const background = this->Find(m_background); background && !background->m_model) {
        background->m_model = m_frame->m_model;
    }

    CCharacterComponent* const made = CCharacterCreation::m_character;

    if (StageModel* const character = this->Find(m_character); character && !character->m_model && made && made->m_data.model2) {
        character->m_model = made->m_data.model2;
        character->m_component = made;
    }
}

void ModelStage::LoseModel(CM2Model& model) {
    for (const uint64_t number : { m_background, m_character }) {
        if (StageModel* const lost = this->Find(number); lost && lost->m_model == &model) {
            this->LoseClientModel(number, *lost);
        }
    }
}

void ModelStage::LoseClientModel(uint64_t number, StageModel& model) {
    for (auto& [other, standing] : m_models) {
        if (standing.m_model && standing.m_model->m_attachParent == model.m_model) {
            standing.m_model->DetachFromParent();
        }
    }

    if (model.m_model->m_attachParent) {
        model.m_model->DetachFromParent();
    }

    model.m_model = nullptr;
    model.m_component = nullptr;
    model.m_state = StageModel::State::Coming;
    model.m_parts.clear();
    model.m_animated.clear();
    std::erase_if(m_notices, [number](const StageNotice& notice) { return notice.model == number; });
}

void ModelStage::GiveBack() {
    StageModel* const background = this->Find(m_background);
    StageModel* const character = this->Find(m_character);

    if (!background || !character) {
        return;
    }

    background->m_place = {};
    background->m_isPlaced = false; // the frame puts it back before each picture
    character->m_place = this->CharacterPlace();
    this->Settle(*character);

    if (character->m_model && !character->m_model->m_attachParent) {
        character->m_model->SetAnimating(0);

        if (background->m_model) {
            character->m_model->AttachToParent(background->m_model, MODEL_ATTACHMENT_ID::ATTACH_SHIELD, nullptr, 0);
        }
    }

    for (StageModel* const model : { background, character }) {
        if (model->m_model) {
            model->m_model->SetFadeAlpha(this->AlphaOf(*model));
        }

        if (model->IsRead()) {
            model->Show(true);
            model->GiveBackAnimations();
        }
    }

    CCharacterCreation::SetClothes(nullptr);
}

// ---- What is asked of a model

bool ModelStage::Hang(StageModel& model) {
    if (this->IsRoot(model)) {
        return true;
    }

    if (!this->Hang(m_models.at(model.m_place.parent))) {
        return false;
    }

    this->Join(model);
    return model.m_model && model.m_model->m_attachParent;
}

bool ModelStage::Pose(StageModel& model) {
    if (StageModel* const character = this->Find(m_character); character && character->IsRead()) {
        // The client may have turned it since the last picture, or made it again.
        this->Settle(*character);
        this->Join(*character);
    }

    if (!this->Hang(model)) {
        return false;
    }

    CM2Model* root = model.m_model;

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

    return StagePoint{ C3Vector(matrix.d0, matrix.d1, matrix.d2), *forward, *up, std::hypot(matrix.a0, matrix.a1, matrix.a2) };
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
