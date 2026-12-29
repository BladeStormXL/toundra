#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>
#include "engine/storm/stpl.h"
#include "engine/math/C2iVector.h"
#include "engine/math/C3Vector.h"
#include "engine/math/geometry/CAaBox.h"
#include "engine/math/geometry/CAaSphere.h"
#include "game/world/map/FVBBList.h"
#include "game/world/map/MapDefs.h"

class CMapObjDef;
struct LowDetailTerrain;

class CMapAreaLow {
    public:
    enum FLAGS : uint32_t {
        NONE = 0x0,
        // Never set in this client; when set, the shared full-grid index buffer is not used.
        UNKNOWN_1 = 0x1,
    };

    uint32_t objectIndex;
    CAaBox bbox;
    CAaSphere sphere;
    C3Vector topLeft;
    C2iVector index;
    uint32_t indexCount;
    /// The heights of the tile and its holes, a word a row, in the low detail of the map; no holes for null.
    const int16_t* heights;
    const uint16_t* holes;
    TSLink<CMapAreaLow> horizonLink;
    FVBBList::Block* block;
    uint32_t flags;

    CMapAreaLow();
};

class CMapAreaLowHeap {
    public:
    uint32_t m_heapId;

    void Delete(CMapAreaLow* areaLow);
};

/** What is drawn past the far clip. */
struct FarThings {
    std::vector<CMapAreaLow*> areas;
    std::vector<CMapObjDef*> buildings;
};

class CMapLowDetail {
    private:
    /// What the file says; null for a map without low detail.
    std::unique_ptr<LowDetailTerrain> m_terrain;
    CMapAreaLow* m_areaTable [MAP_AREA_COUNT];
    TSGrowableArray<CMapObjDef*> m_mapObjDefList;
    /// Those of them that are not shown yet: some of their files are still on their way to this computer.
    std::vector<CMapObjDef*> m_comingBuildings;

    public:
    CMapLowDetail();
    ~CMapLowDetail();
    void CullHorizonAreas(const C3Vector* pos);
    /// Adds what the frustum of now holds. @param isMainView  what the occluders of the frame hide from the camera is left out
    void FindFarThings(const C3Vector& eye, bool isMainView, FarThings& things) const;
    void Load(const char* mapPath, const char* mapName);
    /// Goes on with the buildings whose files came. Each picture.
    void Update();
    void Purge();
    void Unload();
};
