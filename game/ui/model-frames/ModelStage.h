#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <span>
#include <vector>
#include "engine/blizzard-core/files/FileKey.h"
#include "engine/math/C3Vector.h"
#include "engine/math/C44Matrix.h"
#include "engine/ui/widgets/CSimpleModel.h"
#include "game/entities/appearance/CharacterOutfit.h"

class CCharacterComponent;
class CM2Model;
class CM2Scene;
class CSimpleModelFFX;
struct CreatureDisplayRow;
struct CreatureModelRow;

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
    float scale; // the length `forward` had
};

/// What becomes of a model, for who put it on the stage.
struct StageNotice {
    enum class What { Ready, Never, Ended, Gone };

    uint64_t model;
    What what;
    uint32_t keyBone; // of what ended
};

/// A model of the client itself on a stage, on the screen where a character is made.
enum class ClientModel { None, Background, Character };

/// A model of a stage. It holds the model and what dresses it, unless they are the client's.
class StageModel {
    public:
    /// Takes one reference to the model; null for a file that is not there.
    explicit StageModel(CM2Model* model) : m_model(model) {
    }

    /// The model the client has now, and those it will have in its place: none is held.
    explicit StageModel(ClientModel client) : m_client(client) {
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
    /// Of the client: it does again what it does by itself.
    void GiveBackAnimations();

    bool IsOfClient() const {
        return m_client != ClientModel::None;
    }

    const ClientModel m_client = ClientModel::None;
    /// Of the client, null while it has none.
    CM2Model* m_model = nullptr;
    /// What dresses it, if anything does.
    CCharacterComponent* m_component = nullptr;
    /// The display it was made of, 0 for a file, and the clothes it was given with it.
    uint32_t m_display = 0;
    std::optional<CharacterOutfit> m_outfit;
    State m_state = State::Coming;
    /// Of the client: somebody asked for it, and is told of it.
    bool m_isAsked = false;
    /// It stands where `m_place` says. Until then the background stands where its frame puts it.
    bool m_isPlaced = false;
    StagePlace m_place;
    /// Of the client: the key bones that were given an animation.
    std::vector<uint32_t> m_animated;
    /// It is of the back, which is blurred.
    bool m_isInBack = false;
    /// The animations to start once the model is read, and then those to follow.
    std::vector<Part> m_parts;
    /// Taken off: it stays until its particles are gone, for so many milliseconds at most.
    std::optional<uint32_t> m_leaving;
    /// Who took it off is told once it is gone.
    bool m_isAwaited = false;
};

/**
 * Models that stand together in a frame that has none of its own: one depth, one camera, the light and the fog of the frame.
 * They are models of the scene of the frame, which draws them as any other. Numbers name them, given by who adds them.
 *
 * On the screen where a character is made they stand beside the background and the character, which stay the client's: it takes
 * them away and makes others whenever it likes. It says so before it lets go of one (LoseModel), and the stage finds the next
 * one by itself and gives it what the last one had: the place, the models that hang on it. Its clothes wait in the client.
 *
 * Nothing of it runs a script.
 */
class ModelStage : public CSimpleModelStage {
    public:
    /// The frame shows the stage from here on.
    explicit ModelStage(CSimpleModel& frame);
    /// The screen where a character is made shows the stage beside its own models, which have these numbers.
    ModelStage(CSimpleModelFFX& frame, uint64_t background, uint64_t character);
    ModelStage(const ModelStage&) = delete;
    ModelStage& operator=(const ModelStage&) = delete;
    ~ModelStage() override;

    bool IsWithModel() const override {
        return m_character != 0;
    }

    HCAMERA GetCamera() const override;
    void Prepare() override;
    void Follow(uint32_t milliseconds) override;
    void Rest() override;
    void LoseModel(CM2Model& model) override;
    float GetBlur() const override;
    bool IsInBack(const CM2Model& model) const override;
    void SetFrameAlpha(float alpha) override;
    void Leave() override;

    /// False once the frame is destroyed: the stage is empty and stays so.
    bool HasFrame() const {
        return m_frame != nullptr;
    }

    /// Those that leave included, those of the client not.
    size_t GetCount() const;

    bool HasModels() const {
        return !m_models.empty();
    }

    /// Whether the number is that of a model that was added or asked for, and does not leave.
    bool Has(uint64_t number);
    /// The number of a model of the client, told of from now on. None on any other screen.
    std::optional<uint64_t> AskFor(ClientModel client);
    void SetCamera(const StageCamera& camera);
    /// Blurs what these models draw, and what they wear, behind all the others.
    /// @param strength  in parts of the height of the frame
    /// @return          false, and nothing changes, when one of them is not of this stage
    bool SetBlur(std::span<const uint64_t> behind, float strength);
    StageModel& AddFile(uint64_t number, FileKey file);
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
    /// @return         false for a model of the client
    bool Remove(uint64_t number, bool letEnd);
    /// @param clothes  null for those it has by itself
    /// @return         false for a model without a character that could wear them
    bool Wear(uint64_t number, const CharacterClothes* clothes);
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
    /// Tells of a model, unless it is of the client and nobody asked for it.
    void Tell(uint64_t number, const StageModel& model, StageNotice::What what, uint32_t keyBone);
    /// Dresses the model of a display as when it was put on the stage. Nothing dresses it yet.
    void DressDisplay(StageModel& model, const CreatureDisplayRow& row, const CreatureModelRow& body);
    /// Puts a model where its place says. One that hangs elsewhere comes off there.
    void Settle(StageModel& model);
    /// Hangs a model on its parent once both are there.
    void Join(StageModel& model);
    bool HangsRight(const StageModel& model) const;
    /// Hangs a model where it stands, with all it stands on, those first. False while one of them is not there.
    bool Hang(StageModel& model);
    bool StandsOn(uint64_t number, uint64_t other) const;
    /// It stands in the stage itself: also the character of the client on a background that lacks its point.
    bool IsRoot(const StageModel& model) const;
    C44Matrix MatrixOf(const StageModel& model) const;
    float AlphaOf(const StageModel& model) const;
    /// Forgets what a part of a model was given, and that it ended.
    void ForgetPart(uint64_t number, StageModel& model, uint32_t keyBone);
    /// The character of the client, if it stands on that model, goes back to where the client has it.
    void KeepCharacter(uint64_t number);
    /// With all that stands on it, those first.
    void Erase(uint64_t number);
    /// Those that leave and have no particle left.
    void EraseGone(uint32_t milliseconds);
    void EraseLeaving();
    /// The frame is seen, and shows the stage.
    bool IsShown() const;
    /// The last picture had this model, or would have had it in a frame that is not cut off.
    bool IsSeen(const StageModel& model) const;
    void PrepareModel(StageModel& model);
    void FollowParts(uint64_t number, StageModel& model);

    // ---- The models of the client

    /// Where the client has the character: on its point of the background.
    StagePlace CharacterPlace() const;
    /// Finds the models the client has now, in place of those it let go of.
    void FindClientModels();
    /// Forgets the model the client had, which nothing of the stage hangs on after.
    void LoseClientModel(uint64_t number, StageModel& model);
    /// Leaves both as the client would have them without a stage.
    void GiveBack();

    /// Has the bones of a model where they are now, whether it is seen or not. False when it hangs nowhere yet.
    bool Pose(StageModel& model);

    CSimpleModel* m_frame;
    CM2Scene& m_scene;
    HCAMERA m_camera = nullptr;
    /// The numbers of the models of the client, 0 on any other screen.
    const uint64_t m_background = 0;
    const uint64_t m_character = 0;
    std::map<uint64_t, StageModel> m_models;
    std::deque<StageNotice> m_notices;
    float m_frameAlpha = 1.0f;
    float m_blur = 0.0f;
    /// One at least is to be drawn in this frame.
    bool m_isSeen = false;
};
