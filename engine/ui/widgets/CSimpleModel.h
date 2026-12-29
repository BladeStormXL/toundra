#pragma once

#include "engine/storm/storm.h"
#include <typeinfo>
#include <cstddef>
#include <cstdint>
#include <string>
#include <windows.h>
#include "engine/blizzard-core/files/FileKey.h"
#include "engine/memory/CDataAllocator.h"
#include "engine/ui/animations/CSimpleAnim.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/models/M2Light.h"
#include "engine/math/C3Vector.h"
#include "engine/math/geometry/CAaBox.h"
#include "engine/math/CImVector.h"
#include "engine/services/Types.h"

class CM2Lighting;
class CM2Model;
class CM2Scene;
class CRenderBatch;
class CStatus;
class XMLNode;

/// What a frame shows while it has no model of its own, or beside that model: models of its scene, seen from one camera.
class CSimpleModelStage {
    public:
    virtual ~CSimpleModelStage() = default;

    /// It is shown with the model of the frame. Any other waits while the frame has one.
    virtual bool IsWithModel() const = 0;
    /// The camera of this picture. Null for that of the frame, and when there is nothing to draw.
    virtual HCAMERA GetCamera() const = 0;
    /// Says what of it is in the next picture, and where it stands. Before the time of the scene moves, and again right before a
    /// picture whose scripts may have changed something.
    virtual void Prepare() = 0;
    /// The time of the scene moved that much further, and its bones not yet.
    virtual void Follow(uint32_t milliseconds) = 0;
    /// The scene goes on without it: nothing of it is drawn or animated until it is prepared again.
    virtual void Rest() = 0;
    /// The client is about to let go of a model of its own: nothing hangs on it or points to it after.
    virtual void LoseModel(CM2Model& model) = 0;
    /// How far the back of this picture is blurred, in parts of the height of the frame. 0: nothing is.
    virtual float GetBlur() const = 0;
    /// Whether a model of this picture, or what it wears, is of the back.
    virtual bool IsInBack(const CM2Model& model) const = 0;
    /// The opacity the frame is drawn with, from 0 to 1.
    virtual void SetFrameAlpha(float alpha) = 0;
    /// The frame is destroyed: nothing of its scene may be held after.
    virtual void Leave() = 0;
};

class CSimpleModel : public CSimpleFrame {
    public:
    enum : uint32_t {
        MODEL_FOGGED = 0x1,
    };

    static CDataAllocator s_simpleModelHeap;
    static void* Alloc(std::size_t bytes) { // (inferred)
        STORM_ASSERT(bytes <= s_simpleModelHeap.BytesPerData());
        return s_simpleModelHeap.GetData(0, typeid(CSimpleModel).name(), SLOG_OBJECT);
    }
    static int32_t s_metatable;
    static int32_t s_objectType;
    static const char* s_objectTypeName;

    static void operator delete(void* ptr);
    static void CreateScriptMetaTable();
    static void DestroyScriptMetaTable();
    static int32_t GetObjectType();
    static void LightingCallback(CM2Model* model, CM2Lighting* lighting, void* arg);
    static void ModelLoaded(CM2Model* model, void* arg);
    static void RegisterScriptMethods(lua_State* L);
    static void RenderModel(void* arg);
    static int32_t SetLightHelper(lua_State* L, int32_t index, CM2Light* light);

    CM2Scene* m_scene;
    CM2Model* m_model;
    HCAMERA m_camera;
    uint32_t m_pendingCameraIndex;
    uint32_t m_pendingCameraId;
    CM2Light m_light;
    C3Vector m_position;
    float m_facing;
    float m_modelScale;
    uint32_t m_flags;
    CImVector m_fogColor;
    float m_fogNear;
    float m_fogFar;
    CAaBox m_bounds;
    FrameScript_Object::ScriptIx m_onUpdateModel;
    FrameScript_Object::ScriptIx m_onAnimFinished;

    private:
    CSimpleModelStage* m_stage = nullptr;
    /// What its file was asked by, when that is not what the model is called: other frames share it and asked in another way.
    std::string m_askedName;

    void KeepAskedName(FileKey file);

    /// Draws its scene in this part of the colour target, once it is animated.
    void DrawScene(const CRect& screen);

    /// Null while the model of the frame is shown in its place.
    CSimpleModelStage* GetShownStage() const {
        return !this->m_model || (this->m_stage && this->m_stage->IsWithModel()) ? this->m_stage : nullptr;
    }

    public:

    ~CSimpleModel() override;
    int32_t GetScriptMetaTable() override;
    FrameScript_Object::ScriptIx* GetScriptByName(const char* name, FrameScript_Object::ScriptData& data) override;
    bool IsA(int32_t type) override;
    bool IsA(const char* typeName) override;
    const char* GetObjectTypeName() override;
    void GetScriptTime(lua_State* L, double* time, uint32_t* count, int32_t recurse) override;
    void OnLayerUpdate(float elapsedSec) override;
    void OnFrameRender(CRenderBatch* batch, uint32_t layer) override;
    void UpdateAlpha() override;
    /// What a script is told of the file of its model. Null without a model.
    const char* GetModelName() const;
    virtual void SetModel(const char* fileName);
    virtual void SetModel(CM2Model* model);
    virtual BOOL IsDrawable();
    virtual void SetGlow(float glow);
    virtual void UpdateModel();
    virtual void OnModelLoaded(CM2Model* model);
    /// Shows the model from one of the cameras of its file, in the order of the file.
    virtual void SetCameraByIndex(uint32_t index);
    void LoadXML(XMLNode* node, CStatus* status) override;
    float GetWidth() override;
    float GetHeight() override;

    CSimpleModel(CSimpleFrame* parent);
    int32_t AdvanceTime();
    CM2Scene* GetScene();
    void ReplaceTexture(uint32_t materialID, const char* textureName);
    void SetCamera(HCAMERA camera);
    void SetPosition(const C3Vector& position);
    /// Null for none. The frame does not own it.
    void SetStage(CSimpleModelStage* stage);
    CSimpleModelStage* GetStage() const {
        return this->m_stage;
    }
    void SetCameraByID(uint32_t id);
    void SetLight(const CM2Light& light);
    void SetSequence(uint32_t index);
    int32_t SetSequenceTime(uint32_t index, int32_t timeOffset);
};
