#include "game/world/map/GroundArrival.h"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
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
#include "engine/math/geometry/CFacet.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Shared.h"
#include "engine/services/AsyncFile.h"
#include "game/app/LoadingScreen.h"
#include "game/world/buildings/BuildingData.h"
#include "game/world/buildings/CMapObj.h"
#include "game/world/buildings/MapObjDef.h"
#include "game/world/buildings/MapObjGroup.h"
#include "game/world/doodads/MapDoodadDef.h"
#include "game/world/World.h"
#include "game/world/WorldParam.h"
#include "game/world/queries/CWorldMath.h"
#include "game/world/map/CMap.h"
#include "game/world/map/CMapBaseObjLink.h"
#include "game/world/terrain/CMapArea.h"
#include "game/world/terrain/CMapChunk.h"
#include "game/world/terrain/TerrainData.h"

using namespace std::chrono_literals;

namespace {

using GroundArrival::Lack;

/// In yards: one walks into it before the next file could come, and it is likely to be wanted soon.
constexpr float NEAR_REACH = 100.0f;
constexpr float SOON_REACH = 600.0f;
/// The room of somebody who stands or lands.
constexpr float STANDING_REACH = 5.0f;
/// How far the place of a model or of a building may be from an end of it, when its size is not known.
constexpr float FLOOR_REACH = 50.0f;
/// Where a floor is looked for: from the knees down to where a fall is still harmless.
constexpr float ABOVE_FEET = 1.0f;
constexpr float BELOW_FEET = 8.0f;
/// More than the world is high.
constexpr float ANY_DEPTH = 20000.0f;

bool s_isMapMissing;

using Ranks = std::unordered_map<CAsyncObject*, Casc::Priority>;

/// The turns of one kind of file, near the player and a little farther.
struct Turns {
    Casc::Priority nearby;
    Casc::Priority soon;

    Casc::Priority At(float squaredDistance) const {
        return squaredDistance < NEAR_REACH * NEAR_REACH ? this->nearby : squaredDistance < SOON_REACH * SOON_REACH ? this->soon : Casc::Priority::Ahead;
    }
};

constexpr Turns GROUND = { Casc::Priority::NearGround, Casc::Priority::GroundSoon };
constexpr Turns BUILDINGS = { Casc::Priority::NearBuildings, Casc::Priority::BuildingsSoon };
constexpr Turns MODELS = { Casc::Priority::NearModels, Casc::Priority::ModelsSoon };

/// The same file may be wanted at several places: the nearest counts.
void Note(Ranks& ranks, CAsyncObject* object, const Turns& turns, float squaredDistance) {
    if (!object) {
        return;
    }

    const Casc::Priority priority = turns.At(squaredDistance);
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

/// One that could not be had has no object any more: nothing waits for it.
bool IsMissing(CAsyncObject* object, Lack lack) {
    return object && (lack == Lack::NotMade || AsyncFileReadIsComing(object));
}

bool IsMissing(CMapObjDef& def, const CAaBox& box, Lack lack) {
    if (!box.Intersects(def.bbox)) {
        return false;
    }

    if (!def.mapObj->isGroupLoaded) {
        return IsMissing(def.mapObj->asyncObject, lack);
    }

    // What is farther than the objects of the world are shown is never made.
    if (lack == Lack::NotMade && !(def.flags & MAPOBJ_FLAG_PREPARED) && CWorld::s_objectAreaOfInterest.Intersects(def.bbox)) {
        return true;
    }

    for (CMapBaseObjLink* link = def.groupLinkList.Head(); link; link = def.groupLinkList.Next(link)) {
        const CMapObjDefGroup* const group = static_cast<CMapObjDefGroup*>(link->owner);

        if (!box.Intersects(group->aaBox)) {
            continue;
        }

        const bool isMissing = def.mapObj->IsGroupLoading(group->groupNum) ? IsMissing(def.mapObj->GetGroup(group->groupNum, 1)->asyncObject, lack) : lack == Lack::NotMade && !(group->flags & MAPOBJ_FLAG_REFS_CREATED) && CWorld::s_objectAreaOfInterest.Intersects(group->aaBox);

        if (isMissing) {
            return true;
        }
    }

    return false;
}

bool IsTerrainMissing(const CAaBox& box, Lack lack) {
    const auto chunkAt = [](float place) { return static_cast<int32_t>((HALF_WORLD_SIZE - place) * OO_COORD_TO_CHUNK); };
    const CiRect& loaded = CWorld::gbChunkRect;
    const int32_t maxX = std::min({ chunkAt(box.b.y), loaded.maxX, MAP_CHUNKS_PER_MAP_AXIS - 1 });
    const int32_t maxY = std::min({ chunkAt(box.b.x), loaded.maxY, MAP_CHUNKS_PER_MAP_AXIS - 1 });

    for (int32_t y = std::max({ chunkAt(box.t.x), loaded.minY, 0 }); y <= maxY; y++) {
        for (int32_t x = std::max({ chunkAt(box.t.y), loaded.minX, 0 }); x <= maxX; x++) {
            if (!CMap::s_map.tiles[CMap::GetAreaIndex(x >> MAP_CHUNK_TO_AREA_SHIFT, y >> MAP_CHUNK_TO_AREA_SHIFT)]) {
                continue;
            }

            const CMapArea* const area = CMap::GetAreaForChunk(x, y);

            if (area ? IsMissing(area->asyncObject, lack) || (lack == Lack::NotMade && area->tile && !area->GetChunk(x, y)) : lack == Lack::NotMade) {
                return true;
            }
        }
    }

    return false;
}

/// The ground and the buildings in a box.
bool AreSolidsMissing(const CAaBox& box, Lack lack) {
    if (IsTerrainMissing(box, lack)) {
        return true;
    }

    for (CMapObjDef* def = CMap::mapObjDefHash.m_fulllist.Head(); def; def = CMap::mapObjDefHash.m_fulllist.Next(def)) {
        if (IsMissing(*def, box, lack)) {
            return true;
        }
    }

    return false;
}

/// The models in a reach. Those that are read leave the list once they are set in the world.
bool AreModelsMissing(const C3Vector& place, float reach, Lack lack) {
    for (CMapDoodadDef* def = CMap::doodadDefList.Head(); def; def = CMap::doodadDefList.Next(def)) {
        if (def->model && (def->position - place).SquaredMag() < reach * reach && IsMissing(def->model->m_shared->m_asyncObject, lack)) {
            return true;
        }
    }

    return false;
}

/// Whether a model may have a floor between two heights of a place.
bool MayBeFloor(CMapDoodadDef& def, const C3Vector& feet, float lowest, float highest, bool mayGuess) {
    CAaBox& known = def.model->m_shared->m_boundingBox;

    if (known.b.x >= known.t.x) {
        return mayGuess && (def.position - feet).SquaredMag() < FLOOR_REACH * FLOOR_REACH;
    }

    CAaBox box;
    CWorldMath::TransformAABox(def.mat, known, box);
    return feet.x >= box.b.x && feet.x <= box.t.x && feet.y >= box.b.y && feet.y <= box.t.y && highest >= box.b.z && lowest <= box.t.z;
}

/// Whether a place seen from above is in a triangle, and at which height.
std::optional<float> HeightOn(const CFacet& facet, const C3Vector& place) {
    const std::span corners(facet.vertices);
    bool isLeft = false;
    bool isRight = false;

    for (size_t i = 0; i < corners.size(); i++) {
        const C3Vector& from = corners[i];
        const C3Vector& to = corners[(i + 1) % corners.size()];
        const float side = (to.x - from.x) * (place.y - from.y) - (to.y - from.y) * (place.x - from.x);
        isLeft |= side > 0.0f;
        isRight |= side < 0.0f;
    }

    if ((isLeft && isRight) || facet.plane.n.z <= 0.0f) {
        return std::nullopt;
    }

    return -(facet.plane.n.x * place.x + facet.plane.n.y * place.y + facet.plane.d) / facet.plane.n.z;
}

/// Whether one lands on something between two heights of a place. It asks as the movement does: a ray misses a model that was not drawn yet.
bool HasFloorBetween(const C3Vector& feet, float lowest, float highest) {
    static World::FacetData s_facets;
    CAaBox box(C3Vector(feet.x, feet.y, lowest), C3Vector(feet.x, feet.y, highest));

    if (!World::GetFacets(&box, &s_facets, WORLD_QUERY_COLLISION_MASK | WORLD_QUERY_LIQUID, nullptr)) {
        return false;
    }

    return std::ranges::any_of(std::span(s_facets.facets.m_data, s_facets.facets.Count()), [&](const CFacet& facet) {
        const std::optional<float> height = HeightOn(facet, feet);
        return height && *height >= lowest && *height <= highest;
    });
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

/// Calls `take` with each picture of the models of a list that are near a place.
template <class List, class Take>
void ForEachModelPicture(List& models, const C3Vector& place, const Take& take) {
    for (CMapBaseObjLink* link = models.Head(); link; link = models.Next(link)) {
        const CMapDoodadDef* const def = static_cast<CMapDoodadDef*>(link->owner);

        if (def->model && (def->position - place).SquaredMag() < NEAR_REACH * NEAR_REACH) {
            std::ranges::for_each(def->model->m_shared->GetTextures(), take);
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

/// Calls `take` with each picture of what one sees around a place, null ones too, and with the turns of what it is on: those of models,
/// then those of buildings, then those of the ground.
template <class Take>
void ForEachPicture(const C3Vector& place, const Take& take) {
    const CAaBox box = BoxAround(place, NEAR_REACH);
    const auto takeModels = [&](auto& models) { ForEachModelPicture(models, place, [&](HTEXTURE picture) { take(picture, MODELS); }); };

    // Of a map that is one building.
    takeModels(CMap::doodadDefLinkList);

    for (CMapBaseObjLink* link = CMap::areaLinkList.Head(); link; link = CMap::areaLinkList.Next(link)) {
        for (CMapChunk* const chunk : static_cast<CMapArea*>(link->owner)->chunkTable) {
            if (chunk && box.Intersects(chunk->bbox)) {
                takeModels(chunk->doodadDefLinkList);
            }
        }
    }

    for (CMapObjDef* def = CMap::mapObjDefHash.m_fulllist.Head(); def; def = CMap::mapObjDefHash.m_fulllist.Next(def)) {
        if (!box.Intersects(def->bbox)) {
            continue;
        }

        for (CMapBaseObjLink* link = def->groupLinkList.Head(); link; link = def->groupLinkList.Next(link)) {
            CMapObjDefGroup* const group = static_cast<CMapObjDefGroup*>(link->owner);

            if (box.Intersects(group->aaBox)) {
                takeModels(group->doodadDefLinkList);
            }
        }
    }

    for (CMapObjDef* def = CMap::mapObjDefHash.m_fulllist.Head(); def; def = CMap::mapObjDefHash.m_fulllist.Next(def)) {
        ForEachBuildingPicture(*def, box, [&](HTEXTURE picture) { take(picture, BUILDINGS); });
    }

    for (CMapBaseObjLink* link = CMap::areaLinkList.Head(); link; link = CMap::areaLinkList.Next(link)) {
        ForEachGroundPicture(*static_cast<CMapArea*>(link->owner), box, [&](HTEXTURE picture) { take(picture, GROUND); });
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
            area->Rank(GROUND.At(distance));
        }
    }

    for (CMapObjDef* def = CMap::mapObjDefHash.m_fulllist.Head(); def; def = CMap::mapObjDefHash.m_fulllist.Next(def)) {
        if (!def->mapObj->isGroupLoaded) {
            Note(s_ranks, def->mapObj->asyncObject, BUILDINGS, NTempest::DistanceSquared(def->bbox, eye));
            continue;
        }

        ForEachComingGroup(*def, [&](const CMapObjDefGroup& group) {
            Note(s_ranks, def->mapObj->GetGroup(group.groupNum, 1)->asyncObject, BUILDINGS, NTempest::DistanceSquared(group.aaBox, eye));
        });
    }

    for (CMapDoodadDef* def = CMap::doodadDefList.Head(); def; def = CMap::doodadDefList.Next(def)) {
        if (def->model) {
            Note(s_ranks, def->model->m_shared->m_asyncObject, MODELS, (def->position - eye).SquaredMag());
        }
    }

    for (const auto& [object, priority] : s_ranks) {
        AsyncFileReadRank(object, priority);
    }

    s_ranks.clear();
    // Models first: a picture that is on the ground too then has the turn of the ground.
    ForEachPicture(eye, [](HTEXTURE picture, const Turns& turns) { TextureRank(picture, turns.nearby); });
}

bool GroundArrival::IsAllHere(const C3Vector& place) {
    if (AreSolidsMissing(BoxAround(place, NEAR_REACH), Lack::NotMade) || AreModelsMissing(place, NEAR_REACH, Lack::NotMade)) {
        return false;
    }

    bool areAllHere = true;
    ForEachPicture(place, [&](HTEXTURE picture, const Turns&) { areAllHere &= !picture || TextureIsLoaded(picture); });
    return areAllHere;
}

bool GroundArrival::IsGroundMissing(const C3Vector& place, Lack lack) {
    return AreSolidsMissing(BoxAround(place, STANDING_REACH), lack);
}

bool GroundArrival::IsFloorMissing(const C3Vector& feet, float rise, bool mayGuess, Lack lack) {
    const float highest = feet.z + ABOVE_FEET + rise;
    const float lowest = feet.z - BELOW_FEET - rise;

    if (HasFloorBetween(feet, lowest, highest)) {
        return false;
    }

    for (CMapDoodadDef* def = CMap::doodadDefList.Head(); def; def = CMap::doodadDefList.Next(def)) {
        if (def->model && IsMissing(def->model->m_shared->m_asyncObject, lack) && MayBeFloor(*def, feet, lowest, highest, mayGuess)) {
            return true;
        }
    }

    if (!mayGuess) {
        return false;
    }

    // A building that is no part of a tile says how large it is only once it is read.
    for (CMapObjDef* def = CMap::mapObjDefHash.m_fulllist.Head(); def; def = CMap::mapObjDefHash.m_fulllist.Next(def)) {
        if (!def->mapObj->isGroupLoaded && IsMissing(def->mapObj->asyncObject, lack) && NTempest::DistanceSquared(def->bbox, feet) < FLOOR_REACH * FLOOR_REACH) {
            return true;
        }
    }

    return false;
}

bool GroundArrival::HasFloor(const C3Vector& feet) {
    return HasFloorBetween(feet, feet.z - BELOW_FEET, feet.z + ABOVE_FEET);
}

bool GroundArrival::IsLandBelow(const C3Vector& place) {
    C3Vector hit;
    float distance = 1.0f;
    return World::Intersect(C3Vector(place.x, place.y, place.z + ABOVE_FEET), C3Vector(place.x, place.y, place.z - ANY_DEPTH), &hit, &distance, WORLD_QUERY_TERRAIN, nullptr) != 0;
}

bool GroundArrival::IsBuildingMissing(CMapObjDef& building, Lack lack) {
    if (IsMissing(building, building.bbox, lack)) {
        return true;
    }

    bool isMissing = false;

    if (lack == Lack::NotMade) {
        ForEachBuildingPicture(building, building.bbox, [&](HTEXTURE picture) { isMissing |= picture && !TextureIsLoaded(picture); });
    }

    return isMissing;
}

bool GroundArrival::IsModelMissing(const CM2Model& model, Lack lack) {
    return IsMissing(model.m_shared->m_asyncObject, lack);
}

void GroundArrival::WaitForMap(const char* mapPath, const char* mapName) {
    s_isMapMissing = false;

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

    // The first of them is the one with the tiles.
    s_isMapMissing = !std::ranges::all_of(arrivals, &StorageFiles::Arrival::HasEnded) && SFile::WhereIs((std::string(mapPath) + '\\' + mapName + ".wdt").c_str()) == Whereabouts::NotHere;
}

bool GroundArrival::IsMapMissing() {
    return s_isMapMissing;
}
