#pragma once

#include <cstdint>
#include "engine/models/M2Model.h"

/// An animation given to a model, or to the part of it a key bone moves.
struct ModelAnimation {
    uint32_t keyBone = M2_KEY_BONE_NONE; // M2_KEY_BONE_NONE for the whole
    uint16_t id = 0;
    uint32_t variation = 0; // M2_RANDOM_VARIATION for any
    uint32_t start = 0; // in ms at speed 1
    float speed = 1.0f; // 0: the pose at `start`
    bool isBlended = false;
    bool isOnce = false;
};

/// One that a model was given, followed to its end. The model is read.
class PlayedAnimation {
    public:
    /// What is left to do for it.
    enum class Course { Goes, Quiet, Ended };

    PlayedAnimation(const ModelAnimation& animation) : m_animation(animation) {
    }

    const ModelAnimation& Get() const {
        return m_animation;
    }

    /// @param isSeen  somebody has seen the model: nothing goes over into the first pose anybody sees
    void Start(CM2Model& model, bool isSeen) const;
    /// To be asked after the time of the scene moved, until it is quiet or has ended.
    Course Follow(CM2Model& model, bool isSeen);

    private:
    Course FollowStart(CM2Model& model, uint16_t bone, bool isSeen);
    Course FollowPlaying(CM2Model& model, uint16_t bone) const;

    ModelAnimation m_animation;
    /// It plays: its file, where it is apart, is read.
    bool m_isPlaying = false;
    /// It was asked for twice: a file that is not there is not asked for again.
    bool m_isRetried = false;
};
