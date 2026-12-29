#include "game/world/map/GroundArrival.h"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include "engine/casc/download/FileGroup.h"
#include "engine/core/files/SFile2-Core.h"
#include "engine/core/files/StorageFiles.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/math/C3Vector.h"
#include "engine/math/NTempest.h"
#include "engine/math/geometry/CAaBox.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Shared.h"
#include "engine/services/AsyncFile.h"
#include "game/app/LoadingScreen.h"
#include "game/world/buildings/BuildingData.h"
#include "game/world/buildings/CMapObj.h"
#include "game/world/buildings/MapObjDef.h"
#include "game/world/buildings/MapObjGroup.h"
#include "game/world/doodads/MapDoodadDef.h"
#include "game/world/map/CMap.h"
#include "game/world/map/CMapBaseObjLink.h"
#include "game/world/terrain/CMapArea.h"
#include "game/world/terrain/CMapChunk.h"
#include "game/world/terrain/TerrainData.h"

using namespace std::chrono_literals;

namespace {

/// In yards: one walks into it before the next file could come, and it is likely to be wanted soon.
constexpr float NEAR_REACH = 100.0f;
constexpr float SOON_REACH = 600.0f;
/// The room of somebody who stands or lands.
constexpr float STANDING_REACH = 5.0f;

using Ranks = std::unordered_map<CAsyncObject*, Casc::Priority>;

/// The same file may be wanted at several places: the nearest counts.
void Note(Ranks& ranks, CAsyncObject* object, float squaredDistance) {
    if (!object) {
        return;
    }

    const Casc::Priority priority = squaredDistance < NEAR_REACH * NEAR_REACH ? Casc::Priority::Now : squaredDistance < SOON_REACH * SOON_REACH ? Casc::Priority::Soon : Casc::Priority::Ahead;
    const auto [found, isNew] = ranks.try_emplace(object, priority);
    found->second = std::min(found->second, priority);
}

CAaBox BoxAround(const C3Vector& place, float reach) {
    const C3Vector side(reach, reach, reach);
    return CAaBox(place - side, place + side);
}

/// Calls `take` with each group of a building that is asked for and not there yet.
template <class Take>
void ForEachComingGroup(CMapObjDef& def, const Take& take) {
    for (CMapBaseObjLink* link = def.groupLinkList.Head(); link; link = def.groupLinkList.Next(link)) {
        const CMapObjDefGroup* const group = static_cast<CMapObjDefGroup*>(link->owner);

        if (def.mapObj->IsGroupLoading(group->groupNum)) {
            take(*group);
        }
    }
}

bool IsOnItsWay(CMapObjDef& def, const CAaBox& box) {
    if (!box.Intersects(def.bbox)) {
        return false;
    }

    if (!def.mapObj->isGroupLoaded) {
        return def.mapObj->asyncObject != nullptr;
    }

    bool isComing = false;
    ForEachComingGroup(def, [&](const CMapObjDefGroup& group) { isComing |= box.Intersects(group.aaBox); });
    return isComing;
}

bool AreSolidsHere(const CAaBox& box) {
    for (CMapBaseObjLink* link = CMap::areaLinkList.Head(); link; link = CMap::areaLinkList.Next(link)) {
        const CMapArea* const area = static_cast<CMapArea*>(link->owner);

        if (area->asyncObject && box.b.x <= area->bounds.t.x && box.b.y <= area->bounds.t.y && box.t.x >= area->bounds.b.x && box.t.y >= area->bounds.b.y) {
            return false;
        }
    }

    for (CMapObjDef* def = CMap::mapObjDefHash.m_fulllist.Head(); def; def = CMap::mapObjDefHash.m_fulllist.Next(def)) {
        if (IsOnItsWay(*def, box)) {
            return false;
        }
    }

    return true;
}

/// Calls `take` with each picture of the ground in a box, which is asked for when it was not yet.
template <class Take>
void ForEachGroundPicture(CMapArea& area, const CAaBox& box, const Take& take) {
    if (!area.tile || box.b.x > area.bounds.t.x || box.b.y > area.bounds.t.y || box.t.x < area.bounds.b.x || box.t.y < area.bounds.b.y) {
        return;
    }

    for (const CMapChunk* const chunk : area.chunkTable) {
        if (!chunk || !box.Intersects(chunk->bbox)) {
            continue;
        }

        for (const TerrainLayer& layer : chunk->layers) {
            CMapAreaTexture& picture = area.m_textures[layer.texture];

            if (!picture.m_texture) {
                area.LoadTerrainTexture(picture, layer.texture);
            }

            take(picture.m_texture);
        }
    }
}

/// Calls `take` with each picture of the groups of a building that are read and reach into a box.
template <class Take>
void ForEachBuildingPicture(CMapObjDef& def, const CAaBox& box, const Take& take) {
    if (!def.mapObj->isGroupLoaded || !box.Intersects(def.bbox)) {
        return;
    }

    for (CMapBaseObjLink* link = def.groupLinkList.Head(); link; link = def.groupLinkList.Next(link)) {
        const CMapObjDefGroup* const place = static_cast<CMapObjDefGroup*>(link->owner);

        if (!def.mapObj->IsGroupLoaded(place->groupNum) || !box.Intersects(place->aaBox)) {
            continue;
        }

        for (const BuildingBatch& batch : def.mapObj->GetGroup(place->groupNum, 1)->data->batches) {
            for (const HTEXTURE picture : def.mapObj->root->materials[batch.material].textures) {
                take(picture);
            }
        }
    }
}

/// Calls `take` with each picture of what one sees around a place, null ones too.
template <class Take>
void ForEachPicture(const C3Vector& place, const Take& take) {
    const CAaBox box = BoxAround(place, NEAR_REACH);

    for (CMapBaseObjLink* link = CMap::areaLinkList.Head(); link; link = CMap::areaLinkList.Next(link)) {
        ForEachGroundPicture(*static_cast<CMapArea*>(link->owner), box, take);
    }

    for (CMapObjDef* def = CMap::mapObjDefHash.m_fulllist.Head(); def; def = CMap::mapObjDefHash.m_fulllist.Next(def)) {
        ForEachBuildingPicture(*def, box, take);
    }

    for (CMapDoodadDef* def = CMap::doodadDefList.Head(); def; def = CMap::doodadDefList.Next(def)) {
        if (def->model && (def->position - place).SquaredMag() < NEAR_REACH * NEAR_REACH) {
            std::ranges::for_each(def->model->m_shared->GetTextures(), take);
        }
    }
}

} // namespace

void GroundArrival::Rank(const C3Vector& eye) {
    static std::chrono::steady_clock::time_point s_next;
    static Ranks s_ranks;
    const auto now = std::chrono::steady_clock::now();

    if (now < s_next || !AsyncFileReadComingCount()) {
        return;
    }

    s_next = now + 200ms;

    for (CMapBaseObjLink* link = CMap::areaLinkList.Head(); link; link = CMap::areaLinkList.Next(link)) {
        CMapArea* const area = static_cast<CMapArea*>(link->owner);

        if (area->asyncObject) {
            const float distance = NTempest::DistanceSquared(area->bounds, C2Vector(eye.x, eye.y));
            area->Rank(distance < NEAR_REACH * NEAR_REACH ? Casc::Priority::Now : distance < SOON_REACH * SOON_REACH ? Casc::Priority::Soon : Casc::Priority::Ahead);
        }
    }

    for (CMapObjDef* def = CMap::mapObjDefHash.m_fulllist.Head(); def; def = CMap::mapObjDefHash.m_fulllist.Next(def)) {
        if (!def->mapObj->isGroupLoaded) {
            Note(s_ranks, def->mapObj->asyncObject, NTempest::DistanceSquared(def->bbox, eye));
            continue;
        }

        ForEachComingGroup(*def, [&](const CMapObjDefGroup& group) {
            Note(s_ranks, def->mapObj->GetGroup(group.groupNum, 1)->asyncObject, NTempest::DistanceSquared(group.aaBox, eye));
        });
    }

    for (CMapDoodadDef* def = CMap::doodadDefList.Head(); def; def = CMap::doodadDefList.Next(def)) {
        if (def->model) {
            Note(s_ranks, def->model->m_shared->m_asyncObject, (def->position - eye).SquaredMag());
        }
    }

    for (const auto& [object, priority] : s_ranks) {
        AsyncFileReadRank(object, priority);
    }

    s_ranks.clear();
    ForEachPicture(eye, [](HTEXTURE picture) { TextureRank(picture, Casc::Priority::Now); });
}

bool GroundArrival::IsAllHere(const C3Vector& place) {
    if (!AreSolidsHere(BoxAround(place, NEAR_REACH))) {
        return false;
    }

    for (CMapDoodadDef* def = CMap::doodadDefList.Head(); def; def = CMap::doodadDefList.Next(def)) {
        if (def->model && def->model->m_shared->m_asyncObject && (def->position - place).SquaredMag() < NEAR_REACH * NEAR_REACH) {
            return false;
        }
    }

    bool areAllHere = true;
    ForEachPicture(place, [&](HTEXTURE picture) { areAllHere &= !picture || TextureIsLoaded(picture); });
    return areAllHere;
}

bool GroundArrival::IsGroundHere(const C3Vector& place) {
    return !AsyncFileReadComingCount() || AreSolidsHere(BoxAround(place, STANDING_REACH));
}

void GroundArrival::WaitForMap(const char* mapPath, const char* mapName) {
    if (!StorageFiles::HasServer()) {
        return;
    }

    std::vector<StorageFiles::Arrival> arrivals;

    for (const char* const end : { ".wdt", ".wdl", ".tex", "_fogs.wdt" }) {
        const std::string name = std::string(mapPath) + '\\' + mapName + end;

        if (StorageFiles::Arrival arrival = SFile::Bring(name.c_str(), Casc::Priority::Now)) {
            arrivals.push_back(std::move(arrival));
        }
    }

    while (!std::ranges::all_of(arrivals, &StorageFiles::Arrival::HasEnded) && LoadingScreenWait()) {
        AsyncFileReadWaitForRead(10);
        AsyncFileReadPollHandler(nullptr, nullptr);
    }
}
