#include "game/data/db2/CharacterLooks.h"
#include "game/data/db2/CreatureLooks.h"
#include "game/ui/model-frames/CharacterModelBase.h"
#include <memory>
#include <new>
#include <typeinfo>
#include <utility>
#include "engine/ui/frames/CScriptObject.h"
#include "engine/ui/frames/CScriptRegion.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "engine/models/M2Shared.h"
#include "engine/platform/TimeManager.h"
#include "engine/storm/storm.h"
#include "engine/math/C3Vector.h"
#include "third-party/lua-5.1/src/lauxlib.h"
#include "third-party/lua-5.1/src/lua.h"
#include "game/entities/appearance/CharacterComponent.h"
#include "game/entities/appearance/CharacterOutfit.h"
#include <windows.h>
#include "engine/base/Types.h"
#include "game/entities/units/Types.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitAppearance.h"
#include "game/entities/units/UnitState.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/ui/unit-frames/PortraitButton.h"
#include "game/ui/framework/GameUI.h"
#include "game/entities/appearance/Types.h"
#include "game/data/dbc/DBClient.h"
#include "game/data/records/CreatureDisplayInfoRec.h"
#include "game/data/records/CreatureModelDataRec.h"
#include "engine/graphics/camera/Camera.h"
#include "engine/base/Handle.h"
#include "engine/math/geometry/CAaSphere.h"
#include "game/data/cache/CreatureStats_C.h"
#include <cstdint>
#include "engine/ui/script/FrameScript.h"
#include "engine/ui/script/FrameScript_Object.h"
#include "game/ui/framework/ScriptEvents.h"
#include "game/extensions/Tables.h"
#include "game/data/cache/DBCacheInstances.h"

const char* CGCharacterModelBase::s_objectTypeName = "PlayerModel";

int32_t CGCharacterModelBase::s_metatable = LUA_NOREF;

int32_t CGCharacterModelBase::s_objectType;

CDataAllocator CGCharacterModelBase::s_characterModelBaseHeap(sizeof(CGCharacterModelBase), 5);

static BOOL IsUnitDrawable(Unit unit) {
    if (unit.State().m_clientFlags & UNIT_CLIENT_FLAGS::UNIT_CLIENT_FLAG_COMPONENT_INITIALIZATION_PENDING) {
        return 0;
    }

    if (unit.State().m_appearance->m_characterComponent && !unit.State().m_appearance->m_characterComponent->RenderPrep(0)) {
        return 0;
    }

    if (!unit->m_worldModel) {
        return 0;
    }

    return unit->m_worldModel->IsDrawable(0, 1);
}

void CGCharacterModelBase::operator delete(void* ptr) {
    if (ptr) {
        CGCharacterModelBase::s_characterModelBaseHeap.PutData(ptr, nullptr, 0);
    }
}

int32_t CGCharacterModelBase::GetObjectType() {
    if (!CGCharacterModelBase::s_objectType) {
        CGCharacterModelBase::s_objectType = ++FrameScript_Object::s_objectTypes;
    }

    return CGCharacterModelBase::s_objectType;
}

CSimpleFrame* CGCharacterModelBase::Create(CSimpleFrame* parent) {
    STORM_ASSERT_FATAL(sizeof(CGCharacterModelBase) <= CGCharacterModelBase::s_characterModelBaseHeap.m_bytesPerData);

    void* data = CGCharacterModelBase::s_characterModelBaseHeap.GetData(0, typeid(CGCharacterModelBase).name(), SLOG_OBJECT);
    return data ? new (data) CGCharacterModelBase(parent) : nullptr;
}

CGCharacterModelBase::~CGCharacterModelBase() {
    if (this->m_component) {
        CCharacterComponent::FreeComponent(this->m_component);
        this->m_component = nullptr;
    }
}

const char* CGCharacterModelBase::GetObjectTypeName() {
    return CGCharacterModelBase::s_objectTypeName;
}

int32_t CGCharacterModelBase::GetScriptMetaTable() {
    return CGCharacterModelBase::s_metatable;
}

void CGCharacterModelBase::UpdateModel() {
    CSimpleModel::UpdateModel();

    if (!this->m_model) {
        return;
    }

    // A held animation starts once the camera is set, which is the one of a model that stands.
    const bool isHeld = this->m_heldAnimation && this->m_isModelRead;

    if (!isHeld && !this->m_sequenceSet && OsGetAsyncTimeMs() > this->m_sequenceResetTime && this->m_model->GetBoneSequenceId(-1)) {
        this->m_model->SetBoneSequence(-1, ANIM_STAND, -1, 0, 1.0f, 1, 1);
        this->m_sequenceResetTime = 0;
    }

    this->m_sequenceSet = 0;

    if (!this->m_component) {
        return;
    }

    // It is not to be seen before all it wears is there.
    uint32_t ready = this->m_component->RenderPrep(0) & 1;
    CM2Model* model = this->m_component->m_data.model2;

    if (model->m_attachParent) {
        model->m_runtimeFlags = (model->m_runtimeFlags & ~M2_FLAGS::M2_ATTACHED_DRAW_ENABLED) | (ready << M2_BITS::M2_BIT_ATTACHED_DRAW_ENABLED);
        model->m_runtimeFlags = (model->m_runtimeFlags & ~M2_FLAGS::M2_ATTACHED_PARTICLES_ENABLED) | (ready << M2_BITS::M2_BIT_ATTACHED_PARTICLES_ENABLED);
    } else {
        model->m_runtimeFlags = (model->m_runtimeFlags & ~M2_FLAGS::M2_DRAW_ENABLED) | (ready << M2_BITS::M2_BIT_DRAW_ENABLED);
        model->m_runtimeFlags = (model->m_runtimeFlags & ~M2_FLAGS::M2_PARTICLES_ENABLED) | (ready << M2_BITS::M2_BIT_PARTICLES_ENABLED);
    }
}

void CGCharacterModelBase::SetModel(CM2Model* model) {
    // First: a model that is read already may run a script as it is put in place.
    this->m_shownDisplayId = 0;
    this->m_isModelRead = false;

    if (this->m_component) {
        CCharacterComponent::FreeComponent(this->m_component);
        this->m_component = nullptr;
    }

    CSimpleModel::SetModel(model);

    if (model) {
        ExtensionTables::ModelPut(this);
    }
}

int32_t CGCharacterModelBase::HideThis() {
    // The unit may change or go while the frame is hidden: its model is made again.
    if (!this->m_keepsModel || this->HasUnit()) {
        this->SetModel(static_cast<CM2Model*>(nullptr));
    }

    return CSimpleFrame::HideThis();
}

bool CGCharacterModelBase::IsA(int32_t type) {
    return type == CGCharacterModelBase::s_objectType || type == CSimpleModel::s_objectType || type == CSimpleFrame::s_objectType || type == CScriptRegion::s_objectType || type == CScriptObject::s_objectType;
}

bool CGCharacterModelBase::IsA(const char* typeName) {
    return !SStrCmpI(typeName, CGCharacterModelBase::s_objectTypeName, STORM_MAX_STR) || !SStrCmpI(typeName, CSimpleModel::s_objectTypeName, STORM_MAX_STR) || CSimpleFrame::IsA(typeName);
}

CGCharacterModelBase::CGCharacterModelBase(CSimpleFrame* parent) : CSimpleModel(parent) {
    this->m_unitGuid = WOWGUID();
    this->m_sequenceSet = 0;
    this->m_sequenceResetTime = 0;
    this->m_creatureStats = nullptr;
    this->m_component = nullptr;
    this->m_displayId = 0;
    this->m_shownDisplayId = 0;
    this->m_keepsModel = false;
    this->m_isModelRead = false;
    this->m_light.SetLightType(M2LIGHT_DIRECT);
    this->m_light.SetDirection(C3Vector(0.0f, -0.70710599f, -0.70710599f));
    this->m_light.m_dirColor = C3Vector(0.8f, 0.8f, 0.64f);
    this->m_light.m_ambColor = C3Vector(0.7f, 0.7f, 0.7f);
    this->m_light.SetDirection(C3Vector(0.0f, 1.0f, 0.0f));
    this->m_light.SetVisible(1);
}

CM2Model* CGCharacterModelBase::GetDuplicateUnitCharacterModel(Unit unit) {
    if (!unit) {
        return nullptr;
    }

    return this->GetScene()->DuplicateModel(unit->m_worldModel, 0);
}

void CGCharacterModelBase::OnModelLoaded(CM2Model* model) {
    CSimpleModel::OnModelLoaded(model);
    this->ConfigureCamera();

    // A script may have put another one in its place, which goes through here by itself.
    if (this->m_model != model) {
        return;
    }

    this->m_isModelRead = true;

    if (this->m_heldAnimation) {
        model->SetBoneSequence(M2_KEY_BONE_NONE, this->m_heldAnimation->id, this->m_heldAnimation->variation, 0, 1.0f, 0, 1);
    }
}

void CGCharacterModelBase::SetCameraByIndex(uint32_t index) {
    // In the 3.3.5 files of the characters the places of the two cameras are their kinds.
    if (index < NUM_OBJECT_CAMERAS && this->m_model && this->m_model->IsLoaded(0, 0) && CharacterLooks::IsBodyFile(this->m_model->m_shared->m_fileName) && this->m_model->HasCamera(index)) {
        this->SetCameraByID(index);
        return;
    }

    CSimpleModel::SetCameraByIndex(index);
}

void CGCharacterModelBase::SetCreature(const CreatureStats_C* stats) {
    this->m_unitGuid = WOWGUID();
    this->m_creatureStats = stats;
    this->m_displayId = 0;

    if (this->MakesAtOnce() && stats) {
        this->SetUpModel(stats);
    }
}

int32_t CGCharacterModelBase::ShowThis() {
    if (!this->IsVisible()) {
        if (this->m_unitGuid != WOWGUID()) {
            Unit unit = Unit::Find(this->m_unitGuid);

            if (unit) {
                this->SetUpModel(unit);
                return CSimpleFrame::ShowThis();
            }
        } else if (!this->m_keepsModel || !this->m_model) {
            this->MakeAsked();
        }
    }

    return CSimpleFrame::ShowThis();
}

BOOL CGCharacterModelBase::IsDrawable() {
    if (!this->m_model || !this->m_model->IsDrawable(0, 1)) {
        return 0;
    }

    Unit unit = Unit::Find(this->m_unitGuid);

    if (unit && !IsUnitDrawable(unit)) {
        return 0;
    }

    return 1;
}

void CGCharacterModelBase::RotateModel(float facing) {
    // It turns on its feet, but for one whose animation is held.
    if (!this->m_heldAnimation && this->m_model && this->m_model->IsLoaded(0, 0)) {
        uint32_t sequence = 0;

        if (facing > this->m_facing) {
            sequence = 12;
        } else if (facing < this->m_facing) {
            sequence = 11;
        }

        if (this->m_model->HasSequence(sequence) && sequence != this->m_model->GetBoneSequenceId(-1)) {
            this->m_model->SetBoneSequence(-1, sequence, -1, 0, 1.0f, 1, 1);
        }
    }

    this->m_sequenceSet = 1;
    this->m_sequenceResetTime = OsGetAsyncTimeMs() + 100;
    this->m_facing = facing;
}

void CGCharacterModelBase::RefreshUnit(WOWGUID guid) {
    this->m_unitGuid = guid;
    this->m_creatureStats = nullptr;

    // Without a unit there is nothing to take the place of the display.
    if (guid != WOWGUID()) {
        this->m_displayId = 0;
    }

    if (this->IsVisible()) {
        Unit unit = Unit::Find(guid);

        if (unit) {
            this->SetUpModel(unit);
        }
    } else if (this->m_keepsModel && this->HasUnit()) {
        // What was kept is not to be seen in place of a unit that is not there when the frame is shown.
        this->SetModel(static_cast<CM2Model*>(nullptr));
    }
}

void CGCharacterModelBase::SetUpModel(Unit unit) {
    if (!ReadyModelForUI(unit, UI_MODEL_UPDATE_ALL)) {
        return;
    }

    CM2Model* model = this->GetDuplicateUnitCharacterModel(unit);

    if (!model) {
        return;
    }

    model->EnsureInitialized();

    CCharacterComponent::RemoveVisuals(model);
    this->SetModel(model);
    this->SetFrameAlpha(static_cast<uint8_t>(unit->GetBaseAlpha() * 255.0f));

    if (!this->m_heldAnimation) {
        model->SetBoneSequence(M2_KEY_BONE_NONE, ANIM_STAND, M2_RANDOM_VARIATION, 0, 1.0f, 1, 1);
    }

    for (CM2Model* attached = model->m_attachList; attached; attached = attached->m_attachNext) {
        if (attached->m_attachmentId == MODEL_ATTACHMENT_ID::ATTACH_HANDL) {
            CCharacterComponent::ComponentCloseFingers(model, COMP_HAND_LEFT);
            break;
        }
    }

    for (CM2Model* attached = model->m_attachList; attached; attached = attached->m_attachNext) {
        if (attached->m_attachmentId == MODEL_ATTACHMENT_ID::ATTACH_HANDR) {
            CCharacterComponent::ComponentCloseFingers(model, COMP_HAND_RIGHT);
            break;
        }
    }

    model->Release();
}

void CGCharacterModelBase::SetUpModel(const CreatureStats_C* stats) {
    if (stats) {
        this->ShowDisplay(stats->m_displayId[0]);
    }
}

void CGCharacterModelBase::ShowDisplay(uint32_t displayId) {
    const CreatureDisplayRow* displayRec = CreatureLooks::FindDisplay(static_cast<int32_t>(displayId));

    if (!displayRec) {
        return;
    }

    const CreatureModelRow* modelRec = CreatureLooks::ModelOf(*displayRec);

    if (!modelRec) {
        return;
    }

    CM2Model* model = this->GetScene()->CreateModel(modelRec->modelName, 0);

    if (!model) {
        return;
    }

    if (this->m_displayId) {
        // As a creature of the world, which has the meshes its row names.
        CCharacterComponent::ApplyMonsterGeosets(model, displayRec);
    }

    CCharacterComponent::ReplaceMonsterSkin(model, displayRec, modelRec);
    this->SetModel(model);

    // Unless a script put another one in its place meanwhile.
    if (this->m_model == model) {
        this->m_shownDisplayId = displayId;

        if (this->m_displayId || this->WearsOutfit()) {
            this->DressDisplay();
        }
    }

    if (!this->m_heldAnimation) {
        model->SetBoneSequence(M2_KEY_BONE_NONE, ANIM_STAND, M2_RANDOM_VARIATION, 0, 1.0f, 1, 1);
    }

    model->Release();
}

bool CGCharacterModelBase::MakesAtOnce() {
    return this->m_keepsModel || this->IsVisible();
}

void CGCharacterModelBase::MakeAsked() {
    if (this->m_creatureStats) {
        this->SetUpModel(this->m_creatureStats);
    } else if (this->m_displayId) {
        this->ShowDisplay(this->m_displayId);
    }
}

bool CGCharacterModelBase::HasUnit() const {
    return this->m_unitGuid != WOWGUID();
}

bool CGCharacterModelBase::WearsOutfit() const {
    return this->m_outfit && !this->HasUnit() && this->m_model && this->m_shownDisplayId && this->m_shownDisplayId == this->m_outfit->displayId;
}

void CGCharacterModelBase::DressDisplay() {
    CharacterOutfits::TakeOff(this->m_component);
    const CreatureDisplayRow* display = CreatureLooks::FindDisplay(static_cast<int32_t>(this->m_shownDisplayId));
    const CreatureModelRow* body = display ? CreatureLooks::ModelOf(*display) : nullptr;

    if (!body) {
        return;
    }

    if (this->WearsOutfit()) {
        this->m_component = CharacterOutfits::Dress(*this->m_model, body, this->m_outfit->outfit);
    } else if (const CreatureExtraRow* extra = CreatureLooks::ExtraOf(display)) {
        this->m_component = CharacterOutfits::DressByRow(*this->m_model, body, *extra);
    } else {
        this->m_component = CharacterOutfits::Bare(*this->m_model, body);
    }
}

void CGCharacterModelBase::SetDisplay(uint32_t displayId) {
    this->m_unitGuid = WOWGUID();
    this->m_creatureStats = nullptr;
    this->m_displayId = displayId;

    if (!displayId) {
        this->SetModel(static_cast<CM2Model*>(nullptr));
    } else if (this->MakesAtOnce()) {
        this->ShowDisplay(displayId);
    }
}

void CGCharacterModelBase::ClearModel() {
    this->m_displayId = 0;
    this->SetModel(static_cast<CM2Model*>(nullptr));
}

void CGCharacterModelBase::SetOutfit(std::unique_ptr<const ModelOutfit> outfit) {
    const bool wasWorn = this->WearsOutfit();
    this->m_outfit = std::move(outfit);

    if (this->WearsOutfit()) {
        this->DressDisplay();
    } else if (wasWorn) {
        // What the outfit showed and painted cannot be taken back from the model: another one is made.
        this->ShowDisplay(this->m_shownDisplayId);
    }
}

bool CGCharacterModelBase::WearAgain() {
    if (this->HasUnit() || !this->m_model || !this->m_shownDisplayId || !(this->m_displayId || this->WearsOutfit())) {
        return false;
    }

    this->ShowDisplay(this->m_shownDisplayId);
    return true;
}

void CGCharacterModelBase::HoldAnimation(const std::optional<HeldAnimation>& animation) {
    this->m_heldAnimation = animation;

    // A model that is not read yet starts with it then. Without one, the next update puts standing back.
    if (animation && this->m_isModelRead) {
        this->m_model->SetBoneSequence(M2_KEY_BONE_NONE, animation->id, animation->variation, 0, 1.0f, 1, 1);
    }
}

void CGCharacterModelBase::KeepModel(bool keep) {
    if (keep == this->m_keepsModel) {
        return;
    }

    this->m_keepsModel = keep;

    if (this->IsVisible()) {
        return;
    }

    if (!keep) {
        this->SetModel(static_cast<CM2Model*>(nullptr));
    } else if (!this->HasUnit()) {
        this->MakeAsked();
    }
}

bool CGCharacterModelBase::IsModelReady() {
    return this->m_isModelRead && this->IsDrawable() && (!this->m_component || this->m_component->RenderPrep(0));
}

void CGCharacterModelBase::ForgetGiven() {
    this->HoldAnimation(std::nullopt);
    this->KeepModel(false);

    if (this->m_displayId) {
        this->ClearModel();
    }

    this->SetOutfit(nullptr);
}

void CGCharacterModelBase::ConfigureCamera() {
    this->SetCameraByID(CAMERA_PAPERDOLL);
    HCAMERA camera;

    if (this->m_camera) {
        float facing = this->m_facing;
        CM2Model* model = this->m_model;
        model->m_refCount++;
        this->m_facing = 0.0f;
        this->UpdateModel();
        this->m_facing = facing;
        const bool isStillShown = this->m_model == model;
        model->Release();

        // What a script put in its place has a camera of its own.
        if (!isStillShown) {
            return;
        }

        this->m_model->SetAnimating(1);
        this->GetScene()->Animate(C3Vector(0.0f, 0.0f, 0.0f));
        camera = CameraDuplicate(this->m_camera);
    } else {
        CAaSphere bounds = this->m_model->GetBoundingSphere();
        camera = CameraCreate();
        DataMgrSetFloat(reinterpret_cast<HDATAMGR>(camera), 4, 0.5f);
        DataMgrSetCoord(reinterpret_cast<HDATAMGR>(camera), 8, bounds.c, 0);
        DataMgrSetCoord(reinterpret_cast<HDATAMGR>(camera), 7, C3Vector(5.5555558f, 0.0f, 2.4166667f), 0);
        DataMgrSetFloat(reinterpret_cast<HDATAMGR>(camera), 3, 0.027777778f);
    }

    this->SetCamera(camera);
    HandleClose(reinterpret_cast<HOBJECT>(camera));
}

void CGCharacterModelBase::DestroyScriptMetaTable() {
    luaL_unref(FrameScript_GetContext(), LUA_REGISTRYINDEX, CGCharacterModelBase::s_metatable);
    CGCharacterModelBase::s_metatable = LUA_NOREF;
}

void CGCharacterModelBase::CreateScriptMetaTable() {
    CGCharacterModelBase::s_metatable = FrameScript_Object::CreateScriptMetaTable(FrameScript_GetContext(), &CGCharacterModelBase::RegisterScriptMethods);
}

static int32_t Script_SetCreature(lua_State* L) {
    CGCharacterModelBase* model = static_cast<CGCharacterModelBase*>(FrameScript_GetObjectThis(L, CGCharacterModelBase::GetObjectType()));

    if (!lua_isnumber(L, 2)) {
        luaL_error(L, "Usage: SetCreature(creatureID)");
        return 0;
    }

    WOWGUID guid = WOWGUID();
    CreatureStats_C* stats = g_creatureDBCache.GetRecord(lua_tointeger(L, 2), guid, nullptr, nullptr, false);

    if (stats) {
        model->SetCreature(stats);
    }

    return 0;
}

static int32_t Script_ClearModel(lua_State* L) {
    static_cast<CGCharacterModelBase*>(FrameScript_GetObjectThis(L, CGCharacterModelBase::GetObjectType()))->ClearModel();
    return 0;
}

static int32_t Script_SetRotation(lua_State* L) {
    CGCharacterModelBase* model = static_cast<CGCharacterModelBase*>(FrameScript_GetObjectThis(L, CGCharacterModelBase::GetObjectType()));

    if (!lua_isnumber(L, 2)) {
        luaL_error(L, "Usage: SetRotation(rotation (in radians))");
        return 0;
    }

    model->RotateModel(static_cast<float>(lua_tonumber(L, 2)));
    return 0;
}

static int32_t Script_ModelSetUnit(lua_State* L) {
    CGCharacterModelBase* model = static_cast<CGCharacterModelBase*>(FrameScript_GetObjectThis(L, CGCharacterModelBase::GetObjectType()));

    if (!lua_isstring(L, 2)) {
        luaL_error(L, "Usage: SetUnit(\"unit\")");
        return 0;
    }

    WOWGUID guid = GetGuidByKeyword(lua_tolstring(L, 2, nullptr));

    if (guid != WOWGUID()) {
        model->RefreshUnit(guid);
    }

    return 0;
}

static int32_t Script_RefreshUnit(lua_State* L) {
    CGCharacterModelBase* model = static_cast<CGCharacterModelBase*>(FrameScript_GetObjectThis(L, CGCharacterModelBase::GetObjectType()));
    model->RefreshUnit(model->m_unitGuid);
    return 0;
}

static FrameScript_Method s_ScriptMethods[] = {
    { "SetUnit", &Script_ModelSetUnit },
    { "SetCreature", &Script_SetCreature },
    { "RefreshUnit", &Script_RefreshUnit },
    { "SetRotation", &Script_SetRotation },
    // In place of the one of every model.
    { "ClearModel", &Script_ClearModel },
};

void CGCharacterModelBase::RegisterScriptMethods(lua_State* L) {
    CSimpleModel::RegisterScriptMethods(L);
    FrameScript_Object::FillScriptMethodTable(L, s_ScriptMethods, sizeof(s_ScriptMethods) / sizeof(s_ScriptMethods[0]));
}
