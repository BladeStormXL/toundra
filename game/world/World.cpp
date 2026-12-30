#include "game/world/buildings/BuildingData.h"
#include "game/world/buildings/BuildingDraw.h"
#include "game/world/doodads/ModelScene.h"
#include "engine/base/HookPoint.h"
#include "game/world/World.h"
#include "game/world/map/MapDefs.h"
#include <cfloat>
#include <cstdlib>
#include <new>
#include <algorithm>
#include <cmath>
#include "engine/core/files/SFile2-Core.h"
#include "engine/core/streaming/Streaming.h"
#include "engine/base/Handle.h"
#include "engine/base/RCString.h"
#include "engine/console/ConsoleCommand.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/GraphicsQuality.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/CGxMatrixStack.h"
#include "engine/graphics/device/gpu-resources/CGxVertexPC.h"
#include "engine/math/geometry/CWFrustum.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/device/Types.h"
#include "engine/graphics/util/Gxu.h"
#include "engine/graphics/util/GxuLight.h"
#include "engine/graphics/util/GxuScene.h"
#include "engine/models/DetailLevels.h"
#include "engine/models/M2Cache.h"
#include "engine/models/M2Light.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "engine/models/M2Shared.h"
#include "engine/models/data/ModelData.h"
#include "engine/platform/System.h"
#include "engine/platform/TimeManager.h"
#include "engine/services/AsyncFile.h"
#include "engine/services/SysMessage.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/graphics/shader-effects/CShaderEffect.h"
#include "engine/graphics/shader-effects/ShaderEffectManager.h"
#include "engine/graphics/shader-effects/ShadowCache.h"
#include "engine/storm/storm.h"
#include "engine/storm/stpl.h"
#include "engine/math/C2Vector.h"
#include "engine/math/C3Vector.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/geometry/C4Plane.h"
#include "engine/math/c4vector.h"
#include "engine/math/geometry/CAaBox.h"
#include "engine/math/geometry/CAaSphere.h"
#include "engine/math/geometry/CBoundingBox.h"
#include "engine/math/geometry/CFacet.h"
#include "engine/math/geometry/CFrustum.h"
#include "engine/math/cmath.h"
#include "engine/math/geometry/CRect.h"
#include "engine/math/geometry/CiRect.h"
#include "game/world/queries/AaBsp.h"
#include "game/app/Client.h"
#include "game/data/records/AreaTableRec.h"
#include "game/data/records/MapRec.h"
#include "game/data/records/WMOAreaTableRec.h"
#include "game/world/liquid/Liquid.h"
#include "game/app/ArrivalHold.h"
#include "game/app/LoadingScreen.h"
#include "game/entities/movement/Movement_C.h"
#include "game/entities/players/Player.h"
#include "game/entities/players/PlayerState.h"
#include <cstdint>
#include <windows.h>
#include "engine/base/Types.h"
#include "game/entities/units/UnitState.h"
#include "game/entities/objects/WGUID.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/world/camera/Camera.h"
#include "game/ui/framework/WorldFrame.h"
#include "game/world/Barrier.h"
#include "game/world/liquid/CChunkLiquid.h"
#include "game/world/map/CMapBaseObjLink.h"
#include "game/world/buildings/CPortalView.h"
#include "game/world/queries/CWorldMath.h"
#include "game/world/queries/QueryAhead.h"
#include "game/world/visibility/CWorldOcclusion.h"
#include "game/world/buildings/ClipInfo.h"
#include "game/world/lighting/DayNight__DNInfo.h"
#include "game/world/doodads/DetailDoodad.h"
#include "game/world/time/FrameTime.h"
#include "game/world/liquid/LiquidEnvironment.h"
#include "game/world/liquid/LiquidGeomFactories.h"
#include "game/world/map/CMap.h"
#include "game/world/terrain/CMapChunk.h"
#include "game/world/terrain/CoarseGroundDraw.h"
#include "game/world/doodads/MapDoodadDef.h"
#include "game/world/map/MapEntity.h"
#include "game/world/lighting/MapLight.h"
#include "game/world/map/MapLoad.h"
#include "game/world/terrain/MapLowDetail.h"
#include "game/world/buildings/CMapObj.h"
#include "game/world/buildings/MapObjDef.h"
#include "game/world/buildings/MapObjGroup.h"
#include "game/world/terrain/MapRenderChunk.h"
#include "game/world/weather/MapWeather.h"
#include "game/world/liquid/Particulate.h"
#include "game/world/shadows/ShadowQuery.h"
#include "game/world/visibility/SortTable.h"
#include "game/world/map/Types.h"
#include "game/world/WorldParam.h"
#include "game/world/visibility/WorldView.h"
#include "game/ui/map/MinimapFrame.h"
#include <malloc.h>
#include <cstdio>
#include "engine/console/IConsole.h"
#include "engine/math/CImVector.h"
#include "game/world/map/CMap.h"
#include "game/entities/units/Types.h"
#include "game/world/lighting/WorldLightingConstants.h"
#include "game/world/lighting/ZoneLights.h"
#ifdef TOUNDRA_DEBUG_FEATURES
#include "game/app/DebugFeatures.h"
#endif
#include <cstring>
#include "game/entities/objects/Object_C.h"
#include "game/world/shadows/ProjectTex.h"
#include <malloc.h>
#include "engine/base/ObjectAlloc.h"
#include "engine/base/Status.h"
#include "engine/graphics/device/gpu-resources/CGxBuf.h"
#include "engine/graphics/device/gpu-resources/CGxPool.h"
#include "engine/graphics/device/gpu-resources/CGxTexFlags.h"
#include "engine/platform/Processor.h"
#include "engine/math/C33Matrix.h"
#include "engine/math/C34Matrix.h"
#include "engine/math/geometry/C3Segment.h"
#include "engine/math/NTempest.h"
#include "game/data/Tables.h"
#include "game/world/lighting/DayNight.h"
#include "game/world/map/FVBBList.h"
#include "game/world/terrain/CMapArea.h"
#include "game/world/map/MapBaseObj.h"
#include "game/world/liquid/MapChunkLiquid.h"
#include "game/world/liquid/WaterRipple.h"
#include "game/world/World.h"
#include "game/data/records/TerrainTypeRec.h"

static const int32_t MAX_SOUND_EXT_LEVEL = 9999;
static const int32_t MIN_SOUND_EXT_LEVEL = 2;

static float s_preloadX = FLT_MAX;

static float s_preloadY = FLT_MAX;

static uint32_t s_preloadCount;

float CWorld::s_unk_ADEEE4 = 0.94f;

float CWorld::detailDoodadDist = 70.0f;

int32_t World::lodMax = 3;

int32_t World::lodMin = 2;

C44Matrix World::idMat;

TSExplicitList<SWModelFadeout, &SWModelFadeout::m_link> s_fadeoutList;

TSExplicitList<SWModelFadeout, &SWModelFadeout::m_link> s_fadeoutDataPool;

int32_t CWorld::bShowSimpleDoodads;

int32_t CWorld::bLoadSimpleDoodads;

Weather* World::s_weather;

Particulate* CWorld::particulate;

CM2Scene* World::s_m2Scene;

int32_t CWorld::shadowMipLevel;

HTEXTURE CWorld::shadowModTexture;

int32_t CWorld::s_worldPoolUsage;

int32_t CWorld::terrainAlphaBitDepth;

int32_t CWorld::enableLayerCnt;

float CWorld::farFog;

int32_t CWorld::detailDoodadAlphaRef;

int32_t CWorld::detailDoodadTest;

float World::groundEffectDistValueSqr;

WorldStatus CWorld::status;

int32_t CWorld::chunkCnt;

int32_t CWorld::frameCnt;

int32_t CWorld::s_elapsedTicks;

float CWorld::s_elapsedTimeSec;

uint32_t CWorld::enables;

uint32_t CWorld::enables2;

#ifdef TOUNDRA_DEBUG_FEATURES
// Port: see World.h.
uint32_t CWorld::debugEnables;

bool CWorld::NoPortalCulling() {
    return (CWorld::debugEnables & DebugEnables::DebugEnable_NoPortalCulling) != 0;
}

void CWorld::SetNoPortalCulling(bool on) {
    if (on) {
        CWorld::debugEnables |= DebugEnables::DebugEnable_NoPortalCulling;
    } else {
        CWorld::debugEnables &= ~DebugEnables::DebugEnable_NoPortalCulling;
    }
}

#endif

uint32_t CWorld::m_M2PassMask;

uint32_t CWorldScene::s_unused_CD8624;

uint32_t CWorldScene::s_unused_CD8774;

float CWorld::s_unk_CD7758;

static float profTimes[30];

static int32_t profIdx;

int32_t s_disableAreaAmbient;

static void (*s_FrameCntCallback)();

static C2Vector s_texVectSpeed[8] = { C2Vector(-1.0f, 0.0f), C2Vector(-1.0f, 1.0f), C2Vector(0.0f, 1.0f), C2Vector(1.0f, 1.0f), C2Vector(1.0f, 0.0f), C2Vector(1.0f, -1.0f), C2Vector(0.0f, -1.0f), C2Vector(-1.0f, -1.0f) };

CAaBox CWorld::s_groupAreaOfInterest;

CAaBox CWorld::s_objectAreaOfInterest;

static TSGrowableArray<CM2Model*> s_unk_CD77B8;

CiRect CWorld::chunkRect;

CiRect CWorld::gbChunkRect;

CiRect CWorld::gbChunkRectOld;

C4Vector World::texVect[8];

double World::texTime;

uint32_t CWorld::shadowColor;

float World::s_horizonFarClipScale = 1.0f;

float World::s_nearClip = 0.2f;

static CM2Model* s_unk_CD7734;

static CM2Model* s_unk_CD7738;

int32_t World::s_detailDoodadDensity;

float World::s_prevFarClip;

float World::farClip;

float World::viewDistance;

int32_t World::s_texCacheDirty = 1;

float s_viewerLiquidDepth;


int32_t CWorldScene::frustumIndex;

C3Vector CWorldScene::s_frustumCorners[8];

CWFrustum CWorldScene::frustumStack[32];

C4Plane CWorldScene::camPlaneXY;

CSortTable CWorldScene::sortTable;

CALLBACK_FUNC World::s_loadProgressCallback;

void* World::s_loadProgressParam;

TSGrowableArray<CPortalView> CWorldScene::s_exteriorPortalViews;

TSGrowableArray<CPortalView> CWorldScene::s_portalViews;

static CImVector s_shadowModPixels[64];

C3Vector World::s_currentWorldPos;

C44Matrix CWorldScene::s_clipBufferMatrix;

CBarrier CWorldScene::s_barrier;

C44Matrix CWorldScene::projMatrix;

uint32_t CWorldScene::nDoodadsRendered;

float CWorldScene::s_clipBuffer[384];

C3Vector CWorldScene::camVec;

C4Plane CWorldScene::camPlane;

CPortalView CWorldScene::s_worldPortalView;

CPortalView CWorldScene::frustumPortalView;

C44Matrix CWorldScene::s_viewProjMatrix;

C44Matrix CWorldScene::viewMatrix;

const char* CWorldScene::s_interiorSkybox;

int32_t CWorldScene::s_interiorGroupRendered;

CMapObjDef* CWorldScene::s_viewerMapObjDef;

float CWorldScene::s_lodFarClip;

CAaBox CWorldScene::boundingBox;

CBoundingBox CWorldScene::viewPort;

C4Vector CWorldScene::s_viewProjW;

TSGrowableArray<uint32_t> CWorldScene::s_viewerMapObjGroups;

CiRect CWorldScene::s_frustumChunkRect;

CFrustum CWorldScene::s_clipFrustum;

BOOL CWorldScene::s_hasPendingExteriorGroups;

WOWGUID s_highlightedObjectGuid;

uint32_t CWorldScene::s_chunksRendered;

float CWorldScene::s_occlusionNearDepth;

float CWorldScene::s_occlusionFarDepth;

CMapObjDef* CWorldScene::s_viewerMovedMapObjDef;

TSGrowableArray<uint32_t> CWorldScene::s_viewerMovedMapObjGroups;

C44Matrix CWorldScene::camTransportView;

int32_t (*World::s_objectCollisionCallback)(WOWGUID* guid, uintptr_t param, World::ObjectCollisionData* data, uint32_t flags);

/// Whether a model is the one of the creatures that only a script sees, in any folder.
static bool IsInvisibleStalker(const CM2Model& model) {
    static const uint32_t s_number = SFile::Identify("Creature\\InvisibleStalker\\InvisibleStalker.m2").number;
    return !SStrCmpI("InvisibleStalker.m2", model.m_shared->m_fileNameWithoutPath, STORM_MAX_STR) || (s_number && model.m_shared->m_fileNumber == s_number);
}

C44Matrix CWorldScene::camTransportMtx;

WOWGUID CWorldScene::camTransportGUID;

bool World::MapIsDungeon() {
    return CMap::bDungeon != 0;
}

void World::SetLoadProgressCallback(CALLBACK_FUNC callback, void* param) {
    World::s_loadProgressCallback = callback;
    World::s_loadProgressParam = param;
}

int32_t World::QueryObjectLiquid(CMapEntity* entity, int32_t* liquidType, float* height, int32_t* unknown4) {
    if (!entity) {
        return 0;
    }

    STORM_ASSERT(entity->GetType() & CMapBaseObj::Type_Entity);

    if (!(entity->staticFlags & MAP_STATIC_FLAGS::MAP_STATIC_FLAG_IN_LIQUID)) {
        return 0;
    }

    *height = entity->liquidHeight;
    *liquidType = entity->liquidType;
    *unknown4 = 0;

    return 1;
}

int32_t World::QueryObjectLiquidFlags(CMapEntity* entity, int32_t* flag8, int32_t* flag9) {
    if (!entity) {
        return 0;
    }

    STORM_ASSERT(entity->GetType() & CMapBaseObj::Type_Entity);

    if (!(entity->staticFlags & MAP_STATIC_FLAGS::MAP_STATIC_FLAG_IN_LIQUID)) {
        return 0;
    }

    *flag8 = (entity->staticFlags & MAP_STATIC_FLAGS::MAP_STATIC_FLAG_LIQUID_RIPPLES) != 0;
    *flag9 = (entity->staticFlags & MAP_STATIC_FLAGS::MAP_STATIC_FLAG_LIQUID_SPLASHES) != 0;

    return 1;
}

void World::FindOrCreateDestructibleProxy(CDestructibleProxy* proxy) {
    CDestructibleProxy::FindOrCreate(proxy);
}

void World::FreeDestructibleProxy(CDestructibleProxy* proxy) {
    CDestructibleProxy::FreeMatching(proxy);
}

void World::SetObjectCollisionCallback(int32_t (*callback)(WOWGUID* guid, uintptr_t param, ObjectCollisionData* data, uint32_t flags)) {
    World::s_objectCollisionCallback = callback;
}

int32_t World::QueryLiquidStatus(C3Vector* pos, int32_t* liquidType, float* height) {
    int32_t unknown4 = 0;
    return CMap::QueryLiquidStatus(pos, liquidType, height, &unknown4, 0);
}

int32_t World::QueryLiquidSounds(CMapEntity* entity, float radius, TSGrowableArray<World::LiquidQueryResult>& results) {
    if (entity->staticFlags & MAP_STATIC_FLAGS::MAP_STATIC_FLAG_INSIDE) {
        uint32_t distance = MAX_SOUND_EXT_LEVEL;
        entity->QueryLiquidSounds(results, &distance);

        if (distance < MIN_SOUND_EXT_LEVEL) {
            CMap::QueryLiquidSounds(&entity->position, radius, results);
        }

        return 1;
    }

    CMap::QueryLiquidSounds(&entity->position, radius, results);

    return 1;
}

void World::CreateWaterRipple(const C3Vector& pos, float facing, float size, float life, float width, float growth, int32_t type, int32_t player) {
    STORM_ASSERT(life >= 0.0f);

    CMap::CreateWaterRipple(pos, facing, size, life, width, growth, type, player);
}

void World::SetHorizonFarClipScale(float scale) {
    World::s_horizonFarClipScale = scale;
}

static void UpdateShadowGxTex(EGxTexCommand command, uint32_t width, uint32_t height, uint32_t face, uint32_t level, void* userArg, uint32_t& texelStrideInBytes, const void*& texels) {
    switch (command) {
        case GxTex_Latch:
            texelStrideInBytes = 4 * width;
            texels = userArg;
            break;

        default:
            break;
    }
}

void CWorld::UpdateTextureCacheBudget() {
    if (!World::s_texCacheDirty) {
        return;
    }

    World::s_texCacheDirty = 0;

    uint32_t baseMip = g_theGxDevicePtr->DeviceBaseMipLevel();
    int32_t farClip = static_cast<int32_t>(World::farClip);
    int32_t megabytes;

    if (baseMip) {
        megabytes = farClip <= 177 ? 16 : 32;
    } else {
        megabytes = farClip <= 727 ? 64 : 128;
    }

    g_theGxDevicePtr->TexSetCacheSize(megabytes << 20);
}

int32_t World::QueryCameraFog(SMOFog* fog, CMapObjDef** mapObjDef, uint8_t* found, TSGrowableArray<uint32_t>** groups, float* distance) {
    Player player = ClntObjMgrGetActivePlayerObj();

    if (player && (player.PlayerData().playerFlags & PLAYER_FLAGS::PLAYER_FLAG_GHOST)) {
        return 0;
    }

    *distance = FLT_MAX;
    return CMapEntity::QueryCameraFog(fog, mapObjDef, found, groups, distance);
}

int32_t World::SceneCamLiquidStatus(float* depth) {
    if (depth) {
        *depth = s_viewerLiquidDepth;
    }

    return s_liquidTypeId;
}

HOOK_KEPT // draws the world
void CWorld::Render(const C3Vector& cameraPos, float time) {
    CWorldScene::Render(cameraPos, time);
    CheckAndSendBotDetected();
}

int32_t World::QueryObjectInside(CMapEntity* entity) {
    if (!entity) {
        return 0;
    }

    STORM_ASSERT(entity->GetType() & CMapBaseObj::Type_Entity);
    return entity->QueryInterior();
}

void CBarrier::SetViewerPos(const C3Vector& position) {
    CWorldScene::s_barrier.m_viewerPos = position;
}

HOOK_KEPT // draws the world
void CWorldScene::RenderParticulate() {
    if ((CWorld::enables & Enables::Enable_Particulates) && s_liquidTypeId) {
        CWorld::particulate->Render();
    }
}

int32_t World::ObjectIsDrawable(CMapBaseObj* baseObj) {
    STORM_ASSERT(baseObj);

    if (baseObj->GetType() & CMapBaseObj::Type_MapObjDef) {
        return static_cast<CMapObjDef*>(baseObj)->IsAllDrawable();
    }

    if (!(baseObj->GetType() & CMapBaseObj::Type_DoodadDef)) {
        return 0;
    }

    CM2Model* model = static_cast<CMapStaticEntity*>(baseObj)->model;

    if (!model) {
        return 1;
    }

    return model->IsDrawable(0, 0);
}

int32_t World::ObjectIsLoaded(CMapBaseObj* baseObj) {
    STORM_ASSERT(baseObj);

    if (baseObj->GetType() & CMapBaseObj::Type_MapObjDef) {
        CMapObjDef* mapObjDef = static_cast<CMapObjDef*>(baseObj);

        if (!mapObjDef->IsAllLoaded()) {
            return 0;
        }

        return mapObjDef->mapObj->IsAllLoaded();
    }

    if (!(baseObj->GetType() & CMapBaseObj::Type_DoodadDef)) {
        return 0;
    }

    CM2Model* model = static_cast<CMapStaticEntity*>(baseObj)->model;

    if (!model) {
        return 1;
    }

    return model->IsLoaded(0, 0);
}

bool World::GetTris(const CAaBox& box, World::TriData* triData, uint32_t flags) {
    return CMap::QueryTris(box, triData, flags);
}

uint32_t World::GetIntersectingDoodadModels(CM2Model** models, uint32_t maxModels, const CAaBox& box, uint32_t flags) {
    return CMap::QueryIntersectingModels(models, maxModels, box, flags);
}

void World::ProjectTextureCallback(const CAaBox& box, const CImVector& color, int32_t index, void* param, BOOL forceProjection) {
    if (forceProjection || (CWorld::enables2 & Enable_ProjectedTextures)) {
        ProjectTex2dDrawShaderEffect(box, color, WORLD_QUERY_RENDER_MASK, index ? PROJECT_TEX_MATERIAL_COLOR : PROJECT_TEX_NONE, 0.4f);
    }
}

void World::ObjectSetAlwaysExterior(CMapBaseObj* baseObj, BOOL enable) {
    STORM_ASSERT(baseObj);

    if (enable) {
        baseObj->flags = static_cast<MapObjFlag>(baseObj->flags | MAPOBJ_FLAG_NO_MAPOBJ_LINK);
    } else {
        baseObj->flags = static_cast<MapObjFlag>(baseObj->flags & ~MAPOBJ_FLAG_NO_MAPOBJ_LINK);
    }
}

int32_t World::ObjectMoveDoodads(CMapBaseObj* source, uint16_t doodadSet, CMapBaseObj* target, uint16_t targetDoodadSet) {
    if (!(source->GetType() & CMapBaseObj::Type_MapObjDef) || !(source->flags & MAPOBJ_FLAG_PREPARED) || !(target->GetType() & CMapBaseObj::Type_MapObjDef) || !(target->flags & MAPOBJ_FLAG_PREPARED)) {
        return 0;
    }

    return CMapObjDef::MoveDoodadDefs(static_cast<CMapObjDef*>(source), doodadSet, static_cast<CMapObjDef*>(target), targetDoodadSet);
}

void World::ObjectSetDoodadEmittersIgnoresDistance(CMapBaseObj* object, BOOL ignore, uint16_t doodadSet) {
    if (object->GetType() & CMapBaseObj::Type_MapObjDef) {
        CMapObjDef::SetDoodadEmittersIgnoresDistance(static_cast<CMapObjDef*>(object), ignore, doodadSet);
    }
}

void World::ObjectSetDoodadsEnabled(CMapBaseObj* object, BOOL enable, uint16_t doodadSet) {
    if (object->GetType() & CMapBaseObj::Type_MapObjDef) {
        CMapObjDef::SetDoodadsEnabled(static_cast<CMapObjDef*>(object), enable, doodadSet);
    }
}

void World::ObjectSetSequence(CMapEntity* baseObj, uint32_t sequence, int32_t unknown3, int32_t specialDoodadSet) {
    STORM_ASSERT(baseObj);

    if (baseObj->GetType() & CMapBaseObj::Type_MapObjDef) {
        reinterpret_cast<CMapObjDef*>(baseObj)->SetSequence(sequence, unknown3, static_cast<uint16_t>(specialDoodadSet));
    } else if (baseObj->GetType() & CMapBaseObj::Type_DoodadDef) {
        STORM_ASSERT(specialDoodadSet==0);

        if (baseObj->model) {
            baseObj->model->SetBoneSequence(M2_KEY_BONE_NONE, sequence, M2_RANDOM_VARIATION, 0, 1.0f, 1, 1);
        }
    }
}

void World::ObjectSetEventCallback(CMapBaseObj* baseObj, void (*callback)(CM2Model* model, uint32_t boneId, uint32_t eventId, uint32_t data, const C3Vector* position, uint32_t time, uint64_t param), uint64_t param, uint16_t specialDoodadSet) {
    STORM_ASSERT(baseObj);

    if (baseObj->GetType() & CMapBaseObj::Type_MapObjDef) {
        static_cast<CMapObjDef*>(baseObj)->SetEventCallback(callback, param, specialDoodadSet);
    } else if (baseObj->GetType() & CMapBaseObj::Type_DoodadDef) {
        STORM_ASSERT(specialDoodadSet==0);
        CM2Model* model = static_cast<CMapDoodadDef*>(baseObj)->model;

        if (model) {
            model->SetEventCallback(callback, param);
        }
    }
}

void World::ObjectGetExtents(CMapBaseObj* baseObj, CAaBox* extents) {
    STORM_ASSERT(baseObj);

    if (baseObj->GetType() & CMapBaseObj::Type_MapObjDef) {
        CMapObjDef* mapObjDef = static_cast<CMapObjDef*>(baseObj);
        STORM_ASSERT(mapObjDef->mapObj);
        mapObjDef->mapObj->GetBounds(extents);
    } else if (baseObj->GetType() & CMapBaseObj::Type_DoodadDef) {
        *extents = static_cast<CMapDoodadDef*>(baseObj)->model->GetBoundingBox();
    }
}

int32_t World::ObjectIsWMO(CMapBaseObj* baseObj) {
    STORM_ASSERT(baseObj);

    return baseObj->GetType() & CMapBaseObj::Type_MapObjDef;
}

void World::ObjectEnableCollision(CMapBaseObj* baseObj, BOOL enable) {
    STORM_ASSERT(baseObj);

    if (enable) {
        baseObj->flags = static_cast<MapObjFlag>(baseObj->flags & ~MAPOBJ_FLAG_NO_HITTEST);
    } else {
        baseObj->flags = static_cast<MapObjFlag>(baseObj->flags | MAPOBJ_FLAG_NO_HITTEST);
    }

    CMap::SolidsChanged();
}

void World::ObjectSetShadow(CMapEntity* entity, uint32_t shadow, uint32_t mask) {
    STORM_ASSERT(entity);
    STORM_ASSERT(entity->GetType() & (CMapBaseObj::Type_Entity | CMapBaseObj::Type_DoodadDef));

    if (mask & MAP_OBJECT_CREATE_FLAG_COLLIDABLE) {
        CMap::SolidsChanged();
        entity->staticFlags = (entity->staticFlags & ~MAP_STATIC_FLAGS::MAP_STATIC_FLAG_COLLIDABLE) | ((shadow & MAP_OBJECT_CREATE_FLAG_COLLIDABLE) ? MAP_STATIC_FLAGS::MAP_STATIC_FLAG_COLLIDABLE : 0u);
    }

    if (mask & MAP_OBJECT_CREATE_FLAG_NO_BLOB_SHADOW) {
        entity->staticFlags = (entity->staticFlags & ~MAP_STATIC_FLAGS::MAP_STATIC_FLAG_CAST_BLOB_SHADOW) | (!(shadow & MAP_OBJECT_CREATE_FLAG_NO_BLOB_SHADOW) ? MAP_STATIC_FLAGS::MAP_STATIC_FLAG_CAST_BLOB_SHADOW : 0u);
    }

    if (mask & MAP_OBJECT_CREATE_FLAG_ALWAYS_ANIMATE) {
        entity->staticFlags = (entity->staticFlags & ~MAP_STATIC_FLAGS::MAP_STATIC_FLAG_ALWAYS_ANIMATE) | ((shadow & MAP_OBJECT_CREATE_FLAG_ALWAYS_ANIMATE) ? MAP_STATIC_FLAGS::MAP_STATIC_FLAG_ALWAYS_ANIMATE : 0u);
    }

    if (mask & MAP_OBJECT_CREATE_FLAG_LINK_MULTIPLE_WMO_GROUPS) {
        entity->staticFlags = (entity->staticFlags & ~MAP_STATIC_FLAGS::MAP_STATIC_FLAG_LINK_MULTIPLE_WMO_GROUPS) | ((shadow & MAP_OBJECT_CREATE_FLAG_LINK_MULTIPLE_WMO_GROUPS) ? MAP_STATIC_FLAGS::MAP_STATIC_FLAG_LINK_MULTIPLE_WMO_GROUPS : 0u);
    }

    if (mask & MAP_OBJECT_CREATE_FLAG_UNKNOWN_5) {
        if (shadow & MAP_OBJECT_CREATE_FLAG_UNKNOWN_5) {
            entity->flags = static_cast<MapObjFlag>(entity->flags | MAPOBJ_FLAG_SHADOW_20000);
        } else {
            entity->flags = static_cast<MapObjFlag>(entity->flags & ~MAPOBJ_FLAG_SHADOW_20000);
        }
    }
}

void CMap::ObjectUpdate(CMapEntity* baseObj, C44Matrix& mat, CAaBox& box, CAaSphere& sphere, C3Vector& vec, bool skipEntityUpdate, uint32_t splitBodyBone) {
    STORM_ASSERT(baseObj);
    STORM_ASSERT(baseObj->GetType() & CMapBaseObj::Type_Entity);

    C3Vector position = { mat.d0, mat.d1, mat.d2 };
    float scale = CMath::sqrt_(mat.a2 * mat.a2 + (mat.a1 * mat.a1 + mat.a0 * mat.a0));
    C3Vector vec2 = vec * mat;
    float radius = 0.0f;
    CAaBox bbox(position, position);
    C3Vector center = position;

    if (sphere.r > 0.001f) {
        radius = scale * sphere.r;
        center = sphere.c * mat;
    }

    if (box.IsValid()) {
        bbox = CAaBox::Transform(box, mat);
    }

    C3Vector positionDelta = baseObj->position - position;
    C3Vector vec2Delta = baseObj->visCenter - vec2;
    C3Vector bottomDelta = baseObj->bbox.b - bbox.b;
    C3Vector topDelta = baseObj->bbox.t - bbox.t;
    C3Vector centerDelta = baseObj->sphere.c - center;
    float radiusDelta = baseObj->sphere.r - radius;

    baseObj->position = position;
    baseObj->visCenter = vec2;
    baseObj->bbox = bbox;
    baseObj->scale = scale;
    baseObj->sphere.c = center;
    baseObj->sphere.r = radius;
    baseObj->splitBodyBone = splitBodyBone;

    if (positionDelta.SquaredMag() > 0.000001f || vec2Delta.SquaredMag() > 0.0001f || bottomDelta.SquaredMag() > 0.0001f || topDelta.SquaredMag() > 0.0001f || centerDelta.SquaredMag() > 0.0001f || radiusDelta > 0.0001f) {
        if (!skipEntityUpdate) {
            CMap::UpdateEntity(baseObj);
        }
    }
}

void World::Preload(const C3Vector& position, BOOL showLoading) {
    World::PrepareAreaOfInterest(position);
    s_preloadX = FLT_MAX;
    s_preloadY = FLT_MAX;
    CWorld::gbChunkRectOld = CWorld::gbChunkRect;
    s_preloadCount = 0;

    if (showLoading) {
        World::s_loadProgressCallback = LoadingScreenWorldCallback;
        World::s_loadProgressParam = nullptr;
        AsyncFileReadSetProgressCallback(LoadingScreenAsyncCallback, nullptr);
        LoadingScreenEnable(s_mapId, true);
    }

    CMap::Preload();

    if (showLoading) {
        BuildingDraw::FinishPlain();
        World::s_loadProgressCallback = nullptr;
        World::s_loadProgressParam = nullptr;
        AsyncFileReadSetProgressCallback(nullptr, nullptr);

        if (!ArrivalHold::Begin()) {
            LoadingScreenDisable();
        }
    }
}

void World::Update(const C3Vector& position) {
    CWorld::gbChunkRectOld = CWorld::gbChunkRect;
    World::PrepareAreaOfInterest(position);
    CMap::PrepareUpdate(false);
}

uint64_t World::QueryObjectParentParam64(CMapBaseObj* entity) {
    STORM_ASSERT(entity);
    STORM_ASSERT(entity->GetType() & CMapBaseObj::Type_Entity);

    CMapBaseObjLink* link = entity->m_parentLinkList.Head();

    if (!link) {
        return 0;
    }

    CMapBaseObj* parent = link->ref;

    if (!parent || !(parent->GetType() & CMapBaseObj::Type_MapObjDefGroup)) {
        return 0;
    }

    return static_cast<CMapObjDef*>(parent->m_parentLinkList.Head()->ref)->objectGuid.m_guid;
}

CMapEntity* CMap::ObjectCreate(CM2Model* model, MAP_OBJECT_FUNC func, void* funcParam, uint64_t param64, uintptr_t param32, uint32_t flags) {
    STORM_ASSERT(CMap::bActive);

    CMapEntity* entity = CMap::AllocEntity((flags >> MAP_OBJECT_CREATE_MULTIPLE_GROUPS_SHIFT) & 0x1);
    STORM_ASSERT(entity);
    entity->model = model;
    entity->funcParam64 = param64;
    entity->funcParam32 = param32;
    entity->position = C3Vector(10000000.0f, 10000000.0f, 10000000.0f);
    entity->diffuseLightScale = 1.0f;
    entity->visCenter = C3Vector(10000000.0f, 10000000.0f, 10000000.0f);
    entity->targetDiffuseLightScale = 1.0f;
    entity->AddType(CMapBaseObj::Type_UserCreated);
    entity->staticFlags = (entity->staticFlags & ~MAP_STATIC_FLAGS::MAP_STATIC_FLAG_CREATE_CLEAR_MASK) | MapStaticFlagsFromObjectCreateFlags(flags);
    entity->flags = MAPOBJ_FLAG_NONE;
    entity->m_func = nullptr;
    entity->frameSlot = 0;

    if (flags & MAP_OBJECT_CREATE_FLAG_UNKNOWN_5) {
        entity->flags = MAPOBJ_FLAG_SHADOW_20000;
    }

    C3Vector ambient = CMap::s_mapLight->light.m_ambColor;
    CImVector color;
    color.b = static_cast<uint8_t>(static_cast<int32_t>(ambient.z > 0.0f ? (ambient.z < 1.0f ? ambient.z * 255.0f + 0.5f : 255.0f) : 0.0f));
    color.g = static_cast<uint8_t>(static_cast<int32_t>(ambient.y > 0.0f ? (ambient.y < 1.0f ? ambient.y * 255.0f + 0.5f : 255.0f) : 0.0f));
    color.r = static_cast<uint8_t>(static_cast<int32_t>(ambient.x > 0.0f ? (ambient.x < 1.0f ? ambient.x * 255.0f + 0.5f : 255.0f) : 0.0f));
    color.a = 0xFF;
    entity->targetAmbientColor = color;
    entity->m2AmbientColor = color;

    if (entity->model) {
        if (IsInvisibleStalker(*model)) {
            entity->staticFlags |= MAP_STATIC_FLAGS::MAP_STATIC_FLAG_INVISIBLE_STALKER;
        }

        entity->model->m_lightingCallback = CMapStaticEntity::ModelLightingCallback;
        entity->model->m_lightingArg = entity;
        entity->model->m_refCount++;
    }

    entity->m_func = func;
    entity->funcParam = funcParam;
    return entity;
}

void World::ObjectSetModel(CMapEntity* entity, CM2Model* model) {
    if (entity->model) {
        entity->model->m_lightingCallback = nullptr;
        entity->model->m_lightingArg = nullptr;
        entity->model->Release();
    }

    entity->staticFlags &= ~MAP_STATIC_FLAGS::MAP_STATIC_FLAG_INVISIBLE_STALKER;
    entity->model = model;

    if (!model) {
        return;
    }

    if (IsInvisibleStalker(*model)) {
        entity->staticFlags |= MAP_STATIC_FLAGS::MAP_STATIC_FLAG_INVISIBLE_STALKER;
    }

    entity->model->m_lightingCallback = CMapStaticEntity::ModelLightingCallback;
    entity->model->m_lightingArg = entity;
    entity->model->m_refCount++;
}

bool CMap::QueryAreaId(CMapEntity* entity, uint32_t& areaId) {
    if (CMap::bDungeon) {
        const MapRec* mapRec = g_table<MapRec>.Find(s_mapId);
        STORM_ASSERT(mapRec);
        int32_t areaTableId = mapRec->m_areaTableID;

        if (!areaTableId) {
            return false;
        }

        areaId = areaTableId;
        return true;
    }

    if (!entity) {
        return false;
    }

    STORM_ASSERT(entity->GetType() & CMapBaseObj::Type_Entity);
    CMapBaseObjLink* parentLink = entity->m_parentLinkList.Head();

    if (parentLink) {
        if (parentLink->ref->GetType() & CMapBaseObj::Type_Chunk) {
            areaId = static_cast<CMapChunk*>(parentLink->ref)->areaId;
            return true;
        }

        CMapObjDef* mapObjDef;

        while (true) {
            STORM_ASSERT(parentLink->ref->GetType() & CMapBaseObj::Type_MapObjDefGroup);
            CMapBaseObj* ref = parentLink->ref;
            mapObjDef = static_cast<CMapObjDef*>(ref->m_parentLinkList.Head()->ref);

            if (!(mapObjDef->flags & MAPOBJ_FLAG_NO_DEPTH_SORT)) {
                break;
            }

            parentLink = entity->m_parentLinkList.Next(parentLink);

            if (!parentLink) {
                areaId = CMap::QueryAreaIdTerrain(&entity->position);
                return true;
            }
        }

        CMapObjDefGroup* mapObjDefGroup = static_cast<CMapObjDefGroup*>(parentLink->ref);
        STORM_ASSERT(mapObjDefGroup);
        CMapObjGroup* group = mapObjDef->mapObj->GetGroup(mapObjDefGroup->groupNum, 0);
        const WMOAreaTableRec* rec = GetWMOAreaRec(mapObjDef->mapObj->root->areaRootId, mapObjDef->nameSet, group->data->areaGroupId);

        if (rec && rec->m_areaTableID) {
            areaId = rec->m_areaTableID;
            return true;
        }
    }

    areaId = CMap::QueryAreaIdTerrain(&entity->position);
    return true;
}

void CWorld::ObjectDestroy(CMapBaseObj* object) {
    CMapBaseObjLink* link = object->m_parentLinkList.Head();

    while (link) {
        CMapBaseObjLink* next = object->m_parentLinkList.Next(link);
        CMap::FreeBaseObjLink(link);
        link = next;
    }

    uint16_t type = object->GetType();
    object->ReleaseRef();

    if (type & CMapBaseObj::Type_MapObjDef) {
        CMap::PurgeMapObjDef(static_cast<CMapObjDef*>(object));
    } else if (type & CMapBaseObj::Type_DoodadDef) {
        CMapDoodadDef::Purge(static_cast<CMapDoodadDef*>(object));
    }
}

void World::ObjectDestroy(CMapEntity* baseObj) {
    STORM_ASSERT(baseObj);

    CMapBaseObjLink* link = baseObj->m_parentLinkList.Head();

    while (link) {
        CMapBaseObjLink* next = baseObj->m_parentLinkList.Next(link);
        CMap::FreeBaseObjLink(link);
        link = next;
    }

    if (baseObj->model && baseObj->model->m_attachParent) {
        baseObj->model->DetachFromParent();
    }

    CMap::FreeEntity(baseObj);
}

void World::PrepareAreaOfInterest(const C3Vector& position
) {
    World::s_currentWorldPos = position;

    CGCamera* camera = CGWorldFrame::GetActiveCamera();
    float farZ = camera->m_clipRange.h;
    float nearZ = camera->m_clipRange.l;
    float fov = camera->FOV();
    DetailLevels::SetEnlargement(camera->Enlargement());

    C44Matrix projection;
    GxuXformCreateProjection_Exact(fov * 0.6f, camera->m_aspect, nearZ, farZ, projection);

    C44Matrix view;
    GxXformView(view);

    C3Vector corners[8];
    GxuXformCalcFrustumCorners(view, projection, corners);

    float distance = CMath::sqrt_(corners[7].z * corners[7].z + corners[7].y * corners[7].y + corners[7].x * corners[7].x);
    float farClip = World::farClip;
    float streamDistance;

    if (farClip > distance) {
        streamDistance = farClip * 1.25f;
    } else if (farClip + farClip < distance) {
        streamDistance = farClip + farClip;
    } else {
        streamDistance = distance;
    }

    CWorld::s_groupAreaOfInterest.b = C3Vector(position.x - 150.0f, position.y - 150.0f, position.z - 150.0f);
    CWorld::s_groupAreaOfInterest.t = C3Vector(position.x + 150.0f, position.y + 150.0f, position.z + 150.0f);
    CWorld::s_objectAreaOfInterest.b = C3Vector(position.x - farClip, position.y - farClip, position.z - farClip);
    CWorld::s_objectAreaOfInterest.t = C3Vector(position.x + farClip, position.y + farClip, position.z + farClip);

    int32_t radius = 1 - static_cast<int32_t>(streamDistance * -OO_COORD_TO_CHUNK);
    int32_t chunkX = static_cast<int32_t>(-(position.x - HALF_WORLD_SIZE) * OO_COORD_TO_CHUNK);
    int32_t chunkY = static_cast<int32_t>(-(position.y - HALF_WORLD_SIZE) * OO_COORD_TO_CHUNK);

    if (SFile::IsTrial()) {
        StreamingSetAreaOfInterest(chunkY, chunkX);
    }

    CWorld::chunkRect.minX = (chunkY - radius) & ~1;
    CWorld::chunkRect.maxX = ((chunkY + radius) & ~1) + 1;
    CWorld::chunkRect.minY = (chunkX - radius) & ~1;
    CWorld::chunkRect.maxY = ((chunkX + radius) & ~1) + 1;

    CWorld::gbChunkRect.minX = CWorld::chunkRect.minX - 2;
    CWorld::gbChunkRect.minY = CWorld::chunkRect.minY - 2;
    CWorld::gbChunkRect.maxY = CWorld::chunkRect.maxY + 2;
    CWorld::gbChunkRect.maxX = CWorld::chunkRect.maxX + 2;

    if (CWorld::gbChunkRect.maxX - chunkY < 8) {
        int32_t grow = 8 - (CWorld::gbChunkRect.maxX - chunkY);
        CWorld::gbChunkRect.minY = (CWorld::gbChunkRect.minY - grow) & ~1;
        CWorld::gbChunkRect.maxX = ((CWorld::gbChunkRect.maxX + grow) & ~1) + 1;
        CWorld::gbChunkRect.maxY = ((CWorld::gbChunkRect.maxY + grow) & ~1) + 1;
        CWorld::gbChunkRect.minX = (CWorld::gbChunkRect.minX - grow) & ~1;
    }

    if (CWorld::chunkRect.minX < 0) {
        CWorld::chunkRect.minX = 0;
    }

    if (CWorld::chunkRect.maxX >= MAP_CHUNKS_PER_MAP_AXIS) {
        CWorld::chunkRect.maxX = MAP_CHUNKS_PER_MAP_AXIS - 1;
    }

    if (CWorld::chunkRect.minY < 0) {
        CWorld::chunkRect.minY = 0;
    }

    if (CWorld::chunkRect.maxY >= MAP_CHUNKS_PER_MAP_AXIS) {
        CWorld::chunkRect.maxY = MAP_CHUNKS_PER_MAP_AXIS - 1;
    }

    if (CWorld::gbChunkRect.minX < 0) {
        CWorld::gbChunkRect.minX = 0;
    }

    if (CWorld::gbChunkRect.maxX >= MAP_CHUNKS_PER_MAP_AXIS) {
        CWorld::gbChunkRect.maxX = MAP_CHUNKS_PER_MAP_AXIS - 1;
    }

    if (CWorld::gbChunkRect.minY < 0) {
        CWorld::gbChunkRect.minY = 0;
    }

    if (CWorld::gbChunkRect.maxY >= MAP_CHUNKS_PER_MAP_AXIS) {
        CWorld::gbChunkRect.maxY = MAP_CHUNKS_PER_MAP_AXIS - 1;
    }
}

C3Vector* World::GetCamPos() {
    return &CWorldScene::s_activeWorldView;
}

C3Vector* CWorldScene::GetCamTarget() {
    return &CWorldScene::camTarget;
}

void CWorld::SetShadowColor(const CImVector& color) {
    if (CWorld::shadowColor != *reinterpret_cast<const uint32_t*>(&color)) {
        for (CImVector* pixel = s_shadowModPixels; pixel < s_shadowModPixels + 64; pixel++) {
            *pixel = color;
        }

        if (!CWorld::shadowModTexture) {
            CWorld::shadowModTexture = TextureCreate(GxTex_2d, 8, 8, 0, GxTex_Argb4444, GxTex_Argb8888, CGxTexFlags(), s_shadowModPixels, UpdateShadowGxTex, "CWorld::shadowMod", 0);
        }

        GxTexUpdate(TextureGetGxTex(CWorld::shadowModTexture, 1, nullptr), 0, 0, 8, 8, 1);
    }

    CWorld::shadowColor = *reinterpret_cast<const uint32_t*>(&color);
}

void World::SetDetailDoodadDensity(int32_t density) {
    if (World::s_detailDoodadDensity != density) {
        World::s_detailDoodadDensity = density;
        CDetailDoodad::s_bPoolsDirty = 1;
    }
}

void World::SetDetailDoodadDist(float dist) {
    if (dist != CWorld::detailDoodadDist) {
        CWorld::detailDoodadDist = dist;
        World::groundEffectDistValueSqr = dist * dist;
    }
}

float World::ValidateFarClip(float farClip, int32_t mapID) {
    float maxFarClip = 4750.0f / 3.0f;

    if (mapID < MAP_EXPANSION01 || mapID == MAP_UTGARDE_PINNACLE || mapID == MAP_HELLFIRE_RAMPART) {
        if (!CWorldParam::cvar_farClipOverride || CWorldParam::cvar_farClipOverride->m_intValue < 1) {
            maxFarClip = 2375.0f / 3.0f;
        }
    } else if (OsGetPhysicalMemory() <= 0x40000000) {
        maxFarClip = 2375.0f / 3.0f;
    }

    if (farClip < 550.0f / 3.0f) {
        return 550.0f / 3.0f;
    }

    if (farClip <= maxFarClip) {
        return farClip;
    }

    return maxFarClip;
}

void World::SetFarClip(float farClip) {
    float validated = World::ValidateFarClip(farClip, s_mapId);

    if (World::farClip != validated) {
        World::s_prevFarClip = World::farClip;
        World::farClip = validated;
        CMapRenderChunk::SetDirty();
        CMapObj::bPoolsDirty = 1;
        World::s_texCacheDirty = 1;
    }
}

void World::UpdateViewDistance() {
    World::viewDistance = CoarseGroundDraw::IsDrawn() ? std::max(World::farClip, CWorldParam::cvar_farClip->m_floatValue) : World::farClip;
}

float World::HorizonEnd() {
    return std::max(World::viewDistance, World::s_horizonFarClipScale * World::farClip);
}

void CWorld::LoadMap(const char* mapName, C3Vector* position, int32_t zoneID, int32_t unused4
) {
    STORM_ASSERT(mapName);

    const MapRec* const map = g_table<MapRec>.Find(zoneID);
    GraphicsQuality::EnterMap(map && (map->m_instanceType == MAP_INSTANCE_TYPE::MAP_INSTANCE_TYPE_RAID_DUNGEON || map->m_instanceType == MAP_INSTANCE_TYPE::MAP_INSTANCE_TYPE_PVP_BATTLEFIELD));
    World::farClip = World::ValidateFarClip(CWorldParam::cvar_farClip->m_floatValue, zoneID);
    World::s_prevFarClip = World::farClip;

    if (SFile::IsTrial()) {
        StreamingSetMapId(zoneID);
    }

    World::PrepareAreaOfInterest(*position);
    CWorld::gbChunkRectOld = CWorld::gbChunkRect;
    CMap::Load(mapName, zoneID);
    BuildingDraw::FinishPlain();

    int32_t shaders = 1;

    if (!(CWorld::enables2 & Enable_VertexShader) || !(CWorld::enables & Enables::Enable_PixelShaders)) {
        shaders = 0;
    }

    Liquid::SetShadersEnabled(shaders);
    Liquid::SetSpecularEnabled(CMap::enableSpecular);
    Liquid::CMaterialBank::Destroy();
}

HOOK_KEPT // draws the world
void CWorldScene::ApplyFogState() {
    DayNight::DNInfo* info = DayNight::GetInfo();

    if (!g_theGxDevicePtr->Caps().m_shaderTargets[GxSh_Vertex]) {
        GxRsSet(GxRs_FogStart, info->fog.start);
        GxRsSet(GxRs_FogEnd, info->fog.end);
    }

    GxRsSet(GxRs_FogColor, *reinterpret_cast<int32_t*>(&info->fog.color));
}

void DayNight::Update(int32_t reset, const C3Vector* cameraPos) {
    float glare = 0.0f;
    DNInfo* info = DayNight::GetInfo();
    int32_t fogMode = static_cast<uint32_t>(g_theGxDevicePtr->Caps().m_shaderTargets[GxSh_Vertex]) > GxShVS_vs_1_1;

    if (s_mapId < MAP_EXPANSION01) {
        fogMode = 0;
    }

    DayNight::SetFogMode(fogMode);
    info->ClearZoneLights();

    if (cameraPos) {
        ZoneLights::AddAt(*cameraPos);
    }

    if (reset) {
        if (cameraPos) {
            info->cameraPos = *cameraPos;
        }

        DayNight::ResetFogAccumulators(true);
        DayNight::ClearLightFlag(DayNight::LIGHT_FLAG_BIT_ECLIPSE);
    } else {
        glare = DayNight::g_sunGlare.m_screenGlow * 0.35f;

        if (glare == 0.0f) {
            DayNight::ClearLightFlag(DayNight::LIGHT_FLAG_BIT_ECLIPSE);
        }
    }

    DayNight::UpdateLighting();
    DayNight::g_clouds.Update();
    DayNight::UpdateStars();
    DayNight::UpdateFog();
    CWorld::SetShadowColor(info->shadowColor);

    uint8_t scale = CMath::ftol_round_0_255_((1.0f - glare) * 255.0f);
    CImVector& ambient = info->light1.ambient;
    ambient.r = static_cast<uint8_t>((scale * ambient.r + 255) >> 8);
    ambient.g = static_cast<uint8_t>((scale * ambient.g + 255) >> 8);
    ambient.b = static_cast<uint8_t>((scale * ambient.b + 255) >> 8);
    CImVector& diffuse = info->light1.diffuse;
    diffuse.r = static_cast<uint8_t>((scale * diffuse.r + 255) >> 8);
    diffuse.g = static_cast<uint8_t>((scale * diffuse.g + 255) >> 8);
    diffuse.b = static_cast<uint8_t>((scale * diffuse.b + 255) >> 8);

    CM2Light& light = CMap::s_mapLight->light;
    light.SetDirection(info->light1.dir);
    light.m_ambColor = C3Vector(ambient.r * (1.0f / 255.0f), ambient.g * (1.0f / 255.0f), ambient.b * (1.0f / 255.0f));
    light.m_dirColor = C3Vector(diffuse.r * (1.0f / 255.0f), diffuse.g * (1.0f / 255.0f), diffuse.b * (1.0f / 255.0f));
    const CImVector& sun = info->bands.sunCloudColors[0];
    light.m_specColor = C3Vector(sun.r * (1.0f / 255.0f), sun.g * (1.0f / 255.0f), (1.0f / 255.0f) * sun.b);
    DayNight::SetFogMode(0);
}

void CWorldScene::ClearObjectFadeoutList() {
    SWModelFadeout* fadeout = s_fadeoutList.Head();

    while (!s_fadeoutList.IsEnd(fadeout)) {
        SWModelFadeout* next = s_fadeoutList.RawNext(fadeout);

        World::ObjectDestroy(fadeout->m_entity);
        fadeout->m_entity = nullptr;
        fadeout->m_link.Unlink();
        s_fadeoutDataPool.LinkToTail(fadeout);

        fadeout = next;
    }
}

void World::UnloadMap() {
    CWorldScene::ClearObjectFadeoutList();

    if (CMap::bActive) {
        CMap::Unload();
    }

    CWorldScene::s_viewerMapObjDef = nullptr;
}

void CWorld::Update(C3Vector* camPos, C3Vector* camTarget, C3Vector* position
) {
    CWorld::UpdateTextureCacheBudget();

    profTimes[profIdx] = FrameTime::s_tickTimeSec;

    if (profIdx++ == 29) {
        profIdx = 0;
    }

    CWorld::gbChunkRectOld = CWorld::gbChunkRect;
    World::PrepareAreaOfInterest(*position);

    int32_t maxX = CWorld::gbChunkRectOld.maxX < CWorld::gbChunkRect.maxX ? CWorld::gbChunkRectOld.maxX : CWorld::gbChunkRect.maxX;
    int32_t maxY = CWorld::gbChunkRectOld.maxY < CWorld::gbChunkRect.maxY ? CWorld::gbChunkRectOld.maxY : CWorld::gbChunkRect.maxY;
    int32_t minX = CWorld::gbChunkRectOld.minX > CWorld::gbChunkRect.minX ? CWorld::gbChunkRectOld.minX : CWorld::gbChunkRect.minX;
    int32_t minY = CWorld::gbChunkRectOld.minY > CWorld::gbChunkRect.minY ? CWorld::gbChunkRectOld.minY : CWorld::gbChunkRect.minY;

    if (minY < maxY && minX < maxX) {
        CWorld::status.m_chunksChanged = 0;
    } else {
        CWorld::status.m_chunksChanged = 1;
        CShadowCache::s_needsRebuild = 1;
    }

    CWorld::frameCnt++;

    if (s_FrameCntCallback) {
        s_FrameCntCallback();
    }

    World::texTime += FrameTime::s_tickTimeSec;

    for (uint32_t i = 0; i < sizeof(s_texVectSpeed) / sizeof(s_texVectSpeed[0]); i++) {
        World::texVect[i].x = s_texVectSpeed[i].x * FrameTime::s_tickTimeSec + World::texVect[i].x;
        World::texVect[i].y = s_texVectSpeed[i].y * FrameTime::s_tickTimeSec + World::texVect[i].y;

        if (World::texVect[i].x >= 64.0f) {
            World::texVect[i].x = 0.0f;
        }

        if (World::texVect[i].y >= 64.0f) {
            World::texVect[i].y = 0.0f;
        }
    }

    CWorldScene::Update(camPos, camTarget);

    bool prepareAll = true;
    bool preload = false;

    if (World::farClip - World::s_prevFarClip > 10.0f
    ) {
        prepareAll = false;
        preload = true;
    }

    World::s_prevFarClip = World::farClip;

    if (preload) {
        World::s_loadProgressCallback = LoadingScreenWorldCallback;
        World::s_loadProgressParam = nullptr;
        LoadingScreenEnable(s_mapId, true);
        CMap::bPreload = 1;
    }

    CMap::PrepareUpdate(prepareAll);

    if (preload) {
        BuildingDraw::FinishPlain();
        CMap::bPreload = 0;
        World::s_loadProgressCallback = nullptr;
        World::s_loadProgressParam = nullptr;
        AsyncFileReadSetProgressCallback(nullptr, nullptr);

        if (!ArrivalHold::Begin()) {
            LoadingScreenDisable();
        }
    }

    CWorldScene::LocateViewer3();
    DayNight::Update(CWorld::status.m_chunksChanged | CWorld::status.m_prepareAll, camPos);
    CWorld::farFog = DayNight::GetInfo()->fog.end;

    if (!g_theGxDevicePtr->MasterEnable(GxMasterEnable_Fog)) {
        CWorld::farFog = 100000.0f;
    }

    CWorld::status.m_prepareAll = 0;

    if ((CWorld::enables & Enables::Enable_Particulates) && s_liquidTypeId) {
        CWorld::particulate->Update();
    }

    World::s_weather->Update();

    Player player = ClntObjMgrGetActivePlayerObj();

    if (player && !s_disableAreaAmbient) {
        uint32_t areaId;
        CMap::QueryAreaId(player->m_worldObject, areaId);
        const AreaTableRec* area = g_table<AreaTableRec>.Find(areaId);

        if (area) {
            if (!(area->m_flags & AREA_FLAG_SUBZONE_AMBIENT_MULTIPLIER) && area->m_parentAreaID) {
                area = g_table<AreaTableRec>.Find(area->m_parentAreaID);
            }

            if (area) {
                float ambient = area->m_ambientMultiplier + area->m_ambientMultiplier + 1.0f;
                float delta = ambient - CMapStaticEntity::s_characterAmbient;

                if (fabsf(delta) > 0.01f && FrameTime::s_tickTimeSec < 1.0f) {
                    ambient = CMapStaticEntity::s_characterAmbient + FrameTime::s_tickTimeSec * delta;
                }

                CMapStaticEntity::s_characterAmbient = ambient;
            }
        }
    }

    World::s_m2Scene->m_liquidTypeId = s_liquidTypeId;
}

void CWorld::Destroy() {
    CWorldScene::ClearObjectFadeoutList();
    s_fadeoutDataPool.Clear();
    CWorldParam::Destroy();
    CMap::Destroy();
    CWorldScene::Destroy();

    if (CWorld::shadowModTexture) {
        HandleClose(reinterpret_cast<HOBJECT>(CWorld::shadowModTexture));
    }

    CWorld::shadowModTexture = nullptr;

    if (g_BspDigestCache) {
        CAaBspDigestCache* cache = g_BspDigestCache;
        cache->Reset();
        SMemFree(cache, "delete", SLOG_FUNCTION, 0);
    }

    g_BspDigestCache = nullptr;

    if (CWorld::particulate) {
        Particulate* particulate = CWorld::particulate;
        particulate->~Particulate();
        SMemFree(particulate, "delete", SLOG_FUNCTION, 0);
    }

    if (World::s_weather) {
        Weather* weather = World::s_weather;
        weather->~Weather();
        SMemFree(weather, "delete", SLOG_FUNCTION, 0);
    }

    for (uint32_t i = 0; i < s_unk_CD77B8.Count(); i++) {
        if (s_unk_CD77B8[i]) {
            s_unk_CD77B8[i]->Release();
        }
    }

    s_unk_CD77B8.SetCount(0);

    if (s_unk_CD7734) {
        s_unk_CD7734->Release();
    }

    if (s_unk_CD7738) {
        s_unk_CD7738->Release();
    }

    if (World::s_m2Scene) {
        World::s_m2Scene->Release();
        World::s_m2Scene = nullptr;
    }

    CShadowCache::Destroy();
    CShadowQuery::FreeBuffers();
}

void CWorld::Initialize() {
    CWorld::enables |= Enables::Enable_InitialMask;
    CWorld::s_elapsedTimeSec = 0.0f;
    CWorld::frameCnt = 0;
    CWorld::chunkCnt = 0;
    CWorld::s_elapsedTicks = 0;

    if (g_theGxDevicePtr->Caps().m_shaderTargets[GxSh_Pixel] > GxShPS_none) {
        CWorld::enables |= Enables::Enable_PixelShaders;
    }

    if (g_theGxDevicePtr->Caps().m_shaderTargets[GxSh_Vertex] > GxShVS_none) {
        CWorld::enables2 |= Enable_VertexShader;
    }

    CWorld::m_M2PassMask |= 0x7;
    CWorld::terrainAlphaBitDepth = CWorldParam::cvar_terrainAlphaBitDepth->m_intValue;
    CWorld::shadowMipLevel = CWorldParam::cvar_shadowLevel->m_intValue;
    CWorld::farFog = World::farClip;
    CWorld::enableLayerCnt = 4;
    CWorld::status.m_chunksChanged = 0;
    CWorld::status.m_prepareAll = 0;
    CWorld::bShowSimpleDoodads = 0;
    CWorld::bLoadSimpleDoodads = 0;
    World::s_m2Scene = M2CreateScene();
    World::s_m2Scene->m_isWorld = true;
    ModelScene::Register();
    World::texTime = 0.0;

    for (uint32_t i = 0; i < 8; i++) {
        World::texVect[i].x = 0.0f;
        World::texVect[i].y = 0.0f;
        World::texVect[i].z = 0.0f;
        World::texVect[i].w = 1.0f;
    }

    World::idMat.Identity();
    CWorld::s_worldPoolUsage = GxPoolUsage_Dynamic;
    CWorld::shadowColor = 0xFFFFFFFF;
    CWorld::detailDoodadAlphaRef = 128;
    CWorld::detailDoodadTest = 0;
    World::groundEffectDistValueSqr = CWorld::detailDoodadDist * CWorld::detailDoodadDist;
    CWorld::shadowMipLevel = CWorldParam::cvar_shadowLevel->m_intValue;

    STORM_ASSERT(World::farClip != 0.0f);
    STORM_ASSERT(World::s_horizonFarClipScale > 0.99f);

    CShaderEffect::InitShaderSystem(M2GetCacheFlags() & CM2Cache::CACHE_FLAGS::CACHE_GPU_SHADERS, CWorld::enables2 & Enable_HwPcf);
    CShaderEffectManager::AddEffectFile("MapObj.wfx");
    CShaderEffectManager::AddEffectFile("MapObjU.wfx");
    CShaderEffectManager::AddEffectFile("Model2.wfx");
    CShaderEffectManager::AddEffectFile("Particle.wfx");
    CShaderEffectManager::AddEffectFile("ShadowMap.wfx");
    CShadowQuery::Initialize();
    CWorldScene::Initialize();
    CMap::Initialize();

    CWorld::chunkRect = CiRect();
    CWorld::gbChunkRect = CiRect();
    CWorld::gbChunkRectOld = CiRect();

    CWorld::s_groupAreaOfInterest.b.x = 0.0f;
    CWorld::s_groupAreaOfInterest.b.y = 0.0f;
    CWorld::s_groupAreaOfInterest.b.z = 0.0f;
    CWorld::s_groupAreaOfInterest.t.x = 0.0f;
    CWorld::s_groupAreaOfInterest.t.y = 0.0f;
    CWorld::s_groupAreaOfInterest.t.z = 0.0f;
    CWorld::s_objectAreaOfInterest.b.x = 0.0f;
    CWorld::s_objectAreaOfInterest.b.y = 0.0f;
    CWorld::s_objectAreaOfInterest.b.z = 0.0f;
    CWorld::s_objectAreaOfInterest.t.x = 0.0f;
    CWorld::s_objectAreaOfInterest.t.y = 0.0f;
    CWorld::s_objectAreaOfInterest.t.z = 0.0f;

    World::lodMax = 3;
    World::lodMin = 2;

    CWorld::particulate = new (SMemAlloc(sizeof(Particulate), __FILE__, __LINE__, 0)) Particulate(0.027777778f, 30.0f, "Textures\\WaterPoop02.blp");
    World::s_weather = new (SMemAlloc(sizeof(Weather), __FILE__, __LINE__, 0)) Weather();

    World::s_m2Scene->SetProjectTextureCallback(World::ProjectTextureCallback, nullptr);
    World::s_m2Scene->SetProjectPositionCallback(World::ProjectPositionCallback, nullptr);

    ConsoleCommandRegister("showDetailDoodads", CWorld::ConsoleCommand_ShowDetailDoodads, CATEGORY_GRAPHICS, nullptr);
    ConsoleCommandRegister("maxLOD", CWorld::ConsoleCommand_MaxLOD, CATEGORY_GRAPHICS, nullptr);
    ConsoleCommandRegister("showCull", CWorld::ConsoleCommand_ShowCull, CATEGORY_GRAPHICS, nullptr);
    ConsoleCommandRegister("setShadow", CWorld::ConsoleCommand_SetShadow, CATEGORY_GRAPHICS, nullptr);
    ConsoleCommandRegister("waterRipples", CWorld::ConsoleCommand_WaterRipples, CATEGORY_GRAPHICS, nullptr);
    ConsoleCommandRegister("waterParticulates", CWorld::ConsoleCommand_WaterParticulates, CATEGORY_GRAPHICS, nullptr);
    ConsoleCommandRegister("showShadow", CWorld::ConsoleCommand_ShowShadow, CATEGORY_GRAPHICS, nullptr);
    ConsoleCommandRegister("showLowDetail", CWorld::ConsoleCommand_ShowLowDetail, CATEGORY_GRAPHICS, nullptr);
    ConsoleCommandRegister("showSimpleDoodads", CWorld::ConsoleCommand_ShowSimpleDoodads, CATEGORY_GRAPHICS, nullptr);
    ConsoleCommandRegister("detailDoodadAlpha", CWorld::ConsoleCommand_DetailDoodadAlpha, CATEGORY_GRAPHICS, nullptr);
    ConsoleCommandRegister("characterAmbient", CWorld::ConsoleCommand_CharacterAmbient, CATEGORY_GRAPHICS, nullptr);
#ifdef TOUNDRA_DEBUG_FEATURES
    CWorld::DebugRegisterConsoleCommands();
#endif
}

bool World::IsValidPosition(const C3Vector& position, float margin) {
    return World::IsValidPosition(position.x, position.y, position.z, margin);
}

bool World::IsValidPosition(float x, float y, float z, float margin) {
    if (_finite(x) && _finite(y) && _finite(z)) {
        float v4 = -(y - HALF_WORLD_SIZE);
        float v5 = -(x - HALF_WORLD_SIZE);

        if (margin > v4) {
            return false;
        }

        if (34133.332f - margin > v4 && margin <= v5 && v5 < 34133.332f - margin) {
            return true;
        }
    }

    return false;
}



int32_t World::GetFlightBoundsLower(const C3Vector& pos, float* height) {
    return CMap::GetFlightBounds(pos, height, 1);
}




bool World::GetFacets(CAaBox* queryBox, CAaBox* box, FacetData* facets, uint32_t flags, uint32_t* status) {
    facets->facets.SetCount(0);
    facets->facetIds.SetCount(0);
    if (status)
        *status = 0;
    if ((flags & WORLD_QUERY_WALKABLE_ONLY) == 0)
        return CMap::GetFacets(queryBox, box, facets, flags) != 0;

    static FacetData facetData;

    facetData.facets.SetCount(0);
    facetData.facetIds.SetCount(0);
    if (!CMap::GetFacets(queryBox, box, &facetData, flags))
        return false;

    for (int32_t i = 0; i < facetData.facets.Count(); i++) {
        if (facetData.facets[i].plane.n.z >= 0.64278764f) {
            facets->facets.Add(1, &facetData.facets[i]);
            facets->facetIds.Add(1, &facetData.facetIds[i]);
        }
    }
    return true;
}





























#if defined(TOUNDRA_ASSERTIONS)
// AssertEmpty (inferred).
void CSortTable::AssertEmpty() {
    for (uint32_t i = 0; i < ARRSIZE(visRenderChunkList); i++) {
        for (uint32_t j = 0; j < ARRSIZE(visRenderChunkList[i]); j++) {
            STORM_ASSERT(visRenderChunkList[i][j].Head() == NULL);
        }
    }

    STORM_ASSERT(visDetailDoodadList.Head() == NULL);
    STORM_ASSERT(visMapObjDefGroupList.Head() == NULL);
    STORM_ASSERT(moveableMapObjDefGroupList.Head() == NULL);
    STORM_ASSERT(visMapObjDefGroupLiquidList.Head() == NULL);
    STORM_ASSERT(visOccluderList.Head() == NULL);
    STORM_ASSERT(nonVisEntityList.Head() == NULL);
    STORM_ASSERT(visLowDetailAreaList.Head() == NULL);
    STORM_ASSERT(visLowDetailMapObjDefList.Head() == NULL);
}
#endif

void World::AddAaBoxFacets(CAaBox* box, FacetData* facets) {
    static const int32_t s_boxTriIndex[36] = { 0, 2, 3, 0, 1, 2, 1, 6, 2, 1, 5, 6, 4, 6, 5, 4, 7, 6, 0, 7, 4, 0, 3, 7, 0, 5, 1, 0, 4, 5, 2, 7, 3, 2, 6, 7 };

    if (box->t.x <= box->b.x || box->t.y <= box->b.y || box->t.z <= box->b.z)
        return;

    uint32_t firstFacet = facets->facets.Count();

    C3Vector corner[8];
    corner[0] = { box->b.x, box->t.y, box->b.z };
    corner[1] = { box->t.x, box->t.y, box->b.z };
    corner[2] = { box->t.x, box->b.y, box->b.z };
    corner[3] = { box->b.x, box->b.y, box->b.z };
    corner[4] = { box->b.x, box->t.y, box->t.z };
    corner[5] = { box->t.x, box->t.y, box->t.z };
    corner[6] = { box->t.x, box->b.y, box->t.z };
    corner[7] = { box->b.x, box->b.y, box->t.z };

    C4Plane plane[6];
    plane[0].From3Pos(corner[0], corner[2], corner[3]);
    plane[1].From3Pos(corner[1], corner[6], corner[2]);
    plane[2].From3Pos(corner[4], corner[6], corner[5]);
    plane[3].From3Pos(corner[0], corner[7], corner[4]);
    plane[4].From3Pos(corner[0], corner[5], corner[1]);
    plane[5].From3Pos(corner[2], corner[7], corner[3]);

    CFacet facet(0.0f);
    for (int32_t i = 0; i < 36; i += 3) {
        facet.plane = plane[i / 6];
        facet.vertices[0] = corner[s_boxTriIndex[i]];
        facet.vertices[1] = corner[s_boxTriIndex[i + 1]];
        facet.vertices[2] = corner[s_boxTriIndex[i + 2]];
        facets->facets.Add(1, &facet);
    }

    uint32_t count = facets->facets.Count();
    facets->facetIds.SetCount(count);
    for (uint32_t i = firstFacet; i < count; i++)
        facets->facetIds[i] = 0;
}

void __stdcall CWorldScene::CalcScreenRectFromVerts(CRect& rect, C3Vector* clippedVerts, uint32_t clippedCount) {
    rect.minX = FLT_MAX;
    rect.maxX = -FLT_MAX;
    rect.maxY = -FLT_MAX;
    rect.minY = FLT_MAX;

    for (uint32_t i = 0; i < clippedCount; i++) {
        if (rect.minX > clippedVerts[i].x)
            rect.minX = clippedVerts[i].x;
        if (rect.maxX < clippedVerts[i].x)
            rect.maxX = clippedVerts[i].x;
        if (rect.minY > clippedVerts[i].y)
            rect.minY = clippedVerts[i].y;
        if (rect.maxY < clippedVerts[i].y)
            rect.maxY = clippedVerts[i].y;
    }
}

void CWorldScene::SetWorldProjection(C44Matrix& mat) {
    if (CShaderEffect::s_enableShaders) {
        CGxMatrixStack& view = g_theGxDevicePtr->m_xforms[GxXform_View];
        C44Matrix viewMatrix;
        viewMatrix = view.m_mtx[view.m_level];
        C44Matrix worldView = mat * viewMatrix;
        worldView = worldView.Transpose();
        g_theGxDevicePtr->ShaderConstantsSet(GxSh_Vertex, 31, reinterpret_cast<const float*>(&worldView), 4);
    }

    GxXformSet(GxXform_World, mat);
}

int32_t World::QueryObjectVisible(CMapEntity* entity) {
    if (!entity) {
        return 0;
    }

    STORM_ASSERT(entity->GetType() & CMapBaseObj::Type_Entity);
#ifdef TOUNDRA_DEBUG_FEATURES
    EntityFrameTraceTripwire("World::QueryObjectVisible");
#endif
    return entity->culled == CMapStaticEntity::CULL_VISIBLE;
}

void World::TickObject(CMapEntity* entity) {
    entity->Tick();
}

void World::ObjectSetHidden(CMapEntity* entity, BOOL hidden) {
    const uint32_t flags = (entity->staticFlags & ~MAP_STATIC_FLAGS::MAP_STATIC_FLAG_HIDDEN) | ((hidden & 1) ? MAP_STATIC_FLAGS::MAP_STATIC_FLAG_HIDDEN : 0u);

    // Said again in every frame: only a change makes the answers of before old.
    if (flags != entity->staticFlags) {
        entity->staticFlags = flags;
        CMap::SolidsChanged();
    }
}

int32_t World::Intersect(const C3Vector& start, const C3Vector& end, C3Vector* hit, float* dist, uint32_t flags, HitTestDebug* debug) {
    STORM_ASSERT(*dist >= 0.0f && *dist <= 1.0f);

    return CMap::Intersect(const_cast<C3Vector*>(&start), const_cast<C3Vector*>(&end), hit, dist, flags, debug);
}

void CWorldScene::SetCameraTarget(CMapEntity* entity, WOWGUID transportGuid) {
    CWorldScene::camTargetEntity = entity;

    if (transportGuid) {
        C44Matrix transport;
        MovementGetTransportMtxX(transportGuid, &transport, WOWGUID(), __FILE__, __LINE__);

        if (CWorldScene::camTransportGUID) {
            CWorldScene::camTransportView = transport.AffineInverse() * CWorldScene::camTransportMtx * World::s_m2Scene->m_view;
        } else {
            CWorldScene::camTransportView = World::s_m2Scene->m_view;
        }

        CWorldScene::camTransportMtx = transport;
    } else {
        CWorldScene::camTransportView = World::s_m2Scene->m_view;
    }

    CWorldScene::camTransportGUID = transportGuid;
}


bool World::GetFacets(CAaBox* box, FacetData* facets, uint32_t flags, uint32_t* status) {
    return World::GetFacets(box, box, facets, flags, status);
}

void World::AppendFacet(const C3Vector& a, const C3Vector& b, const C3Vector& c, const C44Matrix& m, FacetData& facets) {
    CFacet* facet = facets.facets.New();
    C3Vector e1 = b - a;
    C3Vector e2 = c - a;
    float nx = e1.y * e2.z - e1.z * e2.y;
    float ny = e1.z * e2.x - e2.z * e1.x;
    float nz = e1.x * e2.y - e2.x * e1.y;
    facet->plane.n.x = m.c0 * nz + m.b0 * ny + m.a0 * nx;
    facet->plane.n.y = m.c1 * nz + m.b1 * ny + m.a1 * nx;
    facet->plane.n.z = nx * m.a2 + (ny * m.b2 + nz * m.c2);
    facet->vertices[0] = a * m;
    facet->vertices[1] = b * m;
    facet->vertices[2] = c * m;
    float lengthSq = facet->plane.n.z * facet->plane.n.z + facet->plane.n.y * facet->plane.n.y + facet->plane.n.x * facet->plane.n.x;

    if (lengthSq == 0.0f) {
        if (!QueryAhead::Fail()) {
            SysMsgPrintf(SYSMSG_ERROR, SYSMSG_FILTER_WORLD, "Found degenerate triangle -- data needs to be fixed\n");
        }

        facet->plane.n.x = 0.0f;
        facet->plane.n.y = 0.0f;
        facet->plane.n.z = 1.0f;
    } else {
        float scale = 1.0f / CMath::sqrt_(lengthSq);
        facet->plane.n.x *= scale;
        facet->plane.n.y *= scale;
        facet->plane.n.z *= scale;
    }

    facet->plane.d = -(facet->vertices[0].z * facet->plane.n.z + facet->vertices[0].y * facet->plane.n.y + facet->vertices[0].x * facet->plane.n.x);

#if defined(TOUNDRA_ASSERTIONS)
    // Assertion builds only. 12213 builds the facets in two loops and checks each (World.cpp:2726 on d alone,
    // :2780 on n.x and d); the one function here takes the second form.
    if (!CMath::finite_(facet->plane.n.x) || !CMath::finite_(facet->plane.d)) {
        SErrPrepareAppFatal(__FILE__, __LINE__);
        SErrDisplayAppFatal("TriDataToFacetData: bad plane eq (%f,%f,%f,%f)", facet->plane.n.x, facet->plane.n.y, facet->plane.n.z, facet->plane.d);
    }
#endif
}

uint32_t World::TriDataToFacetData(void* unused, FacetData* facets, WOWGUID guid) {
    uint32_t first = facets->facets.Count();

    for (uint32_t b = 0; b < World::TriData::nBatches; b++) {
        const World::TriData::Batch& batch = World::TriData::GetBatch(b);
        const uint16_t* indices = batch.vertexIndices;

        for (uint32_t f = 0; f < batch.faceCount; f++, indices += 3) {
            World::AppendFacet(batch.GetVertex(indices[0]), batch.GetVertex(indices[1]), batch.GetVertex(indices[2]), *batch.matrix, *facets);
        }
    }

    uint32_t count = facets->facets.Count();

    if (count == first) {
        return 0;
    }

    facets->facetIds.SetCount(count);

    for (uint32_t i = first; i < count; i++) {
        facets->facetIds.m_data[i] = guid.m_guid;
    }

    return count;
}

bool World::GetFacets(CFrustum* frustum, FacetData* facets, uint32_t flags, uint32_t* status) {
    return CMap::QueryFacets(frustum, facets, flags, status);
}

int32_t World::FrustumCull(const CAaBox& box) {
    return CWorldScene::FrustumCull(const_cast<CAaBox*>(&box));
}

int32_t World::QueryMapId() {
    return s_mapId;
}

int32_t World::ProjectPositionCallback(const C3Vector& position, float& height, void* param) {
    C3Vector end = { position.x, position.y, position.z - 20.0f };
    C3Vector hit = { 0.0f, 0.0f, 0.0f };
    float distance = 1.0f;

    if (!CMap::Intersect(const_cast<C3Vector*>(&position), &end, &hit, &distance, WORLD_QUERY_COLLISION_MASK, nullptr)) {
        return 0;
    }

    height = hit.z;
    return 1;
}

int32_t World::QueryMapObjZoneName(CMapEntity* entity, const char** zoneName) {
    if (!entity) {
        return 0;
    }

    STORM_ASSERT(entity->GetType() & CMapBaseObj::Type_Entity);
    return entity->QueryMapObjZoneName(zoneName);
}

int32_t World::QueryMapObjSubzoneName(CMapEntity* entity, const char** subzoneName, int32_t* areaId) {
    if (!entity) {
        return 0;
    }

    STORM_ASSERT(entity->GetType() & CMapBaseObj::Type_Entity);
    return entity->QueryMapObjSubzoneName(subzoneName, areaId);
}

bool World::QueryMapObjIDs(CMapEntity* entity, int32_t* wmoId, int32_t* wmoHash, int32_t* groupNum) {
    if (!entity) {
        return false;
    }

    STORM_ASSERT(entity->GetType() & CMapBaseObj::Type_Entity);
    return entity->QueryMapObjIDs(wmoId, wmoHash, groupNum);
}

bool World::QueryMapObjAreaTable(CMapEntity* entity, const WMOAreaTableRec** groupRec, const WMOAreaTableRec** rootRec, int32_t* wmoGroupId) {
    if (!entity) {
        return false;
    }

    STORM_ASSERT(entity->GetType() & CMapBaseObj::Type_Entity);
    return entity->QueryMapObjAreaTable(groupRec, rootRec, wmoGroupId);
}

int32_t World::QueryAreaIdAtPosition(const C3Vector* position, int32_t* areaId) {
    if (CMap::bDungeon) {
        const MapRec* mapRec = g_table<MapRec>.Find(s_mapId);
        STORM_ASSERT(mapRec);

        if (mapRec->m_areaTableID) {
            *areaId = mapRec->m_areaTableID;
            return 1;
        }
    }

    C3Vector start(position->x, position->y, position->z + 0.33f);
    C3Vector end(position->x, position->y, position->z - 1760.0f);
    float terrainDistance = 1.0f;
    CMapChunk* chunk = nullptr;
    bool hitTerrain = CMap::VectorIntersectTerrain(&start, &end, &terrainDistance, WORLD_QUERY_TERRAIN | WORLD_QUERY_LIQUID, &chunk);
    float objectDistance = 1.0f;
    bool hitObject = false;
    CMapObjDef* mapObjDef = nullptr;
    CMapObjDefGroup* mapObjDefGroup = nullptr;

    if ((CWorld::enables & Enables::Enable_MapObjs) && CMap::VectorIntersect(&start, &end, WORLD_QUERY_WMO_COLLISION, MAPOBJ_FLAG_NO_HITTEST | MAPOBJ_FLAG_NO_DEPTH_SORT, &objectDistance, nullptr, &mapObjDef, &mapObjDefGroup)) {
        hitObject = true;
    }

    if ((!hitTerrain || (hitObject && objectDistance <= terrainDistance)) && hitObject) {
        CMapObjGroup* group = mapObjDef->mapObj->GetGroup(mapObjDefGroup->groupNum, 0);
        const WMOAreaTableRec* rec = GetWMOAreaRec(mapObjDef->mapObj->root->areaRootId, mapObjDef->nameSet, group->data->areaGroupId);

        if (rec && rec->m_areaTableID) {
            *areaId = rec->m_areaTableID;
            return 1;
        }
    }

    *areaId = CMap::QueryAreaIdTerrain(position);
    return 1;
}

double World::GetFramerate() {
    double total = 0.0;
    int32_t index = profIdx;

    for (int32_t i = 30; i; i--) {
        total += profTimes[index++];

        if (index == 30) {
            index = 0;
        }
    }

    double average = total * 0.033333335;

    if (average >= 0.001) {
        return 1.0 / average;
    }

    return 1000.0;
}

void World::ObjectSetUpdateCallback(CMapEntity* entity, int32_t (*func)(void*, uint32_t, uint64_t, uintptr_t), void* param) {
    entity->m_func = func;
    entity->funcParam = param;
}

CMapEntity* CMap::ObjectCreateStatic(CM2Model* model, const C44Matrix& matrix, MAP_OBJECT_FUNC func, void* funcParam, uintptr_t param32) {
    STORM_ASSERT(CMap::bActive);

    CMapEntity* entity = CMap::AllocEntity(0);
    entity->AddType(CMapBaseObj::Type_UserCreated);
    entity->staticFlags = (entity->staticFlags & ~MAP_STATIC_FLAGS::MAP_STATIC_FLAG_STATIC_CREATE_CLEAR_MASK) | MAP_STATIC_FLAGS::MAP_STATIC_FLAG_ALWAYS_ANIMATE;
    entity->flags = MAPOBJ_FLAG_UNPLACED;
    entity->m_func = nullptr;
    entity->frameSlot = 0;
    C3Vector ambient = CMap::s_mapLight->light.m_ambColor;
    CImVector color;
    color.b = static_cast<uint8_t>(static_cast<int32_t>(ambient.z > 0.0f ? (ambient.z < 1.0f ? ambient.z * 255.0f + 0.5f : 255.0f) : 0.0f));
    color.g = static_cast<uint8_t>(static_cast<int32_t>(ambient.y > 0.0f ? (ambient.y < 1.0f ? ambient.y * 255.0f + 0.5f : 255.0f) : 0.0f));
    color.r = static_cast<uint8_t>(static_cast<int32_t>(ambient.x > 0.0f ? (ambient.x < 1.0f ? ambient.x * 255.0f + 0.5f : 255.0f) : 0.0f));
    color.a = 0xFF;
    entity->targetAmbientColor = color;
    entity->m2AmbientColor = color;
    entity->funcParam32 = param32;
    entity->model = model;
    entity->sphere.c.x = matrix.d0;
    entity->sphere.c.y = matrix.d1;
    entity->diffuseLightScale = 1.0f;
    entity->sphere.c.z = matrix.d2;
    entity->targetDiffuseLightScale = 1.0f;
    entity->sphere.r = 0.0f;
    entity->visCenter = entity->sphere.c;
    ambient = CMap::s_mapLight->light.m_ambColor;
    color.b = static_cast<uint8_t>(static_cast<int32_t>(ambient.z > 0.0f ? (ambient.z < 1.0f ? ambient.z * 255.0f + 0.5f : 255.0f) : 0.0f));
    color.g = static_cast<uint8_t>(static_cast<int32_t>(ambient.y > 0.0f ? (ambient.y < 1.0f ? ambient.y * 255.0f + 0.5f : 255.0f) : 0.0f));
    color.r = static_cast<uint8_t>(static_cast<int32_t>(ambient.x > 0.0f ? (ambient.x < 1.0f ? ambient.x * 255.0f + 0.5f : 255.0f) : 0.0f));
    color.a = 0xFF;
    entity->targetAmbientColor = color;
    entity->m2AmbientColor = color;
    entity->scale = CMath::sqrt_(matrix.a2 * matrix.a2 + matrix.a1 * matrix.a1 + matrix.a0 * matrix.a0);
    entity->position.x = matrix.d0;
    entity->position.y = matrix.d1;
    entity->staticFlags |= MAP_STATIC_FLAGS::MAP_STATIC_FLAG_ALWAYS_ANIMATE;
    entity->position.z = matrix.d2;
    CMap::LinkStaticEntity(entity);

    if (entity->model) {
        if (IsInvisibleStalker(*model)) {
            entity->staticFlags |= MAP_STATIC_FLAGS::MAP_STATIC_FLAG_INVISIBLE_STALKER;
        }

        entity->model->m_lightingCallback = CMapStaticEntity::ModelLightingCallback;
        entity->model->m_lightingArg = entity;
        entity->model->m_refCount++;
    }

    entity->m_func = func;
    entity->funcParam = funcParam;
    return entity;
}

CMapEntity* CMap::ObjectCreateStaticEx(CM2Model* model, const C44Matrix& matrix, MAP_OBJECT_FUNC func, void* funcParam, uint64_t param64, uintptr_t param32, const char* file, int32_t line) {
    STORM_ASSERT(CMap::bActive);

    CMapEntity* entity = CMap::AllocEntity(0);
    entity->AddType(CMapBaseObj::Type_StaticEntityEx);
    entity->staticFlags = (entity->staticFlags & ~MAP_STATIC_FLAGS::MAP_STATIC_FLAG_STATIC_EX_CREATE_CLEAR_MASK) | MAP_STATIC_FLAGS::MAP_STATIC_FLAG_ALWAYS_ANIMATE;
    entity->m_func = nullptr;
    entity->frameSlot = 0;
    entity->flags = MAPOBJ_FLAG_UNPLACED;
    C3Vector ambient = CMap::s_mapLight->light.m_ambColor;
    CImVector color;
    color.b = static_cast<uint8_t>(static_cast<int32_t>(ambient.z > 0.0f ? (ambient.z < 1.0f ? ambient.z * 255.0f + 0.5f : 255.0f) : 0.0f));
    color.g = static_cast<uint8_t>(static_cast<int32_t>(ambient.y > 0.0f ? (ambient.y < 1.0f ? ambient.y * 255.0f + 0.5f : 255.0f) : 0.0f));
    color.r = static_cast<uint8_t>(static_cast<int32_t>(ambient.x > 0.0f ? (ambient.x < 1.0f ? ambient.x * 255.0f + 0.5f : 255.0f) : 0.0f));
    color.a = 0xFF;
    entity->targetAmbientColor = color;
    entity->m2AmbientColor = color;
    entity->flags = MAPOBJ_FLAG_UNPLACED;
    entity->funcParam32 = param32;
    entity->funcParam64 = param64;
    entity->model = model;
    entity->sphere.c.x = matrix.d0;
    entity->sphere.c.y = matrix.d1;
    entity->diffuseLightScale = 1.0f;
    entity->sphere.c.z = matrix.d2;
    entity->targetDiffuseLightScale = 1.0f;
    entity->sphere.r = 0.0f;
    entity->visCenter = entity->sphere.c;
    ambient = CMap::s_mapLight->light.m_ambColor;
    color.b = static_cast<uint8_t>(static_cast<int32_t>(ambient.z > 0.0f ? (ambient.z < 1.0f ? ambient.z * 255.0f + 0.5f : 255.0f) : 0.0f));
    color.g = static_cast<uint8_t>(static_cast<int32_t>(ambient.y > 0.0f ? (ambient.y < 1.0f ? ambient.y * 255.0f + 0.5f : 255.0f) : 0.0f));
    color.r = static_cast<uint8_t>(static_cast<int32_t>(ambient.x > 0.0f ? (ambient.x < 1.0f ? ambient.x * 255.0f + 0.5f : 255.0f) : 0.0f));
    color.a = 0xFF;
    entity->targetAmbientColor = color;
    entity->m2AmbientColor = color;
    entity->scale = CMath::sqrt_(matrix.a2 * matrix.a2 + matrix.a1 * matrix.a1 + matrix.a0 * matrix.a0);
    entity->position.x = matrix.d0;
    entity->position.y = matrix.d1;
    entity->position.z = matrix.d2;
    CMap::LinkStaticEntity(entity);

    if (entity->model) {
        if (IsInvisibleStalker(*model)) {
            entity->staticFlags |= MAP_STATIC_FLAGS::MAP_STATIC_FLAG_INVISIBLE_STALKER;
        }

        entity->model->m_lightingCallback = CMapStaticEntity::ModelLightingCallback;
        entity->model->m_lightingArg = entity;
        entity->model->m_refCount++;
    }

    entity->m_func = func;
    entity->funcParam = funcParam;
    return entity;
}

int32_t World::QueryMapObjFileName(CMapEntity* entity, const char** fileName) {
    if (!entity) {
        return 0;
    }

    STORM_ASSERT(entity->GetType() & CMapBaseObj::Type_Entity);
    return entity->QueryMapObjFileName(fileName);
}

bool World::QueryMapObjMinimap(CMapEntity* entity, CAaBox* box, TSStackArray<MINIMAPQUADINFO>* quads, uint32_t maxQuads, int32_t inside, uint8_t indoorArea) {
    if (!entity) {
        return false;
    }

    STORM_ASSERT(entity->GetType() & CMapBaseObj::Type_Entity);
    return entity->QueryMapObjMinimap(box, quads, maxQuads, inside, indoorArea);
}

bool World::QueryMapObjMatrix(CMapEntity* entity, C44Matrix* matrix, C44Matrix* invMatrix) {
    if (!entity) {
        return false;
    }

    STORM_ASSERT(entity->GetType() & CMapBaseObj::Type_Entity);
    return entity->QueryMapObjMatrix(matrix, invMatrix);
}

HOOK_KEPT // draws the world
void CWorldScene::RenderWeather() {
    World::s_weather->Render();
}

HOOK_KEPT // draws the world
void CWorldScene::RenderBarriers(float elapsedSec) {
    CWorldScene::s_barrier.Render(CWorldScene::s_activeWorldView, elapsedSec);
}

void World::ObjectSetRenderEnabled(CMapBaseObj* baseObj, BOOL enable) {
    STORM_ASSERT(baseObj);

    if (enable) {
        baseObj->flags = static_cast<MapObjFlag>(baseObj->flags & ~MAPOBJ_FLAG_DISABLED);
    } else {
        baseObj->flags = static_cast<MapObjFlag>(baseObj->flags | MAPOBJ_FLAG_DISABLED);
    }

    if (!(baseObj->GetType() & CMapBaseObj::Type_MapObjDef)) {
        return;
    }

    CMap::SolidsChanged();
    CMapObjDef* mapObjDef = static_cast<CMapObjDef*>(baseObj);

    for (CMapBaseObjLink* link = mapObjDef->groupLinkList.Head(); link; link = mapObjDef->groupLinkList.Next(link)) {
        CMapObjDefGroup* group = static_cast<CMapObjDefGroup*>(link->owner);
        CMapBaseObjLink* next;

        for (CMapBaseObjLink* entityLink = group->entityLinkList.Head(); entityLink; entityLink = next) {
            next = group->entityLinkList.Next(entityLink);
            STORM_ASSERT(entityLink->owner->GetType() & CMapBaseObj::Type_Entity);
            CMapEntity* entity = static_cast<CMapEntity*>(entityLink->owner);
            CMap::FreeBaseObjLink(entityLink);
            CMap::UpdateEntity(entity);
        }
    }
}

void World::GetFrustumCorners(C3Vector* corners) {
    CWorldScene::GetFrustumCorners(corners);
}

int32_t World::QueryGroundType(CMapEntity* entity, int32_t* groundType) {
    if (!entity) {
        return 0;
    }

    STORM_ASSERT(entity->GetType() & CMapBaseObj::Type_Entity);
    if (entity->groundType == -1) {
        return 0;
    }

    *groundType = entity->groundType;
    return 1;
}

void World::UpdateObjectFadeouts() {
    uint32_t now = OsGetAsyncTimeMs();

    for (SWModelFadeout* fadeout = s_fadeoutList.Head(); fadeout; ) {
        int32_t elapsed = now - fadeout->m_startTime;
        CM2Model* model = fadeout->m_entity->model;
        SWModelFadeout* next = s_fadeoutList.Next(fadeout);

        if (elapsed <= 2000 && model->CanUpdateNonReadyTextures()) {
            if (fadeout->m_transportGuid) {
                CGObject_C* transport = ClntObjMgrObjectPtr(fadeout->m_transportGuid, TYPE_GAMEOBJECT, __FILE__, __LINE__);

                if (transport) {
                    model->SetWorldTransform(fadeout->m_localTransform * transport->GetMatrix());
                } else {
                    fadeout->m_transportGuid = WOWGUID();
                }
            }

            float alpha = (1.0f - static_cast<float>(elapsed) * 0.0005f) * fadeout->m_alpha;

            if (alpha >= 0.0f) {
                model->SetFadeAlpha(alpha <= 1.0f ? alpha * ((3.0f - (alpha + alpha)) * alpha) : 1.0f);
            } else {
                model->SetFadeAlpha(0.0f);
            }
        } else {
            World::ObjectDestroy(fadeout->m_entity);
            fadeout->m_entity = nullptr;
            fadeout->m_link.Unlink();
            s_fadeoutDataPool.LinkToTail(fadeout);
        }

        fadeout = next;
    }
}

void World::ObjectSetMoveable(CMapEntity* baseObj, int32_t moveable) {
    STORM_ASSERT(baseObj);

    if (moveable) {
        baseObj->flags = static_cast<MapObjFlag>(baseObj->flags | MAPOBJ_FLAG_PROJ_TEX);
    } else {
        baseObj->flags = static_cast<MapObjFlag>(baseObj->flags & ~MAPOBJ_FLAG_PROJ_TEX);
    }
}

static int32_t ObjectFadeoutCallback(void* param, uint32_t flags, uint64_t param64, uintptr_t param32) {
    CMapEntity* entity = static_cast<CMapEntity*>(param);

    if (!entity) {
        return 0;
    }

    if (flags & MAP_OBJECT_FUNC_VISIBLE) {
        entity->model->SetAnimating(1);
        CM2Model* model = entity->model;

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

        return 1;
    }

    CM2Model* model = entity->model;

    if (model->m_attachParent) {
        model->m_runtimeFlags &= ~M2_FLAGS::M2_ATTACHED_DRAW_ENABLED;
    } else {
        model->m_runtimeFlags &= ~M2_FLAGS::M2_DRAW_ENABLED;
    }

    if (model->m_attachParent) {
        model->m_runtimeFlags &= ~M2_FLAGS::M2_ATTACHED_PARTICLES_ENABLED;
    } else {
        model->m_runtimeFlags &= ~M2_FLAGS::M2_PARTICLES_ENABLED;
    }

    entity->model->SetAnimating(0);
    model = entity->model;

    if (model->m_attachParent) {
        model->m_runtimeFlags &= ~M2_FLAGS::M2_ATTACHED_PARTICLES_ENABLED;
    } else {
        model->m_runtimeFlags &= ~M2_FLAGS::M2_PARTICLES_ENABLED;
    }

    return 1;
}

void CGObject_C::PrepareToFadeInt(CMapEntity* entity, float alpha, uint64_t transportGuid) {
    if (!entity) {
        return;
    }

    if (!entity->model || !entity->model->IsDrawable(0, 0) || alpha < 0.01f || (entity->staticFlags & MAP_STATIC_FLAGS::MAP_STATIC_FLAG_HIDDEN)) {
        World::ObjectDestroy(entity);
        return;
    }

    SWModelFadeout* fadeout = s_fadeoutDataPool.Head();

    if (!fadeout) {
        fadeout = s_fadeoutDataPool.NewNode(TSLIST_NEWNODE_UNLINKED, 0, 0);
    }

    fadeout->m_entity = entity;
    fadeout->m_startTime = OsGetAsyncTimeMs();
    fadeout->m_alpha = alpha;

    if (transportGuid) {
        CGObject_C* transport = ClntObjMgrObjectPtr(WOWGUID{ transportGuid }, TYPE_GAMEOBJECT, __FILE__, __LINE__);

        if (transport) {
            fadeout->m_transportGuid.m_guid = transportGuid;
            C44Matrix world = entity->model->m_worldTransform;
            fadeout->m_localTransform = world * transport->GetMatrix().AffineInverse();
        } else {
            fadeout->m_transportGuid = WOWGUID();
        }
    } else {
        fadeout->m_transportGuid = WOWGUID();
    }

    s_fadeoutList.LinkToTail(fadeout);
    entity->m_func = ObjectFadeoutCallback;
    entity->funcParam = entity;
}

void World::NewFootprint(int32_t textureId, const float* size, const C3Vector* position, float facing, int32_t left, int32_t terrainType, int32_t activePlayer) {
    CMap::NewFootprint(textureId, size, position, facing, left, terrainType, activePlayer);
}

int32_t World::QueryOutdoors(CMapEntity* entity) {
    if (!entity) {
        return 1;
    }

    STORM_ASSERT(entity->GetType() & CMapBaseObj::Type_Entity);
    CMapObjDef* mapObjDef;
    CMapObj* mapObj;
    CMapObjDefGroup* mapObjDefGroup;
    CMapObjGroup* mapObjGroup = nullptr;

    if (entity->GetMapObjAndGroup(mapObjDef, mapObj, mapObjDefGroup, mapObjGroup, 0)) {
        int32_t outdoors = (mapObjGroup->flags & BuildingGroup::F_EXTERIOR) != 0;
        const WMOAreaTableRec* rec = GetWMOAreaRec(mapObj->root->areaRootId, mapObjDef->nameSet, mapObjGroup->data->areaGroupId);

        if (!rec) {
            return outdoors;
        }

        if (rec->m_Flags & WMO_AREA_FLAG_FORCE_OUTDOORS) {
            return 1;
        }

        return (rec->m_Flags & WMO_AREA_FLAG_FORCE_INDOORS) ? 0 : outdoors;
    }

    int32_t areaId = CMap::QueryAreaIdTerrain(&entity->position);
    const AreaTableRec* area = g_table<AreaTableRec>.Find(areaId);

    if (!area || (area->m_flags & AREA_FLAG_FORCE_OUTDOORS)) {
        return 1;
    }

    return (area->m_flags & AREA_FLAG_FORCE_INDOORS) ? 0 : 1;
}

CMapBaseObj* CWorld::ObjectCreate(const char* name, const C3Vector& position, float facing, BOOL waitLoad, int32_t snap, uint64_t guid, uint32_t doodadSetCount, const int16_t* doodadSets, float* radius, uint32_t id) {
    STORM_ASSERT(CMap::bActive);

    const char* extension = SStrChrR(name, '.');

    if (extension && !SStrCmpI(extension, ".wmo", STORM_MAX_STR)) {
        CMapObjDef* mapObjDef = CMap::CreateMapObjDef(name, &position, facing, waitLoad, doodadSetCount, doodadSets, radius, id);
        STORM_ASSERT(mapObjDef);
        mapObjDef->objectGuid.m_guid = guid;
        CMapBaseObjLink* link = CMap::AllocBaseObjLink(mapObjDef);
        link->ref = nullptr;
        CMap::mapObjDefLinkList.LinkToTail(link);

        if (snap) {
            CMap::SnapBaseObjToSubChunk(mapObjDef, &position, facing);
            CMapObjDef::UpdatePos(mapObjDef, &position, facing, 0.0f, 0.0f);
        }

        mapObjDef->AddRef();

        return mapObjDef;
    }

    CMapDoodadDef* doodadDef = CMap::CreateDoodadDef(name, &position, facing, waitLoad);
    STORM_ASSERT(doodadDef);
    doodadDef->staticFlags |= (MAP_STATIC_FLAGS::MAP_STATIC_FLAG_EXTERNAL | MAP_STATIC_FLAGS::MAP_STATIC_FLAG_LINK_MULTIPLE_WMO_GROUPS);
    doodadDef->collisionGuid.m_guid = guid;

    if (snap) {
        CMap::SnapBaseObjToSubChunk(doodadDef, &position, facing);
        CMap::UpdateDoodadDef(doodadDef, &position, facing);
    }

    doodadDef->AddRef();

    return doodadDef;
}

void World::ObjectSetSequenceFinishedCallback(CMapEntity* baseObj, void (*callback)(CM2Model* model, uint32_t boneId, uint32_t sequenceId, int32_t interrupted, uint32_t time, uint64_t param), uint64_t param, uint16_t specialDoodadSet) {
    STORM_ASSERT(baseObj);

    if (baseObj->GetType() & CMapBaseObj::Type_MapObjDef) {
        static_cast<CMapObjDef*>(static_cast<CMapBaseObj*>(baseObj))->SetSequenceFinishedCallback(callback, param, specialDoodadSet);
    } else if (baseObj->GetType() & CMapBaseObj::Type_DoodadDef) {
        STORM_ASSERT(specialDoodadSet==0);

        if (baseObj->model) {
            baseObj->model->SetSequenceCallback(callback, param);
        }
    }
}

void World::ObjectUpdate(CMapBaseObj* object, const C3Vector* position, float facing, float pitch, float roll, BOOL snap) {
    if (snap) {
        CMap::SnapBaseObjToSubChunk(object, position, facing);
    }

    if (object->GetType() & CMapBaseObj::Type_MapObjDef) {
        CMapObjDef::UpdatePos(static_cast<CMapObjDef*>(object), position, facing, pitch, roll);
    } else if (object->GetType() & CMapBaseObj::Type_DoodadDef) {
        CMap::UpdateDoodadDef(static_cast<CMapDoodadDef*>(object), position, facing);
    }
}

void World::ObjectUpdate(CMapEntity* entity, const C44Matrix& matrix) {
    CMapBaseObj* object = entity;

    if (object->GetType() & CMapBaseObj::Type_MapObjDef) {
        CMapObjDef::UpdateMatrix(reinterpret_cast<CMapObjDef*>(object), matrix);
    } else if (object->GetType() & CMapBaseObj::Type_DoodadDef) {
        CMap::UpdateDoodadDefTransform(reinterpret_cast<CMapDoodadDef*>(object), matrix);
    }
}

void World::SetFrameCntCallback(void (*callback)()) {
    s_FrameCntCallback = callback;
}

bool World::ObjectTestConvexVolume(CMapEntity* baseObj, const C3Vector& point) {
    STORM_ASSERT(baseObj);

    uint16_t type = baseObj->GetType();

    if (type & CMapBaseObj::Type_MapObjDef) {
        STORM_ASSERT(static_cast<CMapObjDef*>(static_cast<CMapBaseObj*>(baseObj))->mapObj);
        return static_cast<CMapObjDef*>(static_cast<CMapBaseObj*>(baseObj))->mapObj->TestConvexVolume(point);
    }

    if (!(type & CMapBaseObj::Type_DoodadDef)) {
        return true;
    }

    CM2Model* model = static_cast<CMapStaticEntity*>(static_cast<CMapBaseObj*>(baseObj))->model;

    if (!model || !model->IsLoaded(0, 0)) {
        return false;
    }

    model = static_cast<CMapStaticEntity*>(static_cast<CMapBaseObj*>(baseObj))->model;

    if (!(model->m_shared->m_flags & CM2Shared::SHARED_FLAGS::FLAG_MODEL_LOADED)) {
        model->WaitForLoad(nullptr);
    }

    CAaBox bounds = model->m_shared->Model().collisionBounds;
    C4Plane planes[6];
    planes[0].n = C3Vector(1.0f, 0.0f, 0.0f);
    planes[0].d = -bounds.t.x;
    planes[1].n = C3Vector(0.0f, 1.0f, 0.0f);
    planes[1].d = -bounds.t.y;
    planes[2].n = C3Vector(0.0f, 0.0f, 1.0f);
    planes[2].d = -bounds.t.z - 1.6404123f - 0.013888889f;
    planes[3].n = C3Vector(-1.0f, 0.0f, 0.0f);
    planes[3].d = bounds.b.x;
    planes[4].n = C3Vector(0.0f, -1.0f, 0.0f);
    planes[4].d = bounds.b.y;
    planes[5].n = C3Vector(0.0f, 0.0f, -1.0f);
    planes[5].d = bounds.b.z;

    for (uint32_t i = 0; i < 6; i++) {
        if (planes[i].n.x * point.x + planes[i].n.z * point.z + planes[i].n.y * point.y + planes[i].d > 0.0f) {
            return false;
        }
    }

    return true;
}

int32_t CWorld::s_waterRipples = 1;

int32_t CWorld::ConsoleCommand_WaterRipples(const char* command, const char* arguments) {
    sscanf(arguments, "%d", &CWorld::s_waterRipples);
    return 1;
}

int32_t CWorld::ConsoleCommand_WaterParticulates(const char* command, const char* arguments) {
    if (CWorld::enables & Enables::Enable_Particulates) {
        ConsoleWrite("Particulates disabled", DEFAULT_COLOR);
        CWorld::enables &= ~Enables::Enable_Particulates;
    } else {
        ConsoleWrite("Particulates enabled", DEFAULT_COLOR);
        CWorld::enables |= Enables::Enable_Particulates;
    }

    return 1;
}

int32_t CWorld::ConsoleCommand_ShowCull(const char* command, const char* arguments) {
    if (CWorld::enables & Enables::Enable_Culling) {
        ConsoleWrite("Terrain culling disabled.", DEFAULT_COLOR);
        CWorld::enables &= ~Enables::Enable_Culling;
    } else {
        ConsoleWrite("Terrain culling enabled.", DEFAULT_COLOR);
        CWorld::enables |= Enables::Enable_Culling;
    }

    return 1;
}

int32_t CWorld::ConsoleCommand_ShowShadow(const char* command, const char* arguments) {
    if (CWorld::enables & Enables::Enable_Shadow) {
        ConsoleWrite("Terrain shadow disabled.", DEFAULT_COLOR);
        CWorld::enables &= ~Enables::Enable_Shadow;
    } else {
        ConsoleWrite("Terrain shadow enabled.", DEFAULT_COLOR);
        CWorld::enables |= Enables::Enable_Shadow;
    }

    return 1;
}

// A switch with no effect: nothing reads CWorld::bShowSimpleDoodads in 0.5.3, 0.9.1 or 3.3.5 (only CWorld::Initialize
// and this command write it). 4.1 has neither the flag nor the command.
int32_t CWorld::ConsoleCommand_ShowSimpleDoodads(const char* command, const char* arguments) {
    if (CWorld::bShowSimpleDoodads) {
        ConsoleWrite("Simple doodads disabled.", DEFAULT_COLOR);
        CWorld::bShowSimpleDoodads = 0;
        return 1;
    }

    ConsoleWrite("Simple doodads enabled.", DEFAULT_COLOR);
    int32_t result = 1;
    CWorld::bShowSimpleDoodads = result;
    return result;
}

int32_t CWorld::ConsoleCommand_ShowDetailDoodads(const char* command, const char* arguments) {
    if (CWorld::enables & Enables::Enable_DetailDoodads) {
        ConsoleWrite("Detail doodads disabled.", DEFAULT_COLOR);
        CWorld::enables &= ~Enables::Enable_DetailDoodads;
    } else {
        ConsoleWrite("Detail doodads enabled.", DEFAULT_COLOR);
        CWorld::enables |= Enables::Enable_DetailDoodads;
    }

    return 1;
}

int32_t CWorld::ConsoleCommand_ShowLowDetail(const char* command, const char* arguments) {
    if (CWorld::enables & Enables::Enable_LowDetail) {
        ConsoleWrite("Terrain low detail disabled.", DEFAULT_COLOR);
        CWorld::enables &= ~Enables::Enable_LowDetail;
    } else {
        ConsoleWrite("Terrain low detail enabled.", DEFAULT_COLOR);
        CWorld::enables |= Enables::Enable_LowDetail;
    }

    return 1;
}

int32_t CWorld::ConsoleCommand_MaxLOD(const char* command, const char* arguments) {
    uint32_t lod;
    sscanf(arguments, "%d", &lod);

    if (lod > 3) {
        World::lodMax = 3;
        return 1;
    }

    if (lod < 2) {
        lod = 2;
    }

    World::lodMax = lod;
    return 1;
}

int32_t CWorld::ConsoleCommand_DetailDoodadAlpha(const char* command, const char* arguments) {
    uint32_t alphaRef;
    sscanf(arguments, "%d", &alphaRef);

    if (alphaRef <= 0xFF) {
        CWorld::detailDoodadAlphaRef = alphaRef;
    } else {
        ConsoleWrite("Alpha ref range 0 - 255.", DEFAULT_COLOR);
    }

    return 1;
}

int32_t CWorld::ConsoleCommand_CharacterAmbient(const char* command, const char* arguments) {
    float ambient;
    sscanf(arguments, "%f", &ambient);

    if (ambient < 0.0f || ambient > 1.0f) {
        ConsoleWrite("Ambient multiply range 0.0 - 1.0.", DEFAULT_COLOR);
        return 1;
    }

    CMapStaticEntity::s_characterAmbient = ambient + ambient + 1.0f;
    s_disableAreaAmbient = ambient > 0.0f;
    return 1;
}

int32_t CWorld::ConsoleCommand_SetShadow(const char* command, const char* arguments) {
    float color[4];
    sscanf(arguments, "%f %f %f %f", &color[0], &color[1], &color[2], &color[3]);

    for (uint32_t i = 0; i < 4; i++) {
        if (color[i] < 0.0f || color[i] > 1.0f) {
            ConsoleWrite("Color values must be in range (0.0,1.0).", DEFAULT_COLOR);
            return 0;
        }
    }

    CImVector argb;
    argb.b = static_cast<uint8_t>(color[3] * 255.0f);
    argb.g = static_cast<uint8_t>(color[2] * 255.0f);
    argb.r = static_cast<uint8_t>(color[1] * 255.0f);
    argb.a = static_cast<uint8_t>(static_cast<int32_t>(255.0f * color[0]));
    CWorld::SetShadowColor(argb);
    return 1;
}
