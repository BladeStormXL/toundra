#pragma once

#include <cfloat>
#include <cstddef>
#include <cstdint>
#include <memory>
#include "engine/math/C3Vector.h"
#include "engine/math/geometry/CAaBox.h"
#include "engine/math/CImVector.h"
#include "engine/storm/stpl.h"
#include "engine/math/cpriorityq.h"
#include "game/world/lighting/DayNight.h"
#include "game/world/map/MapLoad.h"

struct MINIMAPQUADINFO;
class CMapObjDef;
namespace World { struct LiquidQueryResult; struct ObjectCollisionAnswer; }

class FogQ {
    public:
    float dist;
    uint32_t subscript;
};

class FogQueue : public CPriorityQ<FogQ, FogQ> {
    public:
    FogQueue(const uint32_t* params);
    FogQ Pop();
    void Push(float distance, uint32_t fogIndex);
};

class WMOAreaTableRec;

struct CMapEntity : public CMapStaticEntity {
    ~CMapEntity() override;
    void Tick();
    int32_t (*m_func)(void*, uint32_t, uint64_t, uintptr_t);
    void* funcParam;
    uint64_t funcParam64;
    uintptr_t funcParam32;
    uint32_t splitBodyBone; // CWorldScene::CullModelSplitBody bone (the unit torso key bone)
    C3Vector unused_00A8;
    uint32_t frameSlot; // port: slot + 1 in a CEntityVisibleSet of CWorldScene this frame, 0 for none
    int32_t groundType;
    uint16_t liquidType;
    bool isShown = false; // whether its callback let its model be drawn when the view had it last, and has not hidden it since
    CAaBox solidBounds{ C3Vector(-FLT_MAX, -FLT_MAX, -FLT_MAX), C3Vector(FLT_MAX, FLT_MAX, FLT_MAX) }; // CMap::ObjectSetSolidBounds
    std::unique_ptr<World::ObjectCollisionAnswer> lastAnswer; // to a query of the main thread, the guess of those ahead of it
    CImVector targetAmbientColor;
    float targetDiffuseLightScale;
    /// In the list of all of its kind that are loaded.
    TSLink<CMapEntity> lameAssLink;
    TSLink<CMapEntity> sortEntryLink;

    static int32_t QueryCameraFog(SMOFog* fog, CMapObjDef** mapObjDef, uint8_t* found, TSGrowableArray<uint32_t>** groups, float* distance);

    bool QueryInteriorLighting(CMapObjDef* mapObjDef, int32_t groupNum, uint32_t* faceIndex, C3Vector* pos) override;

    CMapEntity();
    int32_t QueryInterior();
    int32_t QueryMapObjZoneName(const char** zoneName);
    int32_t QueryMapObjSubzoneName(const char** subzoneName, int32_t* areaId);
    bool QueryMapObjAreaTable(const WMOAreaTableRec** groupRec, const WMOAreaTableRec** rootRec, int32_t* wmoGroupId);
    bool QueryMapObjIDs(int32_t* wmoId, int32_t* wmoHash, int32_t* groupNum);
    int32_t QueryMapObjFileName(const char** fileName);
    bool QueryMapObjMinimap(CAaBox* box, TSStackArray<MINIMAPQUADINFO>* quads, uint32_t maxQuads, int32_t inside, uint8_t indoorArea);
    bool QueryMapObjMatrix(C44Matrix* mtx, C44Matrix* invMtx);
    void QueryLiquidSounds(TSGrowableArray<World::LiquidQueryResult>& results, uint32_t* distance);
    bool UpdateMapObjLiquid();
};

// Cleared by CWorldScene while it walks the entity lists; CMap::UpdateEntity asserts it (inferred).
extern int32_t s_entityCanLink;
