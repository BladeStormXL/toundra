#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include "engine/ui/widgets/CSimpleModel.h"
#include "engine/base/Coordinate.h"
#include "engine/base/Handle.h"
#include "engine/base/Status.h"
#include "engine/ui/frames/CRenderBatch.h"
#include "engine/ui/frames/CScriptObject.h"
#include "engine/ui/frames/CScriptRegion.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/ui/frames/PlacedViewport.h"
#include "engine/ui/xml/LoadXML.h"
#include "engine/ui/xml/XMLTree.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/gpu-resources/CGxTexFlags.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/post-effects/FFX.h"
#include "engine/models/M2Cache.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "engine/models/M2Shared.h"
#include "engine/models/data/ModelData.h"
#include "engine/graphics/camera/Camera.h"
#include "engine/graphics/camera/CameraInt.h"
#include "engine/services/SysMessage.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/graphics/shader-effects/CShaderEffect.h"
#include "engine/storm/storm.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/cmath.h"
#include "engine/math/geometry/CRect.h"
#include "third-party/lua-5.1/src/lauxlib.h"

const char* CSimpleModel::s_objectTypeName = "Model";

int32_t CSimpleModel::s_objectType;

CDataAllocator CSimpleModel::s_simpleModelHeap(sizeof(CSimpleModel), 3);

static void AnimFinishedCallback(CM2Model* model, uint32_t boneId, uint32_t sequenceId, int32_t interrupted, uint32_t time, uint64_t param) {
    if (!interrupted) {
        CSimpleModel* simpleModel = reinterpret_cast<CSimpleModel*>(static_cast<uintptr_t>(param));

        if (simpleModel->m_onAnimFinished.m_luaRef) {
            simpleModel->RunScript(simpleModel->m_onAnimFinished, 0, nullptr);
        }
    }
}

int32_t CSimpleModel::GetObjectType() {
    if (!CSimpleModel::s_objectType) {
        CSimpleModel::s_objectType = ++FrameScript_Object::s_objectTypes;
    }

    return CSimpleModel::s_objectType;
}

void CSimpleModel::operator delete(void* ptr) {
    if (ptr) {
        CSimpleModel::s_simpleModelHeap.PutData(ptr, nullptr, 0);
    }
}

BOOL CSimpleModel::IsDrawable() {
    return this->m_model && this->m_model->IsDrawable(0, 1);
}

bool CSimpleModel::IsA(int32_t type) {
    return type == CSimpleModel::s_objectType || type == CSimpleFrame::s_objectType || type == CScriptRegion::s_objectType || type == CScriptObject::s_objectType;
}

bool CSimpleModel::IsA(const char* typeName) {
    return !SStrCmpI(typeName, CSimpleModel::s_objectTypeName, STORM_MAX_STR) || CSimpleFrame::IsA(typeName);
}

const char* CSimpleModel::GetObjectTypeName() {
    return CSimpleModel::s_objectTypeName;
}

void CSimpleModel::SetGlow(float glow) {
}

int32_t CSimpleModel::AdvanceTime() {
    return 1;
}

CSimpleModel::~CSimpleModel() {
    if (this->m_stage) {
        this->m_stage->Leave();
    }

    if (this->m_camera) {
        HandleClose(reinterpret_cast<HOBJECT>(this->m_camera));
    }

    if (this->m_model) {
        this->m_model->Release();
    }

    if (this->m_scene) {
        this->m_scene->Release();
    }
}

int32_t CSimpleModel::GetScriptMetaTable() {
    return CSimpleModel::s_metatable;
}

FrameScript_Object::ScriptIx* CSimpleModel::GetScriptByName(const char* name, FrameScript_Object::ScriptData& data) {
    FrameScript_Object::ScriptIx* script = CSimpleFrame::GetScriptByName(name, data);

    if (script) {
        return script;
    }

    if (!SStrCmpI(name, "OnUpdateModel", STORM_MAX_STR)) {
        return &this->m_onUpdateModel;
    }

    if (!SStrCmpI(name, "OnAnimFinished", STORM_MAX_STR)) {
        return &this->m_onAnimFinished;
    }

    return nullptr;
}

void CSimpleModel::GetScriptTime(lua_State* L, double* time, uint32_t* count, int32_t recurse) {
    FrameScript_Object::GetScriptTime(L, this->m_onUpdateModel, time, count);
    FrameScript_Object::GetScriptTime(L, this->m_onAnimFinished, time, count);
    CSimpleFrame::GetScriptTime(L, time, count, recurse);
}

void CSimpleModel::ModelLoaded(CM2Model* model, void* arg) {
    static_cast<CSimpleModel*>(arg)->OnModelLoaded(model);
}

void CSimpleModel::SetCamera(HCAMERA camera) {
    HCAMERA newCamera = camera;

    if (camera) {
        newCamera = reinterpret_cast<HCAMERA>(HandleDuplicate(reinterpret_cast<HOBJECT>(camera)));
    }

    if (this->m_camera) {
        HandleClose(reinterpret_cast<HOBJECT>(this->m_camera));
    }

    this->m_camera = newCamera;
    this->m_pendingCameraIndex = 0xFFFFFFFF;
    this->m_pendingCameraId = 0xFFFFFFFF;
}

void CSimpleModel::SetCameraByID(uint32_t id) {
    if (!this->m_model || !this->m_model->IsLoaded(0, 0)) {
        this->m_pendingCameraId = id;
        return;
    }

    if (id < NUM_OBJECT_CAMERAS) {
        this->SetCamera(this->m_model->GetCameraById(id));
        return;
    }

    if (this->m_camera) {
        HandleClose(reinterpret_cast<HOBJECT>(this->m_camera));
    }

    this->m_camera = nullptr;
    this->m_pendingCameraIndex = 0xFFFFFFFF;
    this->m_pendingCameraId = 0xFFFFFFFF;
}

void CSimpleModel::SetLight(const CM2Light& light) {
    this->m_light = light;
}

void CSimpleModel::SetSequence(uint32_t index) {
    if (this->m_model) {
        this->m_model->SetBoneSequence(M2_KEY_BONE_NONE, index, M2_RANDOM_VARIATION, 0, 1.0f, 0, 1);
    }
}

int32_t CSimpleModel::SetSequenceTime(uint32_t index, int32_t timeOffset) {
    if (this->m_model) {
        this->m_model->SetBoneSequence(M2_KEY_BONE_NONE, index, M2_RANDOM_VARIATION, timeOffset, 1.0f, 0, 1);
    }

    return 1;
}

CM2Scene* CSimpleModel::GetScene() {
    if (!this->m_scene) {
        this->m_scene = M2CreateScene();
        this->m_scene->m_isWindow = true;
    }

    return this->m_scene;
}

CSimpleModel::CSimpleModel(CSimpleFrame* parent) : CSimpleFrame(parent) {
    this->m_scene = nullptr;
    this->m_model = nullptr;
    this->m_camera = nullptr;
    this->m_pendingCameraIndex = 0;
    this->m_pendingCameraId = 0;
    this->m_facing = 0.0f;
    this->m_flags = 0;
    this->m_modelScale = 1.0f;
    this->m_fogNear = 0.0f;
    this->m_fogFar = 1.0f;
    this->m_bounds.b = C3Vector();
    this->m_bounds.t = C3Vector();
    this->m_light.SetVisible(0);
    this->m_light.SetLightType(M2LIGHT_POINT);
    this->m_light.m_ambColor = C3Vector(1.0f, 1.0f, 1.0f);
    this->m_light.m_dirColor = C3Vector(1.0f, 1.0f, 1.0f);
    this->m_fogColor.b = 0xFF;
    this->m_fogColor.g = 0xFF;
    this->m_fogColor.r = 0xFF;
    this->m_fogColor.a = 0xFF;
}

void CSimpleModel::LoadXML(XMLNode* node, CStatus* status) {
    this->CSimpleFrame::LoadXML(node, status);

    const char* file = node->GetAttributeByName("file");

    if (file && *file) {
        this->SetModel(file);

        if (!this->m_model) {
            const char* name = this->GetName();
            status->Add(STATUS_WARNING, "Frame %s: Bad model file: %s", name ? name : "<unnamed>", file);
        }
    }

    const char* scale = node->GetAttributeByName("scale");

    if (scale && *scale) {
        float value = SStrToFloat(scale);

        if (value > 0.0f) {
            this->m_modelScale = value;
        } else {
            const char* name = this->GetName();
            status->Add(STATUS_WARNING, "Frame %s: Invalid model scale: %s", name ? name : "<unnamed>", scale);
        }
    }

    const char* fogNear = node->GetAttributeByName("fogNear");

    if (fogNear && *fogNear) {
        float value = SStrToFloat(fogNear);
        this->m_fogNear = value < 0.0f ? 0.0f : value;
    }

    const char* fogFar = node->GetAttributeByName("fogFar");

    if (fogFar && *fogFar) {
        float value = SStrToFloat(fogFar);
        this->m_fogFar = value < 0.0f ? 0.0f : value;
    }

    for (XMLNode* child = node->m_child; child; child = child->m_next) {
        if (!SStrCmpI(child->m_name.m_str, "FogColor", STORM_MAX_STR)) {
            CImVector color;
            LoadXML_Color(child, color, status);
            this->m_fogColor = color;
            this->m_flags |= CSimpleModel::MODEL_FOGGED;
        }
    }
}

const char* CSimpleModel::GetModelName() const {
    if (!this->m_model) {
        return nullptr;
    }

    return this->m_askedName.empty() ? this->m_model->m_shared->m_fileName : this->m_askedName.c_str();
}

void CSimpleModel::KeepAskedName(FileKey file) {
    if (file.IsNumber()) {
        this->m_askedName = FileText(file).Get();
        return;
    }

    std::string name = file.GetName();
    SStrLower(name.data());
    std::replace(name.begin(), name.end(), '/', '\\');
    name.replace(std::min(name.rfind('.'), name.size()), std::string::npos, ".m2");

    // Not for a model that is shown in place of another file.
    if (name != this->m_model->m_shared->m_fileName && this->m_model->m_shared->IsFile(name)) {
        this->m_askedName = std::move(name);
    }
}

void CSimpleModel::SetModel(const char* fileName) {
    CM2Model* model = nullptr;

    if (fileName && *fileName) {
        model = this->GetScene()->CreateModel(fileName, CM2Model::INSTANCE_DISABLE_DEPTH_SORT_AND_CHILD_INHERITANCE);
    }

    this->SetModel(model);

    if (model) {
        this->KeepAskedName(fileName);
        model->Release();
    }
}

void CSimpleModel::SetCameraByIndex(uint32_t index) {
    if (!this->m_model || !this->m_model->IsLoaded(0, 0)) {
        this->m_pendingCameraIndex = index;
        return;
    }

    CM2Model* model = this->m_model;

    model->EnsureInitialized();

    if (index < model->m_shared->Model().cameras.size()) {
        this->SetCamera(this->m_model->GetCameraByIndex(index));
        return;
    }

    if (this->m_camera) {
        HandleClose(reinterpret_cast<HOBJECT>(this->m_camera));
    }

    this->m_camera = nullptr;
    this->m_pendingCameraIndex = 0xFFFFFFFF;
    this->m_pendingCameraId = 0xFFFFFFFF;
}

float CSimpleModel::GetWidth() {
    float width = this->CLayoutFrame::GetWidth();

    if (width == 0.0f && this->m_model && this->m_model->IsLoaded(0, 0)) {
        return this->m_bounds.t.x - this->m_bounds.b.x;
    }

    return width;
}

float CSimpleModel::GetHeight() {
    float height = this->CLayoutFrame::GetHeight();

    if (height == 0.0f && this->m_model && this->m_model->IsLoaded(0, 0)) {
        return this->m_bounds.t.y - this->m_bounds.b.y;
    }

    return height;
}

void CSimpleModel::UpdateAlpha() {
    this->CSimpleFrame::UpdateAlpha();

    CM2Model* model = this->m_model;

    if (model) {
        model->SetFadeAlpha(this->DrawnAlpha() * ONE_OVER_255);
    }

    if (this->m_stage) {
        this->m_stage->SetFrameAlpha(this->DrawnAlpha() * ONE_OVER_255);
    }
}

void CSimpleModel::UpdateModel() {
    if (this->m_onUpdateModel.m_luaRef) {
        this->RunScript(this->m_onUpdateModel, 0, nullptr);

        // The script may have emptied the frame.
        if (!this->m_model) {
            return;
        }
    }

    float height = NDCToDDCHeight(1.0f) * 1.6666666f;
    float layoutScale = this->m_layoutScale;

    C3Vector position;
    position.x = layoutScale * this->m_position.x;
    position.y = this->m_position.y * layoutScale;
    position.z = layoutScale * this->m_position.z;

    this->m_model->SetWorldTransform(position, this->m_facing, this->m_modelScale * this->m_layoutScale * height);
}

void CSimpleModel::DrawScene(const CRect& screen) {
    CM2Scene& scene = *this->GetScene();
    // The scripts that ran for this picture may have closed the one that was shown.
    const CSimpleModelStage* const stage = this->GetShownStage();
    const float blur = stage ? stage->GetBlur() : 0.0f;

    if (blur <= 0.0f) {
        scene.Draw(M2PASS_0);
        scene.Draw(M2PASS_1);
        return;
    }

    scene.SplitModels([stage](const CM2Model& model) { return stage->IsInBack(model); });
    scene.Draw(M2PASS_0, M2_HALF_BACK);
    scene.Draw(M2PASS_1, M2_HALF_BACK);
    // As large in a frame that is half as high, or grows.
    FFX::BlurPicture(screen, blur * (screen.maxY - screen.minY));
    // The depth is that of what is sharp, so that the front stays behind what hides it.
    scene.Draw(M2PASS_0, M2_HALF_FRONT);
    scene.Draw(M2PASS_1, M2_HALF_FRONT);
}

void CSimpleModel::RenderModel(void* arg) {
    CSimpleModel* simpleModel = static_cast<CSimpleModel*>(arg);

    const CSimpleModelStage* const shown = simpleModel->GetShownStage();
    const HCAMERA stageCamera = shown ? shown->GetCamera() : nullptr;

    if (!simpleModel->m_model && !stageCamera) {
        return;
    }

    CRect viewRect = { 0.0f, 0.0f, 0.0f, 0.0f };

    if (!simpleModel->GetRect(&viewRect)) {
        return;
    }

    CGxDevice* device = g_theGxDevicePtr;
    C44Matrix projection;
    C44Matrix view;
    projection = device->m_projection;
    view = device->m_xforms[GxXform_View].m_mtx[device->m_xforms[GxXform_View].m_level];

    float minX;
    float maxX;
    float minY;
    float maxY;
    float minZ;
    float maxZ;
    GxXformViewport(minX, maxX, minY, maxY, minZ, maxZ);

    HCAMERA camera = stageCamera ? stageCamera : simpleModel->m_camera;
    C3Vector cameraPos;
    C3Vector cameraTarget;

    if (camera) {
        DataMgrGetCoord(reinterpret_cast<HDATAMGR>(camera), 7, &cameraPos);
        DataMgrGetCoord(reinterpret_cast<HDATAMGR>(camera), 8, &cameraTarget);
        CameraSetupWorldProjection(camera, viewRect, 0);
    } else {
        C2Vector offset;
        offset.x = viewRect.minX;
        offset.y = viewRect.minY;
        CameraSetupScreenProjection(viewRect, offset, 0.0f);
    }

    // The projection is that of the layout: in a window that grows the model grows with its viewport.
    const DrawnPlace place = simpleModel->GetUprightPlace();
    const bool isAtRest = place.IsAtRest();
    viewRect = place.OfUpright(viewRect);

    DDCToNDC(viewRect.minX, viewRect.minY, &viewRect.minX, &viewRect.minY);
    DDCToNDC(viewRect.maxX, viewRect.maxY, &viewRect.maxX, &viewRect.maxY);

    // The stock interface squeezes a model at the side of the screen. One that is moved or grown past it is cut there.
    if (isAtRest) {
        viewRect.minX = viewRect.minX >= 1.0f ? 1.0f : (viewRect.minX <= 0.0f ? 0.0f : viewRect.minX);
        viewRect.maxX = viewRect.maxX >= 1.0f ? 1.0f : (viewRect.maxX <= 0.0f ? 0.0f : viewRect.maxX);
        viewRect.minY = viewRect.minY >= 1.0f ? 1.0f : (viewRect.minY <= 0.0f ? 0.0f : viewRect.minY);
        viewRect.maxY = viewRect.maxY >= 1.0f ? 1.0f : (viewRect.maxY <= 0.0f ? 0.0f : viewRect.maxY);
    }

    CRect screen;
    screen.minX = viewRect.minX * maxX;
    screen.maxX = viewRect.maxX * maxX;
    screen.minY = viewRect.minY * maxY;
    screen.maxY = viewRect.maxY * maxY;

    if (fabs(viewRect.minX - viewRect.maxX) < 0.00000023841858f || fabs(viewRect.minY - viewRect.maxY) < 0.00000023841858f || (!isAtRest && !PlacedViewport::IsSeen(screen))) {
        g_theGxDevicePtr->XformSetProjection(projection);
        g_theGxDevicePtr->XformSetView(view);
        GxXformSetViewport(minX, maxX, minY, maxY, minZ, maxZ);
        return;
    }

    if (isAtRest) {
        GxXformSetViewport(screen.minX, screen.maxX, screen.minY, screen.maxY, 0.0f, 1.0f);
    } else {
        PlacedViewport::Set(screen);
    }

    CImVector clearColor;
    clearColor.b = 0x00;
    clearColor.g = 0x00;
    clearColor.r = 0x00;
    clearColor.a = 0xFF;
    GxSceneClear(GxBufferBit_Depth, clearColor);

    CShaderEffect::UpdateProjMatrix();

    if (simpleModel->m_model) {
        simpleModel->UpdateModel();

        // The script may have closed the stage, and had the client make its models again.
        if (CSimpleModelStage* const stage = simpleModel->GetShownStage()) {
            stage->Prepare();
        }
    }

    if (stageCamera || simpleModel->m_pendingCameraIndex == 0xFFFFFFFF) {
        simpleModel->GetScene()->Animate(cameraPos);
        simpleModel->DrawScene(screen);
    }

    g_theGxDevicePtr->XformSetProjection(projection);
    g_theGxDevicePtr->XformSetView(view);
    GxXformSetViewport(minX, maxX, minY, maxY, minZ, maxZ);
    CShaderEffect::UpdateProjMatrix();
}

void CSimpleModel::LightingCallback(CM2Model* model, CM2Lighting* lighting, void* arg) {
    CSimpleModel* simpleModel = static_cast<CSimpleModel*>(arg);

    if (simpleModel->m_flags & CSimpleModel::MODEL_FOGGED) {
        lighting->SetFog(C3Vector(simpleModel->m_fogColor), simpleModel->m_fogNear, simpleModel->m_fogFar);
    }

    if (simpleModel->m_light.m_visible) {
        lighting->AddLight(&simpleModel->m_light);
    }
}

void CSimpleModel::SetModel(CM2Model* model) {
    this->m_askedName.clear();

    if (model) {
        model->m_refCount++;
    }

    if (this->m_model) {
        if (this->m_stage) {
            this->m_stage->LoseModel(*this->m_model);
        }

        this->m_model->Release();
    }

    this->m_model = model;

    if (model) {
        model->SetFadeAlpha(this->DrawnAlpha() * ONE_OVER_255);
        this->m_model->SetSequenceCallback(&AnimFinishedCallback, reinterpret_cast<uintptr_t>(this));
        this->m_model->m_lightingCallback = &CSimpleModel::LightingCallback;
        this->m_model->m_lightingArg = this;
        this->m_model->SetLoadedCallback(&CSimpleModel::ModelLoaded, this);

        if (this->m_stage) {
            // This one is shown in its place, in the same scene.
            this->m_stage->Rest();
        }
    }

    this->NotifyDrawLayerChanged(DRAWLAYER_ARTWORK);
}

void CSimpleModel::OnModelLoaded(CM2Model* model) {
    model->SetAnimating(1);
    model->m_scene->Animate(C3Vector());

    if (this->m_pendingCameraIndex != 0xFFFFFFFF) {
        this->SetCameraByIndex(this->m_pendingCameraIndex);
    } else if (this->m_pendingCameraId != 0xFFFFFFFF) {
        this->SetCameraByID(this->m_pendingCameraId);
    }

    this->m_bounds = model->GetBoundingBox();
    this->Resize(0);
}

void CSimpleModel::OnFrameRender(CRenderBatch* batch, uint32_t layer) {
    this->CSimpleFrame::OnFrameRender(batch, layer);

    if ((this->m_model || this->m_stage) && layer == DRAWLAYER_ARTWORK) {
        batch->QueueCallback(&CSimpleModel::RenderModel, this);
    }
}

void CSimpleModel::OnLayerUpdate(float elapsedSec) {
    this->CSimpleFrame::OnLayerUpdate(elapsedSec);

    if (this->m_model && this->IsVisible() && this->m_pendingCameraIndex == 0xFFFFFFFF) {
        this->m_model->SetAnimating(1);

        CM2Model* model = this->m_model;

        if (model->m_attachParent) {
            model->m_runtimeFlags |= M2_FLAGS::M2_ATTACHED_DRAW_ENABLED;
        } else {
            model->m_runtimeFlags |= M2_FLAGS::M2_DRAW_ENABLED;
        }

        if (model->m_attachParent) {
            model->m_runtimeFlags |= M2_FLAGS::M2_ATTACHED_PARTICLES_ENABLED;
        } else {
            model->m_runtimeFlags |= M2_FLAGS::M2_PARTICLES_ENABLED;
        }
    }

    if (!this->m_scene) {
        this->m_scene = M2CreateScene();
        this->m_scene->m_isWindow = true;
    }

    const uint32_t milliseconds = static_cast<uint32_t>(FloatToInt64(elapsedSec * 1000.0f));

    const bool isStaged = this->IsVisible() && this->GetShownStage();

    if (isStaged) {
        this->m_stage->Prepare();
    } else if (this->m_stage) {
        this->m_stage->Rest();
    }

    // The model of the frame runs scripts, which may close the stage.
    this->m_scene->AdvanceTime(milliseconds);

    if (CSimpleModelStage* const stage = isStaged ? this->GetShownStage() : nullptr) {
        stage->Follow(milliseconds);
    }
}

void CSimpleModel::ReplaceTexture(uint32_t materialID, const char* textureName) {
    if (this->m_model) {
        CStatus status;
        HTEXTURE texture = TextureCreate(textureName, CGxTexFlags(GxTex_LinearMipNearest, 0, 0, 0, 0, 0, 1), &status, 2);
        SysMsgAdd(&status);
        this->m_model->ReplaceTexture(materialID, texture);
        HandleClose(reinterpret_cast<HOBJECT>(texture));
    }
}

void CSimpleModel::SetPosition(const C3Vector& position) {
    this->m_position = position;
}

void CSimpleModel::SetStage(CSimpleModelStage* stage) {
    this->m_stage = stage;

    if (stage) {
        stage->SetFrameAlpha(this->DrawnAlpha() * ONE_OVER_255);
    }

    this->NotifyDrawLayerChanged(DRAWLAYER_ARTWORK);
}
