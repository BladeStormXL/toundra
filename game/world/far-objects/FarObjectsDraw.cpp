#include "game/world/far-objects/FarObjectsDraw.h"
#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>
#include "engine/base/Jobs.h"
#include "engine/graphics/device/BuildingRenderer.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/device/ModelRenderer.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/geometry/CAaBox.h"
#include "engine/math/geometry/CAaSphere.h"
#include "engine/math/geometry/CFrustum.h"
#include "engine/models/DetailLevels.h"
#include "engine/models/FarModels.h"
#include "engine/models/M2Cache.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "engine/models/M2Shared.h"
#include "engine/models/data/ModelData.h"
#include "engine/storm/storm.h"
#include "game/ui/framework/WorldFrame.h"
#include "game/world/World.h"
#include "game/world/buildings/BuildingData.h"
#include "game/world/buildings/BuildingDraw.h"
#include "game/world/buildings/CMapObj.h"
#include "game/world/buildings/MapObjDef.h"
#include "game/world/buildings/MapObjGroup.h"
#include "game/world/camera/Camera.h"
#include "game/world/doodads/MapDoodadDef.h"
#include "game/world/far-objects/FarBuildings.h"
#include "game/world/far-objects/FarObjectKeep.h"
#include "game/world/far-objects/FarObjectRule.h"
#include "game/world/map/CMap.h"
#include "game/world/map/Types.h"
#include "game/world/terrain/CoarseGroundChoice.h"
#include "game/world/terrain/CoarseGroundDraw.h"
#include "game/world/terrain/SeenFogs.h"
#include "game/world/terrain/ViewFogs.h"
#include "game/world/time/FrameTime.h"
#include "game/world/visibility/HorizonPart.h"
#include "game/world/visibility/RoundView.h"
#include "game/world/visibility/CWorldOcclusion.h"
#include "game/world/visibility/WorldView.h"

namespace {

/// The two parts of the view, as in FarObjectsDraw::Counts.
enum Side : uint32_t {
    NEARER,
    BEYOND,
    SIDES,
};

/// As the full tiles have it: what fades to less is not drawn.
constexpr float LEAST_SEEN = 0.01f;
/// Of the last colours a screen can show.
constexpr float LEAST_LEFT = 1.0f / 255.0f;
/// How much of its way the reach gives up in a second when the fogs come nearer.
constexpr float SHRINK = 0.1f;
/// The last part of the reach, over which objects go away where no fog hides its end.
constexpr float EDGE = 0.05f;
/// The reach goes on in such steps, for who keeps the tiles.
constexpr float REACH_STEP = 128.0f;
/// How many files of models may be on their way at once.
constexpr uint32_t MOST_MODELS_WAITING = 8;
/// How long a file is kept that nothing is drawn of, in milliseconds, and while video memory is short.
constexpr uint32_t KEEP = 10000;
constexpr uint32_t KEEP_SHORT = 1000;
/// Each time the memory is looked at: what the reach keeps while it is short, and by how much it comes back.
constexpr float SHORT_SHARE = 0.85f;
constexpr float BACK_SHARE = 1.05f;
/// The box of a model may be a little smaller than the ball the full tiles measure it by.
constexpr float BALL_OVER_BOX = 1.25f;
/// The most levels of a file, the whole model included.
constexpr uint32_t MOST_LEVELS = 8;
/// Of the smallest class of the full tiles that goes on here: a model of FarObjects is not of a smaller one.
constexpr uint32_t FIRST_CLASS = 3;
/// Objects looked at in one go.
constexpr uint32_t GRAIN = 256;

/** An object the frusta see. */
struct Seen {
    const FarObject* object = nullptr;
    /// From the eye to its middle.
    float distance = 0.0f;
    bool isBuilding = false;
    std::array<bool, SIDES> sides = {};
};

/** A part of the list of a tile. */
struct Block {
    const FarObjectTiles::List* list = nullptr;
    uint32_t first = 0;
    uint32_t count = 0;
    bool isBuilding = false;
};

struct ModelFile {
    /// Null for one the client does not have.
    CM2Shared* file = nullptr;
    uint32_t askedAt = 0;
    /// The level that was drawn last, for as long as another one is on its way.
    CM2Shared* shown = nullptr;
    /// By level: the frame it was looked at, and what was found.
    std::array<int32_t, MOST_LEVELS> lookedAt = {};
    std::array<bool, MOST_LEVELS> isReady = {};
};

bool IsLoading(const ModelFile& known) {
    return known.file && known.file->GetLoadState() == ModelLoadState::Loading;
}

struct SeenModel {
    const FarObject* object = nullptr;
    CM2Shared* file = nullptr;
    float share = 1.0f;
};

struct SeenBuilding {
    const FarObject* object = nullptr;
    float share = 1.0f;
};

/** A file that is seen and not there, and how large its largest object is on the screen. */
struct Missing {
    float size = 0.0f;
    bool isBuilding = false;
};

/** Which objects one view asks about, for all of its objects. */
struct Question {
    CFrustum* frusta[SIDES] = {};
    C3Vector eye;
    /// Along which a place is `end` or farther where the main projection ends.
    C3Vector forward;
    float end = 0.0f;
    float reach = 0.0f;
    float linesPerYard = 0.0f;
    const DetailLevels::Values* details = nullptr;
};

bool s_isEnabled = true;
bool s_isDrawn = false;
float s_reach = 0.0f;
float s_fogReach = 0.0f;
float s_memoryReach = FLT_MAX;
uint32_t s_memoryLooks = 0;
std::vector<std::vector<Seen>> s_seen;
std::vector<SeenModel> s_models[SIDES];
std::vector<SeenBuilding> s_buildings[SIDES];
std::vector<const CMapObjDef*> s_stoodFor;
std::unordered_map<uint32_t, ModelFile> s_modelFiles;
std::unordered_map<uint32_t, Missing> s_missing;
FarBuildings s_buildingFiles;
FarObjectsDraw::Counts s_counts;

/// Some tile of the map says what is seen from far. Until the map is closed.
std::optional<bool> s_mapHasFiles;

bool MapHasFiles() {
    if (!s_mapHasFiles) {
        s_mapHasFiles = CMap::s_map.filesByNumber && std::ranges::any_of(CMap::s_map.tileFiles, [](const TerrainMap::TileFiles& files) { return files.farObjects != 0; });
    }

    return *s_mapHasFiles;
}

/// As what hides the ground that is far.
bool IsHidden(const CAaBox& box) {
    CAaSphere sphere;
    sphere.c = (box.b + box.t) * 0.5f;
    sphere.r = std::sqrt((box.t - sphere.c).SquaredMag());
    CAaBox asked = box;
    return CWorldOcclusion::QueryVolumes(&sphere) || CWorldOcclusion::QueryBuffer(&asked, CWorldOcclusion::QUERY_FLAG_UNKNOWN_20 | CWorldOcclusion::QUERY_FLAG_TEST_NEAR);
}

float ShareOf(const Question& question, float size, float distance) {
    return CWorld::enables & Enables::Enable_ObjectFade ? DetailLevels::ShareSeen(*question.details, size, distance, question.linesPerYard) : 1.0f;
}

/// Any thread: it reads what the frame has made before.
void Look(const Question& question, const Block& block, std::vector<Seen>& seen) {
    const auto across = [&](const CAaBox& box) {
        const C3Vector half = (box.t - box.b) * 0.5f;
        return std::fabs(half.x * question.forward.x) + std::fabs(half.y * question.forward.y) + std::fabs(half.z * question.forward.z);
    };

    for (uint32_t i = block.first; i < block.first + block.count; i++) {
        const FarObject& object = block.list->objects[i];
        const C3Vector way = object.centre - question.eye;
        const float distance = std::sqrt(way.SquaredMag());
        const float size = object.Size();

        if (distance - size * 0.5f > question.reach || !block.list->Has(i) || ShareOf(question, size * BALL_OVER_BOX, distance) <= LEAST_SEEN) {
            continue;
        }

        const CAaBox box = object.Box();
        const float middle = way.x * question.forward.x + way.y * question.forward.y + way.z * question.forward.z;
        const float reach = across(box);
        // Whether the full tiles have it is for the main thread to say.
        const FarObjectSides sides = FarObjectSides::Of(middle - reach, middle + reach, question.end, false);
        Seen found = { &object, distance, block.isBuilding };
        found.sides[NEARER] = sides.main && question.frusta[NEARER]->Cull(box) != WorldCull_outside;
        found.sides[BEYOND] = sides.horizon && question.frusta[BEYOND]->Cull(box) != WorldCull_outside;

        if ((found.sides[NEARER] || found.sides[BEYOND]) && !IsHidden(box)) {
            seen.push_back(found);
        }
    }
}

/// How many of a list, which is sorted by falling size, are large enough at the nearest place of their tile.
uint32_t LargeEnough(const Question& question, std::span<const FarObject> objects, float nearest) {
    const auto end = std::ranges::partition_point(objects, [&](const FarObject& object) { return ShareOf(question, object.Size() * BALL_OVER_BOX, nearest) > LEAST_SEEN; });
    return static_cast<uint32_t>(end - objects.begin());
}

/// Fills s_seen, a list for each block.
size_t LookAtTiles(const Question& question) {
    static std::vector<Block> s_blocks;
    s_blocks.clear();
    const bool hasModels = CWorld::enables & Enables::Enable_Doodads;
    const bool hasBuildings = CWorld::enables & Enables::Enable_MapObjs;

    for (const FarObjectTiles::Tile& tile : FarObjectKeep::Tiles()) {
        // An object reaches over the edge of the tile that lists it.
        const float nearest = std::max(CoarseGroundChoice::DistanceToTile(tile.number, question.eye) - CoarseGround::TILE * 0.5f, 0.0f);

        if (nearest > question.reach) {
            continue;
        }

        const auto cut = [&](const FarObjectTiles::List& list, bool isBuilding) {
            const uint32_t count = LargeEnough(question, list.objects, nearest);

            for (uint32_t first = 0; first < count; first += GRAIN) {
                s_blocks.push_back({ &list, first, std::min(GRAIN, count - first), isBuilding });
            }
        };

        if (hasModels) {
            cut(tile.models, false);
        }

        if (hasBuildings) {
            cut(tile.buildings, true);
        }
    }

    if (s_seen.size() < s_blocks.size()) {
        s_seen.resize(s_blocks.size());
    }

    Jobs::For(static_cast<uint32_t>(s_blocks.size()), 1, [&](uint32_t begin, uint32_t end) {
        for (uint32_t i = begin; i < end; i++) {
            s_seen[i].clear();
            Look(question, s_blocks[i], s_seen[i]);
        }
    });

    return s_blocks.size();
}

/// Whether the full tiles draw a model in the main projection, or would were it not for the frustum: CWorldScene::AddDoodadDefModelToModelScene.
bool IsNearDrawn(const FarObject& object) {
    CMapDoodadDef* const doodad = CMap::FindDoodadDef(object.uniqueId);

    if (!doodad || !doodad->model || !(doodad->flags & MAPOBJ_FLAG_PREPARED)) {
        return false;
    }

    // One that is disabled is not to be seen, and one of a smaller class goes away for good.
    if (doodad->flags & MAPOBJ_FLAG_DISABLED || doodad->fadeLevel < FIRST_CLASS) {
        return true;
    }

    const bool isWithin = (doodad->sphere.c - CWorldScene::s_activeWorldView).SquaredMag() <= CWorldView::s_fadeDistSqr[doodad->fadeLevel];
    return isWithin && !RoundView::IsPast(doodad->sphere.c, doodad->sphere.r) && doodad->model->IsDrawable(0, 0);
}

/// The same for a building. @param[out] def  that of the full tiles, null when they have none
bool IsNearDrawn(const FarObject& object, const CMapObjDef*& def) {
    CMapObjDef* const found = CMap::mapObjDefHash.Ptr(object.uniqueId, CMap::s_mapObjDefHashKey);
    def = found;

    if (!found || !(found->flags & MAPOBJ_FLAG_PREPARED) || !found->mapObj->isGroupLoaded || RoundView::IsPast(found->bbox)) {
        return false;
    }

    CMapObj& building = *found->mapObj;

    for (uint32_t i = 0; i < building.root->groups.size(); i++) {
        if (building.root->groups[i].flags & BuildingGroup::F_EXTERIOR && (!building.IsGroupLoaded(static_cast<int32_t>(i)) || !building.HasPartTextures(*building.groups[i]))) {
            return false;
        }
    }

    return true;
}

void Miss(const Seen& seen, float size) {
    Missing& missing = s_missing[seen.object->file];
    missing.size = std::max(missing.size, size / std::max(seen.distance, 1.0f));
    missing.isBuilding = seen.isBuilding;
    s_counts.missing++;
}

/// The level of a file that is drawn at a distance. Null while there is none.
CM2Shared* LevelOf(const Question& question, ModelFile& known, float size, float distance) {
    CM2Shared& file = *known.file;

    if (!file.m_draws) {
        file.MakeDraws();
    }

    const ModelExtras* const extras = file.Model().extras;
    const float density = extras && extras->level ? extras->level->density : 0.0f;
    const uint32_t level = DetailLevels::ModelLevel(*question.details, { .eye = question.eye }, DetailLevels::Kind::Doodad, density, std::max(distance - size * 0.5f, 0.0f), file.LevelCount(), 0);
    CM2Shared* const wanted = file.AskLevel(level);
    const int32_t frame = g_theGxDevicePtr->m_frameCount;

    for (CM2Shared* const candidate : { wanted, known.shown }) {
        if (!candidate) {
            continue;
        }

        const uint32_t place = std::min(candidate->m_level, MOST_LEVELS - 1);

        if (known.lookedAt[place] != frame) {
            known.lookedAt[place] = frame;
            known.isReady[place] = FarModels::IsReady(*candidate);
        }

        if (known.isReady[place]) {
            known.shown = candidate;
            return candidate;
        }
    }

    return nullptr;
}

/// How much is left of an object near the end of the reach, past the full tiles.
float ShareAtEdge(const Question& question, float distance) {
    const float start = std::max(question.reach * (1.0f - EDGE), World::farClip);
    return distance <= start ? 1.0f : distance >= question.reach ? 0.0f : (question.reach - distance) / (question.reach - start);
}

void KeepModel(const Question& question, const Seen& seen) {
    const FarObject& object = *seen.object;
    std::array<bool, SIDES> sides = seen.sides;
    const float roughSize = object.Size();
    sides[NEARER] = sides[NEARER] && !IsNearDrawn(object);

    if (!sides[NEARER] && !sides[BEYOND]) {
        return;
    }

    const auto found = s_modelFiles.find(object.file);

    if (found == s_modelFiles.end()) {
        Miss(seen, roughSize);
        return;
    }

    ModelFile& known = found->second;
    known.askedAt = FrameTime::s_curTimeMs;

    // One that was refused is there, and has nothing to draw.
    if (!known.file || known.file->GetLoadState() != ModelLoadState::Ready) {
        s_counts.missing += IsLoading(known);
        return;
    }

    const float size = 2.0f * known.file->Model().radius * object.Scale();
    const float share = std::min(ShareOf(question, size, seen.distance), ShareAtEdge(question, seen.distance));

    if (share <= LEAST_SEEN) {
        return;
    }

    CM2Shared* const level = LevelOf(question, known, size, seen.distance);

    if (!level) {
        s_counts.missing++;
        return;
    }

    for (uint32_t side = 0; side < SIDES; side++) {
        if (sides[side]) {
            s_models[side].push_back({ &object, level, share });
        }
    }
}

void KeepBuilding(const Question& question, const Seen& seen) {
    const FarObject& object = *seen.object;
    std::array<bool, SIDES> sides = seen.sides;
    const CMapObjDef* def = nullptr;
    sides[NEARER] = sides[NEARER] && !IsNearDrawn(object, def);

    if (!sides[NEARER] && !sides[BEYOND]) {
        return;
    }

    if (!s_buildingFiles.Knows(object.file)) {
        Miss(seen, object.Size());
        return;
    }

    const FarBuildings::Parts* const parts = s_buildingFiles.Find(object.file, FrameTime::s_curTimeMs);

    if (!parts || parts->empty()) {
        s_counts.missing += !parts;
        return;
    }

    // The full tiles show a building however small it is: here it goes away little by little from their end on.
    const float gone = (seen.distance - World::farClip) / (World::farClip * EDGE);
    const float share = std::min(std::max(ShareOf(question, object.Size(), seen.distance), std::clamp(1.0f - gone, 0.0f, 1.0f)), ShareAtEdge(question, seen.distance));

    if (share <= LEAST_SEEN) {
        return;
    }

    if (sides[NEARER] && def) {
        s_stoodFor.push_back(def);
    }

    for (uint32_t side = 0; side < SIDES; side++) {
        if (sides[side]) {
            s_buildings[side].push_back({ &object, share });
        }
    }
}

/// The files that lack most on the screen first, a few at a time.
void AskForMissing() {
    static std::vector<std::pair<uint32_t, Missing>> s_order;
    s_order.assign(s_missing.begin(), s_missing.end());
    std::ranges::sort(s_order, [](const auto& a, const auto& b) { return a.second.size > b.second.size; });
    const uint32_t now = FrameTime::s_curTimeMs;
    uint32_t waiting = static_cast<uint32_t>(std::ranges::count_if(s_modelFiles, [](const auto& entry) { return IsLoading(entry.second); }));

    for (const auto& [number, missing] : s_order) {
        if (missing.isBuilding) {
            s_buildingFiles.Ask(number, now);
        } else if (waiting < MOST_MODELS_WAITING) {
            ModelFile& added = s_modelFiles[number];
            added.file = CMap::ModelIsThere(number) ? World::s_m2Scene->m_cache->CreateShared(FileKey(number), 0) : nullptr;
            added.askedAt = now;
            added.lookedAt.fill(-1);
            waiting += IsLoading(added);
        }
    }

    s_counts.waiting = waiting + s_buildingFiles.Waiting();
    s_counts.files = static_cast<uint32_t>(s_modelFiles.size()) + s_buildingFiles.Count() - s_counts.waiting;
}

void Release(const ModelFile& known) {
    if (known.file) {
        known.file->Release();
    }
}

void DropFiles(uint32_t now, uint32_t keep) {
    std::erase_if(s_modelFiles, [&](const auto& entry) {
        if (now - entry.second.askedAt <= keep) {
            return false;
        }

        Release(entry.second);
        return true;
    });
}

void Forget() {
    for (uint32_t side = 0; side < SIDES; side++) {
        s_models[side].clear();
        s_buildings[side].clear();
    }

    s_stoodFor.clear();
    s_missing.clear();
}

/// Relative to the eye.
C44Matrix PlacementOf(const FarObject& object) {
    C44Matrix place = object.Placement();
    place.d0 -= CWorldScene::s_activeWorldView.x;
    place.d1 -= CWorldScene::s_activeWorldView.y;
    place.d2 -= CWorldScene::s_activeWorldView.z;
    return place;
}

/// Draws one side of the view, in the projection and the viewport that are set.
void Draw(Side side) {
    static BuildingDraw::FarPicture s_picture;
    static std::vector<C44Matrix> s_toView;
    static std::vector<FarModels::Copy> s_copies;
    const std::span<const SeenModel> models = s_models[side];
    const std::span<const SeenBuilding> buildings = s_buildings[side];
    s_counts.models[side] = s_counts.buildings[side] = 0;
    s_counts.triangles[side] = 0;

    if (models.empty() && buildings.empty()) {
        return;
    }

    C44Matrix toView;
    GxXformView(toView);
    s_picture.Open(toView, side == BEYOND ? &g_theGxDevicePtr->m_projNative : nullptr);

    for (const SeenBuilding& seen : buildings) {
        const uint32_t place = s_picture.AddPlace(PlacementOf(*seen.object));

        for (const std::unique_ptr<CMapObjGroup>& part : *s_buildingFiles.Find(seen.object->file, FrameTime::s_curTimeMs)) {
            if (part->VertexCount()) {
                s_picture.Add(*part, seen.object, place, seen.share);
            }
        }
    }

    g_theGxDevicePtr->RsPush();
    s_counts.triangles[side] = s_picture.Draw();
    s_counts.buildings[side] = static_cast<uint32_t>(buildings.size());
    s_toView.resize(models.size());
    s_copies.resize(models.size());

    Jobs::For(static_cast<uint32_t>(models.size()), GRAIN, [&](uint32_t begin, uint32_t end) {
        for (uint32_t i = begin; i < end; i++) {
            s_toView[i] = PlacementOf(*models[i].object) * toView;
            s_copies[i] = { models[i].file, &s_toView[i], models[i].share };
        }
    });

    const FarModels::Counts drawn = FarModels::Draw(s_picture.Frame(), s_copies);
    g_theGxDevicePtr->RsPop();
    s_counts.models[side] = drawn.copies;
    s_counts.triangles[side] += drawn.triangles;
    s_counts.draws += drawn.draws;
}

/// The farthest place at a height of which the fogs leave something.
float FarthestSeen(const SeenFogs& fogs, float eyeHeight, float height, float farthest) {
    const float rise = height - eyeHeight;
    const auto isSeen = [&](float distance) {
        const float flat = std::sqrt(std::max(distance * distance - rise * rise, 0.0f));
        return fogs.At({ flat, 0.0f, rise }, height).left >= LEAST_LEFT;
    };

    if (isSeen(farthest)) {
        return farthest;
    }

    float seen = 0.0f;
    float hidden = farthest;

    while (hidden - seen > 8.0f) {
        const float middle = (seen + hidden) * 0.5f;
        (isSeen(middle) ? seen : hidden) = middle;
    }

    return hidden;
}

void FollowFogs() {
    const GroundFogList list = MakeViewFogs();
    float reach = World::viewDistance;

    if (std::ranges::all_of(list.View(), &ModernPrograms::GroundFog::older)) {
        // That is a line up to the end of the full tiles.
        reach = World::farClip;
    } else {
        const SeenFogs fogs(list, {});
        const float eye = CWorldScene::s_activeWorldView.z;
        float highest = eye;

        for (const FarObjectTiles::Tile& tile : FarObjectKeep::Tiles()) {
            highest = std::max(highest, tile.highest);
        }

        reach = std::max(FarthestSeen(fogs, eye, eye, reach), FarthestSeen(fogs, eye, highest, reach));
    }

    const float slowly = s_fogReach * std::max(1.0f - SHRINK * FrameTime::s_tickTimeSec, 0.0f);
    s_fogReach = std::max(reach, slowly);
}

/// What is farthest goes first when the memory of the card is short.
void FollowMemory() {
    const GxVideoMemory& memory = g_theGxDevicePtr->m_videoMemory;

    // Without the focus the budget says nothing of what this client may have.
    if (memory.looks == s_memoryLooks || !memory.hasFocus) {
        return;
    }

    s_memoryLooks = memory.looks;

    if (memory.isShort) {
        s_memoryReach = std::max(std::min(s_memoryReach, s_reach) * SHORT_SHARE, World::farClip);
    } else if (s_memoryReach < World::viewDistance) {
        s_memoryReach *= BACK_SHARE;
    }
}

} // namespace

void FarObjectsDraw::Update(const C3Vector& eye) {
    ModelRenderer* const models = g_theGxDevicePtr->Models();
    BuildingRenderer* const buildings = g_theGxDevicePtr->Buildings();
    const bool isDrawn = s_isEnabled && CoarseGroundDraw::IsDrawn() && World::viewDistance > World::farClip && CMap::DrawsNewer() && World::s_m2Scene && MapHasFiles() && models && models->HasPrograms() && buildings
        && buildings->HasPrograms();

    if (!isDrawn) {
        if (s_isDrawn) {
            Unload();
        }

        return;
    }

    s_isDrawn = true;
    FollowMemory();
    s_reach = std::clamp(std::min(s_fogReach, s_memoryReach), World::farClip, World::viewDistance);
    s_counts.reach = s_reach;
    // What is asked for ahead comes with the steps.
    FarObjectKeep::Update(eye, std::ceil(s_reach / REACH_STEP) * REACH_STEP);
    const uint32_t keep = g_theGxDevicePtr->m_videoMemory.isShort ? KEEP_SHORT : KEEP;
    s_buildingFiles.Update(FrameTime::s_curTimeMs, keep);
    DropFiles(FrameTime::s_curTimeMs, keep);
}

void FarObjectsDraw::Unload() {
    Forget();

    for (const auto& entry : s_modelFiles) {
        Release(entry.second);
    }

    s_modelFiles.clear();
    s_buildingFiles.Clear();
    FarObjectKeep::Unload();
    s_mapHasFiles.reset();
    s_isDrawn = false;
    s_fogReach = 0.0f;
    s_memoryReach = FLT_MAX;
    s_counts = {};
}

bool FarObjectsDraw::IsDrawn() {
    return s_isDrawn;
}

bool FarObjectsDraw::GoesOnFor(const CMapDoodadDef& doodad) {
    return s_isDrawn && doodad.fadeLevel >= FIRST_CLASS && !(doodad.flags & MAPOBJ_FLAG_IN_MAPOBJ) && FarObjectKeep::HasModel(doodad.m_hashval);
}

bool FarObjectsDraw::StandsFor(const CMapObjDef& building) {
    return !s_stoodFor.empty() && std::ranges::find(s_stoodFor, &building) != s_stoodFor.end();
}

void FarObjectsDraw::StartView() {
    if (s_isDrawn) {
        Forget();
    }
}

void FarObjectsDraw::Cull(CFrustum& nearer, CFrustum& beyond, const DetailLevels::Values& details, float linesPerYard) {
    JOBS_ASSERT_SERIAL();

    if (!s_isDrawn) {
        return;
    }

    C44Matrix toView;
    GxXformView(toView);
    Question question;
    question.frusta[NEARER] = &nearer;
    question.frusta[BEYOND] = &beyond;
    question.eye = CWorldScene::s_activeWorldView;
    question.forward = { toView.a2, toView.b2, toView.c2 };
    question.end = CGWorldFrame::GetActiveCamera()->m_clipRange.h;
    question.reach = s_reach;
    question.linesPerYard = linesPerYard;
    question.details = &details;
    s_counts.missing = 0;
    s_counts.draws = 0;
    const size_t blocks = LookAtTiles(question);

    for (size_t i = 0; i < blocks; i++) {
        for (const Seen& seen : s_seen[i]) {
            seen.isBuilding ? KeepBuilding(question, seen) : KeepModel(question, seen);
        }
    }

    AskForMissing();
}

void FarObjectsDraw::DrawNearer() {
    if (s_isDrawn) {
        Draw(NEARER);
    }
}

void FarObjectsDraw::DrawBeyond() {
    if (!s_isDrawn) {
        return;
    }

    {
        const HorizonPart part;
        Draw(BEYOND);
    }

    FollowFogs();
}

const FarObjectsDraw::Counts& FarObjectsDraw::LastView() {
    return s_counts;
}

void FarObjectsDraw::SetEnabled(bool enabled) {
    s_isEnabled = enabled;
}
