#include "engine/models/PlayedAnimation.h"
#include <cmath>
#include <span>
#include "engine/models/M2Scene.h"
#include "engine/models/M2Shared.h"
#include "engine/models/data/ModelData.h"

/// Has a bone stay in the pose its sequence has at `time`.
static void Hold(CM2Model& model, uint16_t bone, uint32_t time) {
    M2ModelBoneSeq& sequence = model.m_bones[bone].sequence;
    sequence.m_startTime = sequence.m_endTime = model.m_scene->m_time;
    sequence.m_startOffset = time;
    sequence.m_speed = sequence.m_invSpeed = 0.0f;
    sequence.m_finished = 1;
    sequence.m_pickRandomVariation = 0;
}

void PlayedAnimation::Start(CM2Model& model, bool isSeen) const {
    const bool isBlended = m_animation.isBlended && isSeen;
    const uint16_t bone = model.FindBone(m_animation.keyBone);

    if (isBlended && bone < model.GetBoneCount()) {
        // A sequence that is over would not go over into itself.
        model.m_bones[bone].sequence.m_finished = 0;
    }

    model.SetBoneSequence(m_animation.keyBone, m_animation.id, m_animation.variation, m_animation.start, m_animation.speed, isBlended, 1);
}

PlayedAnimation::Course PlayedAnimation::Follow(CM2Model& model, bool isSeen) {
    const uint16_t bone = model.FindBone(m_animation.keyBone);

    if (bone >= model.GetBoneCount() || model.m_shared->Model().skeleton->sequences.empty()) {
        return Course::Ended;
    }

    return m_isPlaying ? this->FollowPlaying(model, bone) : this->FollowStart(model, bone, isSeen);
}

PlayedAnimation::Course PlayedAnimation::FollowStart(CM2Model& model, uint16_t bone, bool isSeen) {
    if (model.HasDeferredSequence(bone, true)) {
        return Course::Goes;
    }

    const SkeletonData& skeleton = *model.m_shared->Model().skeleton;
    M2ModelBoneSeq& playing = model.m_bones[bone].sequence;
    M2SequenceFallback found;
    model.SequenceFallbackById(&found, m_animation.id);

    if (playing.m_sequenceIndex >= skeleton.sequences.size() || skeleton.sequences[playing.m_sequenceIndex].id != found.m_id) {
        // Of two parts that wait for one file the client starts one. And without a file that can be read nothing plays.
        const uint16_t index = skeleton.FindSequence(found.m_id);

        if (m_isRetried || index == SkeletonData::NONE || model.m_shared->GetKeysState(index) != ModelKeysState::Here) {
            return Course::Ended;
        }

        m_isRetried = true;
        this->Start(model, isSeen);
        return Course::Goes;
    }

    m_isPlaying = true;

    if (const int32_t ahead = static_cast<int32_t>(playing.m_startTime - model.m_scene->m_time); ahead > 0) {
        // The client starts it a moment from now. A loop has no pose before its start.
        playing.m_startTime -= ahead;
        playing.m_endTime -= ahead;
    }

    if (m_animation.speed == 0.0f) {
        // The client itself forgets the start at that speed. An animation that stands for another by one pose has its own.
        if (found.m_mode == M2SequenceFallback::MODE_NORMAL) {
            Hold(model, bone, m_animation.start);
        }

        return Course::Quiet;
    }

    if (m_animation.isOnce) {
        playing.m_pickRandomVariation = 0;
    }

    return this->FollowPlaying(model, bone);
}

PlayedAnimation::Course PlayedAnimation::FollowPlaying(CM2Model& model, uint16_t bone) const {
    const std::span<const ModelSequence> sequences = model.m_shared->Model().skeleton->sequences;
    const M2ModelBoneSeq& playing = model.m_bones[bone].sequence;
    const uint32_t now = model.m_scene->m_time;

    if (playing.m_sequenceIndex >= sequences.size()) {
        return Course::Ended;
    }

    const ModelSequence& sequence = sequences[playing.m_sequenceIndex];

    if ((sequence.flags & ModelSequence::F_NOT_LOOPING) || playing.m_speed == 0.0f) {
        // It stays at its end by itself.
        return static_cast<int32_t>(playing.m_endTime - now) <= 0 ? Course::Ended : Course::Goes;
    }

    if (!m_animation.isOnce) {
        return Course::Quiet;
    }

    const float played = static_cast<float>(static_cast<int32_t>(now - playing.m_startTime)) * std::fabs(playing.m_speed);

    if (played < static_cast<float>(sequence.duration)) {
        return Course::Goes;
    }

    // At its very end it would be at its start again.
    Hold(model, bone, playing.m_speed < 0.0f || !sequence.duration ? 0 : sequence.duration - 1);
    return Course::Ended;
}
