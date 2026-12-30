#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>
#include "engine/core/files/FileKey.h"
#include "engine/models/DetailLevels.h"
#include "engine/models/M2PlaceFogs.h"
#include "engine/models/Types.h"
#include "engine/math/C3Vector.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/CRange.h"
#include "engine/storm/stpl.h"

class C3Vector;
class CAaBox;
class CImVector;
class CM2Cache;
class CM2Light;
class CM2Lighting;
class CM2Model;
class CM2Shared;
class M2ElementWriter;
class CParticleEmitter2;
class CShaderEffect;

struct ModelBatch;
struct ModelSection;
struct ModelVertex;

class M2HitRec {
    public:
    CM2Model* m_model;
    CRange m_interval; // Near/far distances along the query ray, clamped to its length.
    uint32_t m_priority;
};

struct M2SortItem;

struct M2Element {
    public:
    enum FLAGS : uint32_t {
        NONE = 0x0,
        DEPTH_ONLY = 0x1, // Depth-sorted copy of a transparent batch drawn with color writes off.
        LIQUID_CLIP = 0x2, // Transparent batch above and below liquid; clipped by the liquid plane.
        OPTIMIZED = 0x4, // Uses the model's own optimized vertex and index buffers.
        GROUPED = 0x8, // ModelGroups may draw it with those of other models.
        FILE_PROGRAMS = 0x10, // ModelFilePrograms draws it: its model goes by the programs of the player's files in this frame.
        FILE_PARTICLES = 0x20, // ModelFileParticles draws it, or nothing does: the particles of an emitter of a newer file.
        LEVEL_FADES = 0x40, // A batch of a model that goes from one level of detail to another: LevelShare. With FILE_PROGRAMS alone.
        LEVEL_LEAVES = 0x80, // It is of the level that goes: File. With LEVEL_FADES.
    };

    M2_ELEMENT_TYPE m_type;
    CM2Model* m_model;
    uint32_t m_flags;
    float m_alpha;
    float m_sortDepth;
    float m_depth;
    union {
        int32_t index;
        CParticleEmitter2* emitter;
    };
    uint32_t m_count;
    uint32_t m_doodadKey; // The group it is in. Before the groups are made, where what it has in common with them is kept.
    int32_t m_priorityPlane;
    const ModelBatch* m_batch;
    const ModelSection* m_skinSection;
    CShaderEffect* m_effect;
    uint32_t m_vertexPermute;
    uint32_t m_pixelPermute;
    uint32_t m_shadowValue;

    /// The file a batch is of: the one its model shows, or the one it leaves.
    CM2Shared& File() const;
    /// The number in ModelDraws::drawn of that file of a batch. All the parts the model may have joined in it ask for the same.
    uint32_t DrawnPart() const;
    /// How many of the pixels of a batch are drawn that is not blended, from 0 to 1. What is blended fades by m_alpha.
    float LevelShare() const;
};

/**
 * Tells when arrays that are made again at each frame, and only grow, have kept the memory of one huge frame for long enough.
 *
 * The most a frame asked for in a period is compared with the memory there is, which is freed when it was never a quarter
 * full. The next frames take what they need: it cannot grow and shrink in turns, as each free leaves it four times smaller
 * at least, and one takes a whole period.
 */
struct M2MemoryUse {
    /// Under it, the memory is not worth a free.
    static constexpr uint32_t LEAST = 4096;
    /// Frames of a period.
    static constexpr uint32_t PERIOD = 1024;

    uint32_t m_most = 0;
    uint32_t m_frames = 0;

    /**
     * To be called once for each frame, before its room is made.
     *
     * @param count what the frame asks for
     * @param room  what there is memory for
     * @return whether to free the memory
     */
    bool IsTooMuch(uint32_t count, uint32_t room);
};

/// What of a scene a draw is for.
enum M2_HALF : uint32_t {
    M2_HALF_WHOLE = 0,
    M2_HALF_BACK = 1,
    M2_HALF_FRONT = 2,
};

class CM2Scene {
    public:
    // Local world-animation,hit-test and callback scopes;M2Element flags are separate.
    enum SCENE_FLAGS : uint32_t {
        NONE = 0,
        WORLD_ANIMATION_ACTIVE = 1,
        HIT_TEST_ACTIVE = 2,
        PROCESSING_CALLBACKS = 4,
    };

    /// Another view of the same frame, while DrawEffectsBeside draws it: m_view is its own then, and m_viewInv stays that of the scene, for the
    /// places of the particles are counted from the eye of the scene.
    struct OtherView {
        /// In the world.
        C3Vector eye;
        /// From the view of the scene, that the lights of the models are in.
        C44Matrix fromScene;
    };

    int32_t m_refCount;
    CM2Cache* m_cache;
    CM2Model* m_modelList;
    uint32_t m_time;
    uint32_t m_timeDelta;
    uint32_t m_frameStamp;
    float m_float18;
    uint32_t m_flags;
    CM2Light* m_lightList;
    CM2Light** m_lightGrid;
    CM2Model* m_animateList;
    CM2Model* m_drawList;
    CM2Model* m_particleList;
    TSGrowableArray<M2Element> m_elements;
    TSGrowableArray<uint32_t> m_doodadElements;
    TSGrowableArray<uint32_t> m_passElements [3];
    M2MemoryUse m_elementUse; // Of these lists.
    C44Matrix m_view;
    C44Matrix m_viewInv;
    void (*m_projectTextureCallback)(const CAaBox&, const CImVector&, int32_t, void*, int32_t);
    void* m_projectTextureParam;
    int32_t (*m_projectPositionCallback)(const C3Vector&, float&, void*);
    void* m_projectPositionParam;
    CM2Model* m_hitList;
    M2HitRec* m_hitRecs;
    uint32_t* m_hitOrder;
    uint32_t m_hitCapacity;
    C3Vector* m_hitVerts;
    uint32_t m_hitVertCapacity;
    M2HitRec m_lastHit;
    void* m_lastHitOwner;
    uint32_t m_liquidTypeId;
    uint32_t m_passMask;
    TSGrowableArray<CM2Model*> m_animateRoots; // The models of m_animateList attached to no other, only valid inside Animate.
    /// The fogs of the world the particles and the ribbons have, null for that of their light setting. The owner of the scene sets it.
    const M2PlaceFogs* m_placeFogs = nullptr;
    /// The models our own programs draw have their fog by the distance from the eye (ViewGpu::fogFromEye), else by the depth. Said by the owner too.
    bool m_isFogFromEye = false;
    /// It is the scene of the world: what blends in it reads the lit fog of the view.
    bool m_isWorld = false;
    /// It is a scene of a window, as a portrait or the sheet of a character: its models are drawn as those of a place of their own, which has
    /// nothing of the world. Who makes the scene says so.
    bool m_isWindow = false;
    /// Called by Animate, once the models that will be posed are known and before any of them is: a model that is attached to no other can still
    /// be placed, faded and hidden, and one is posed at once by who asks for one of its points. No model may be made, released, attached or
    /// detached there, nor SetAnimating called. Null for none.
    void (*m_beforePoses)(CM2Scene& scene) = nullptr;
    /// How long its models take from one level of detail to the next, in seconds; 0 for a change at once. The owner of the scene sets it.
    float m_levelFadeSeconds = 0.0f;
    /// How many elements of each of m_passElements are of the back.
    uint32_t m_backElements[3] = {};
    std::optional<OtherView> m_otherView;

    static uint32_t s_optFlags;

    /// The point lights that shine in this frame, in no order, among those SelectLights finds the nearest of.
    void GatherPointLights(std::vector<const CM2Light*>& lights) const;

    static void __stdcall ComputeElementShaders(M2Element* element);
    static int32_t SortHitNear(uint32_t a, uint32_t b, const void* param);

    CM2Scene(CM2Cache* cache);
    ~CM2Scene();
    /// @param sightShare  of the model, which alpha has already
    void AddParticleElement(CParticleEmitter2* emitter, CM2Model* model, float depth, float alpha, float sightShare, int32_t split, M2ElementWriter& writer);
    void AdvanceTime(uint32_t delta);
    void AllocateSpaceForHitList();

    int32_t IsHitTesting() const {
        return (this->m_flags & HIT_TEST_ACTIVE) != 0;
    }
    // INLINED (12213 name).
    int32_t AllowDirectionalLights() const {
        return !(this->m_flags & WORLD_ANIMATION_ACTIVE);
    }
    int32_t Animate(const C3Vector& cameraPos);
    /**
     * Places and lights models that Animate has not in this frame, with all that is attached to them, for who draws them in another view
     * than that of the scene: their bones lead to the view of Animate all the same. It makes no element of them, their emitters and their
     * lamps stay still, and none of their events is told. After Animate, on the main thread.
     *
     * @param models  attached to no other. One that Animate has done, or that is not loaded, stays as it is
     * @param eye     that of the view of Animate, which chooses their levels of detail
     */
    void AnimateBeside(std::span<CM2Model* const> models, const C3Vector& eye);
    void BeginHitTest();
    int32_t ComputeRayDirAndLen(const C3Vector& start, const C3Vector& end, float t, float* length, C3Vector* dir);
    CM2Model* CreateModel(FileKey file, uint32_t flags);
    /// Null for a file that is not there, for which CreateModel makes a cube.
    CM2Model* CreateModelIfThere(FileKey file);
    void Draw(M2PASS pass) {
        this->Draw(pass, M2_HALF_WHOLE);
    }
    /// The models of one of the two halves SplitModels made alone. What lies on the ground, and what groups join, is of the back.
    void Draw(M2PASS pass, M2_HALF half);
    /**
     * Draws the particles and the ribbons of this frame in another view than that of the scene, with the projection and the targets of the
     * device. They are where Animate has moved them for the scene, and only those the scene shows are there. What bends the picture behind it stays
     * out. Between Animate and the draws of the scene.
     *
     * @param toOther  the view to draw, from what is relative to the eye of the scene
     * @param shows    whether the effects of a model are in it, asked once or a few times for each model
     */
    void DrawEffectsBeside(const C44Matrix& toOther, const std::function<bool(CM2Model&)>& shows);
    /// Parts the models of this picture in two, each half in the order of the whole. After Animate, which forgets it.
    void SplitModels(const std::function<bool(const CM2Model&)>& isInBack);
    /**
     * Draws the models of the first pass that our own programs draw in groups into targets that take a distance and a normal in place
     * of a colour, where they are solid or cut out. Between Animate and the draws of the pass, which give the same depth to the bit.
     *
     * @return how many groups it drew
     */
    uint32_t DrawDepths();
    CM2Model* DuplicateModel(CM2Model* model, uint32_t flags);
    void* EndHitTest(const C3Vector& start, const C3Vector& end, float& t, int32_t twoPass);
    void* EndHitTestCollisionWorld(const C3Vector& start, const C3Vector& end, float& t);
    /// Which level of detail each of these models of the world shows, with what is attached to it, for the main view.
    void ChooseLevels(std::span<CM2Model* const> roots, const DetailLevels::View& view);
    /// Takes the changes of level of the models of the world one frame further. Once a frame, before ChooseLevels, on the main thread.
    void AdvanceLevelFades(const C3Vector& eye);
    /// See M2SceneThreads.h.
    template <class F>
    void ForModels(uint32_t count, uint32_t grain, F&& func);
    M2HitRec* HitTestCollision(const CM2Model* model, uint32_t pass, const C3Vector& dir, float d, const C3Vector& start, M2HitRec* rec, float& t, M2HitRec* best);
    M2HitRec* HitTestGeometry(const CM2Model* model, uint32_t pass, const C3Vector& dir, float d, const C3Vector& start, M2HitRec* rec, float& t, M2HitRec* best);
    void GroupDoodads();
    M2HitRec* IntersectHitTestTriangles(const uint16_t* indices, const uint16_t* end, uint32_t vertexStart, const C3Vector& start, uint32_t pass, M2HitRec* rec, float& t, M2HitRec* best);
    /**
     * Makes the elements of the frame, with what they are sorted by, on the threads of Jobs.
     *
     * @param additiveCount one more for each additive particle element
     */
    void MakeElements(uint32_t& additiveCount);
    /**
     * Makes the elements of the batches of a model, at one of the levels of detail it is drawn at. For any thread.
     *
     * @param levelFlags    M2Element::LEVEL_FADES and LEVEL_LEAVES
     * @param above, below  whether it is seen above the liquid, and under it
     */
    void MakeBatchElements(CM2Model* model, uint32_t levelFlags, int32_t above, int32_t below, M2ElementWriter& writer);
    /** Makes the elements of a model but those of its particles. For any thread. */
    void MakeModelElements(CM2Model* model, M2ElementWriter& writer);
    /** Makes the elements of the particles of a model. For any thread. */
    void MakeParticleElements(CM2Model* model, M2ElementWriter& writer);
    /**
     * The fog of a particle emitter or a ribbon, by where it is. For any thread, between Animate and the end of the frame.
     *
     * @param place             in the frame of reference
     * @param frameOfReference  null for the world
     * @return none where the scene has no fogs of the world
     */
    std::optional<M2DepthFog> PlaceFogAt(const C3Vector& place, const C44Matrix* frameOfReference, const CM2Lighting& lighting) const;
    void PurgeModelCache();
    void Release();
    void SelectLights(CM2Lighting* lighting);
    void SetFloat18(float value);
    void SetProjectPositionCallback(int32_t (*callback)(const C3Vector&, float&, void*), void* param);
    void SetProjectTextureCallback(void (*callback)(const CAaBox&, const CImVector&, int32_t, void*, int32_t), void* param);
    void SetTime(uint32_t time);
    /**
     * Writes the numbers of the elements of a sorted list. It allocates nothing: it may run on any thread, for a list no other
     * thread uses.
     *
     * @param list has as many places as there are items
     */
    static void SetList(TSGrowableArray<uint32_t>& list, const TSGrowableArray<M2SortItem>& items);
    /**
     * Sorts the lists of the three passes, side by side on the threads of Jobs when they are long.
     *
     * @param additiveCount as MakeElements counted it
     */
    void SortPasses(uint32_t additiveCount);
    uint32_t SphereTestModels(const C3Vector& start, const C3Vector& dir, float length, int32_t frameCheck);
    /// Of a section whose vertices follow one bone each, or one all together.
    void TransformHitTestVertices(const CM2Model* model, std::span<const ModelVertex> vertices, const ModelSection& section, int32_t normals, const C3Vector& dir, float d);
    void TransformHitTestVerticesBlend(const CM2Model* model, std::span<const ModelVertex> vertices, int32_t normals, const C3Vector& dir, float d);
};

extern const uint32_t s_blendModes[3][M2_FILE_BLENDS];
extern const uint32_t s_localLighting[M2_FILE_BLENDS];

uint32_t ParticleBlendToM2Blend(uint32_t blend);
uint32_t ParticleFlagsToM2Flags(uint32_t flags);
/// The matrix of a vertex from those of its bones, for a section whose vertices name bones.
void M2BlendBoneMatrices(const C44Matrix* bones, const ModelVertex& vertex, C44Matrix* result);
/// Whether M2BlendBoneMatrices gives both the same matrix.
bool M2SameBones(const ModelVertex& a, const ModelVertex& b);
