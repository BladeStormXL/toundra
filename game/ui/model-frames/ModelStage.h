#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <vector>
#include "engine/math/C3Vector.h"
#include "engine/math/C44Matrix.h"
#include "engine/ui/widgets/CSimpleModel.h"

class CCharacterComponent;
class CM2Model;
class CM2Scene;
struct CharacterOutfit;

/// Where the eye of a stage is, in the units of its models.
struct StageCamera {
    C3Vector position;
    C3Vector target;
    float roll = 0.0f;
    float fieldOfView = 0.0f; // of the diagonal of the picture, in radians
    float nearClip = 0.0f;
    float farClip = 0.0f;
};

/// Where a model stands: in the stage, or on a point of another model of it.
struct StagePlace {
    uint64_t parent = 0; // 0: the stage
    uint32_t point = 0; // MODEL_ATTACHMENT_ID
    C44Matrix matrix;
    float alpha = 1.0f;
    bool isHidden = false;
};

/// An animation given to a model, or to the part of it a key bone moves.
struct StageAnimation {
    uint32_t keyBone = 0; // M2_KEY_BONE_NONE for the whole
    uint16_t id = 0;
    uint32_t variation = 0; // M2_RANDOM_VARIATION for any
    uint32_t start = 0; // in ms at speed 1
    float speed = 1.0f; // 0: the pose at `start`
    bool isBlended = false;
    bool isOnce = false;
};

/// A point of a model, in the stage.
struct StagePoint {
    C3Vector position;
    C3Vector forward;
    C3Vector up;
};

/// What becomes of a model, for who put it on the stage.
struct StageNotice {
    enum class What { Ready, Never, Ended };

    uint64_t model;
    What what;
    uint32_t keyBone; // of what ended
};

/// A model of a stage. It holds the model and what dresses it.
class StageModel {
    public:
    /// Takes one reference to the model; null for a file that is not there.
    explicit StageModel(CM2Model* model) : m_model(model) {
    }

    StageModel(const StageModel&) = delete;
    StageModel& operator=(const StageModel&) = delete;
    ~StageModel();

    private:
    friend class ModelStage;

    enum class State { Coming, Read, Ready, Never };

    struct Part {
        StageAnimation animation;
        /// It plays: its file, where it is apart, is read.
        bool isPlaying = false;
        /// It was asked for twice: a file that is not there is not asked for again.
        bool isRetried = false;
    };

    bool IsRead() const {
        return m_state == State::Read || m_state == State::Ready;
    }

    /// All it wears is there. To be asked before each picture, as it prepares what is still to be.
    bool IsDressed();
    bool HasPart(uint32_t keyBone) const;
    /// Two key bones may lie on one bone, and that of the whole is a key bone too. Known once the model is read.
    bool IsSamePart(uint32_t keyBone, uint32_t other) const;
    void Start(const Part& part);
    /// What is left to do for a part.
    enum class Course { Goes, Quiet, Ended };

    /// Follows a part to its end. After the time of the scene moved.
    Course Follow(Part& part);
    Course FollowStart(Part& part, uint16_t bone);
    Course FollowPlaying(const StageAnimation& animation, uint16_t bone);
    /// Has a bone stay in the pose its sequence has at `time`.
    void Hold(uint16_t bone, uint32_t time);
    void Show(bool isShown);

    CM2Model* const m_model;
    /// What dresses it, if anything does.
    CCharacterComponent* m_component = nullptr;
    State m_state = State::Coming;
    StagePlace m_place;
    /// The animations to start once the model is read, and then those to follow.
    std::vector<Part> m_parts;
    /// Taken off: it stays until its particles are gone, for so many milliseconds at most.
    std::optional<uint32_t> m_leaving;
};

/**
 * Models that stand together in a frame that has none of its own: one depth, one camera, the light and the fog of the frame.
 * They are models of the scene of the frame, which draws them as any other. Numbers name them, given by who adds them.
 *
 * Nothing of it runs a script.
 */
class ModelStage : public CSimpleModelStage {
    public:
    /// The frame shows the stage from here on.
    explicit ModelStage(CSimpleModel& frame);
    ModelStage(const ModelStage&) = delete;
    ModelStage& operator=(const ModelStage&) = delete;
    ~ModelStage() override;

    HCAMERA GetCamera() const override;
    void Advance(uint32_t milliseconds) override;
    void Rest() override;
    void SetFrameAlpha(float alpha) override;
    void Leave() override;

    /// False once the frame is destroyed: the stage is empty and stays so.
    bool HasFrame() const {
        return m_frame != nullptr;
    }

    /// Those that leave included.
    size_t GetCount() const {
        return m_models.size();
    }

    bool Has(uint64_t number);
    void SetCamera(const StageCamera& camera);
    StageModel& AddFile(uint64_t number, const char* file);
    /// @param outfit   the clothes in place of those the display has of its own, or null
    /// @return         false for a display no file has
    bool AddDisplay(uint64_t number, uint32_t display, const CharacterOutfit* outfit);
    /// False, and nothing changes: the parent is not of this stage, stands itself on the model, or is read and lacks the point.
    bool Place(uint64_t number, const StagePlace& place);
    /// False, and nothing changes, for a model that is read and has no such bone.
    bool Animate(uint64_t number, const StageAnimation& animation);
    /// The part does what the body does again. As Animate.
    bool Release(uint64_t number, uint32_t keyBone, bool isBlended);
    /// @param letEnd   its particles go first, where they are seen
    void Remove(uint64_t number, bool letEnd);
    /// Between two frames: what can be drawn from now on.
    void Update();

    size_t GetNoticeCount() const {
        return m_notices.size();
    }

    /// The oldest notice, which is there no more. One that waits is dropped when its part is given another animation.
    std::optional<StageNotice> TakeNotice();

    /// These four know a model that is ready alone, and wait for no file.
    std::optional<StageCamera> CameraOf(uint64_t number, uint32_t index);
    std::optional<StagePoint> PointOf(uint64_t number, uint32_t point);
    /// How long the model itself plays it, in ms. The first of the variations for none.
    std::optional<uint32_t> LengthOf(uint64_t number, uint16_t animation, uint32_t variation);
    bool HasBone(uint64_t number, uint32_t keyBone);

    private:
    StageModel* Find(uint64_t number);
    StageModel* FindReady(uint64_t number);
    StageModel& Add(uint64_t number, CM2Model* model);
    void ReadModel(uint64_t number, StageModel& model);
    /// Hangs a model on its parent once both are there.
    void Join(StageModel& model);
    bool StandsOn(uint64_t number, uint64_t other) const;
    float AlphaOf(const StagePlace& place) const;
    /// Forgets what a part of a model was given, and that it ended.
    void ForgetPart(uint64_t number, StageModel& model, uint32_t keyBone);
    /// With all that stands on it, those first.
    void Erase(uint64_t number);
    /// Those that leave and have no particle left.
    void EraseGone(uint32_t milliseconds);
    void EraseLeaving();
    /// The frame is seen, and shows the stage.
    bool IsShown() const;
    /// The last picture had this model, or would have had it in a frame that is not cut off.
    bool IsSeen(const StageModel& model) const;
    void Prepare(StageModel& model);
    void FollowParts(uint64_t number, StageModel& model);
    /// Has the bones of a model where they are now, whether it is seen or not. False when it hangs nowhere yet.
    bool Pose(StageModel& model);

    CSimpleModel* m_frame;
    CM2Scene& m_scene;
    HCAMERA m_camera = nullptr;
    std::map<uint64_t, StageModel> m_models;
    std::deque<StageNotice> m_notices;
    float m_frameAlpha = 1.0f;
    /// One at least is to be drawn in this frame.
    bool m_isSeen = false;
};
