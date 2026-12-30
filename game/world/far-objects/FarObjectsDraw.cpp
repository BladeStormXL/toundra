#include "game/world/far-objects/FarObjectsDraw.h"
#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <functional>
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
#include "game/world/far-objects/FarObjectReach.h"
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

/// Of the last colours a screen can show.
constexpr float LEAST_LEFT = 1.0f / 255.0f;
/// How much of its way the reach gives up in a second when the fogs come nearer.
constexpr float SHRINK = 0.1f;
/// The reach goes on in such steps, for who keeps the tiles.
constexpr float REACH_STEP = 128.0f;
/// How many files of models may be on their way at once.
constexpr uint32_t MOST_MODELS_WAITING = 8;
/// How many levels of models may be asked for in a frame that no object in view waits for.
constexpr uint32_t MOST_LEVELS_ASKED = 8;
/// How long a file is kept that nothing is drawn of, in milliseconds of s_clock, and while video memory is short.
constexpr uint32_t KEEP = 10000;
constexpr uint32_t KEEP_SHORT = 1000;
/// How often all that is within the reach is gone through, in milliseconds of s_clock: with MOST_TICK less than KEEP_SHORT.
constexpr uint32_t SURVEY = 500;
/// How much a frame adds to s_clock at most, in milliseconds.
constexpr uint32_t MOST_TICK = 250;
static_assert(SURVEY + MOST_TICK < KEEP_SHORT);
/// Of the distance at which an object of the full tiles is given up: from there on the far one is made ready behind it.
constexpr float AHEAD = 0.8f;
/// The box of a model may be a little smaller than the ball the full tiles measure it by.
constexpr float BALL_OVER_BOX = 1.25f;
/// The most levels of a file that are told apart, the whole model included.
constexpr uint32_t MOST_LEVELS = 16;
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

/** A file with an object within the reach, on whichever side of the camera. */
struct Wish {
    uint32_t file = 0;
    /// Of its largest object on the screen.
    float size = 0.0f;
    bool isBuilding = false;
    /// One of them is past AHEAD, or will be soon.
    bool isAhead = false;
    /// Of those of them that are models: how far the nearest and the farthest are, for DetailLevels::ModelLevel.
    float nearest = FLT_MAX;
    float farthest = 0.0f;
};

/** What was found in a Block. */
struct Found {
    std::vector<Seen> seen;
    /// Once in each SURVEY.
    std::vector<Wish> wishes;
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
    /// Of the last survey that found it ahead, as in Wish.
    uint32_t surveyedAt = 0;
    float nearest = FLT_MAX;
    float farthest = 0.0f;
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
    FarBuildings::Ready* file = nullptr;
    /// FarModels::StepOf.
    uint32_t step = 0;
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
    /// All files within the reach are asked about too.
    bool isSurvey = false;
    /// Where AHEAD begins for the smallest models and for the buildings.
    float modelsAhead = 0.0f;
    float buildingsAhead = 0.0f;
};

bool s_isEnabled = true;
bool s_isDrawn = false;
float s_reach = 0.0f;
float s_fogReach = 0.0f;
FarObjectReach s_memoryReach;
uint32_t s_memoryLooks = 0;
std::vector<Found> s_found;
std::vector<SeenModel> s_models[SIDES];
std::vector<SeenBuilding> s_buildings[SIDES];
std::vector<const CMapObjDef*> s_stoodFor;
std::unordered_map<uint32_t, ModelFile> s_modelFiles;
std::unordered_map<uint32_t, Missing> s_missing;
/// Of the last survey: what is not there, the largest first, and the first of them that was not asked for.
std::vector<Wish> s_wishes;
size_t s_nextWish = 0;
/// The files of models that are there, whose levels are made ready before the next survey, and the first that was not looked at.
std::vector<uint32_t> s_levelFiles;
size_t s_nextLevelFile = 0;
/// In milliseconds, for what is kept and dropped. A long frame, in which nothing could be asked for, counts as a short one.
uint32_t s_clock = SURVEY;
uint32_t s_tick = 0;
uint32_t s_updatedAt = 0;
uint32_t s_surveyedAt = 0;
/// Of the last view: Cull.
Question s_question;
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

/// Measured flat, as RoundView does.
float NearestTo(const C3Vector& eye, const CAaBox& box) {
    return std::hypot(std::max({ box.b.x - eye.x, eye.x - box.t.x, 0.0f }), std::max({ box.b.y - eye.y, eye.y - box.t.y, 0.0f }));
}

/// FarBuildingShare for a view.
float BuildingShareOf(const Question& question, float size, float distance) {
    return FarBuildingShare(ShareOf(question, size, distance), distance, World::farClip, question.reach);
}

/// Any thread: it reads what the frame has made before.
void Look(const Question& question, const Block& block, Found& found) {
    const auto across = [&](const CAaBox& box) {
        const C3Vector half = (box.t - box.b) * 0.5f;
        return std::fabs(half.x * question.forward.x) + std::fabs(half.y * question.forward.y) + std::fabs(half.z * question.forward.z);
    };

    for (uint32_t i = block.first; i < block.first + block.count; i++) {
        const FarObject& object = block.list->objects[i];
        const C3Vector way = object.centre - question.eye;
        const float distance = std::sqrt(way.SquaredMag());
        const float size = object.Size();

        if (distance - size * 0.5f > question.reach || !block.list->Has(i)) {
            continue;
        }

        if ((block.isBuilding ? BuildingShareOf(question, size, distance) : ShareOf(question, size * BALL_OVER_BOX, distance)) <= LEAST_SEEN) {
            continue;
        }

        const CAaBox box = object.Box();

        if (question.isSurvey) {
            const bool isAhead = block.isBuilding ? NearestTo(question.eye, box) >= question.buildingsAhead : distance >= question.modelsAhead;
            Wish wish = { object.file, size / std::max(distance, 1.0f), block.isBuilding, isAhead };

            if (isAhead) {
                wish.nearest = distance - size * BALL_OVER_BOX * 0.5f;
                wish.farthest = distance - size * 0.5f;
            }

            found.wishes.push_back(wish);
        }

        const float middle = way.x * question.forward.x + way.y * question.forward.y + way.z * question.forward.z;
        const float reach = across(box);
        // Whether the full tiles have it is for the main thread to say.
        const FarObjectSides sides = FarObjectSides::Of(middle - reach, middle + reach, question.end, false);
        Seen seen = { &object, distance, block.isBuilding };
        seen.sides[NEARER] = sides.main && question.frusta[NEARER]->Cull(box) != WorldCull_outside;
        seen.sides[BEYOND] = sides.horizon && question.frusta[BEYOND]->Cull(box) != WorldCull_outside;

        if ((seen.sides[NEARER] || seen.sides[BEYOND]) && !IsHidden(box)) {
            found.seen.push_back(seen);
        }
    }

    // Each file once: a wood has hundreds of the same tree.
    std::ranges::sort(found.wishes, {}, &Wish::file);
    size_t count = 0;

    for (const Wish& wish : found.wishes) {
        if (count && found.wishes[count - 1].file == wish.file) {
            found.wishes[count - 1].size = std::max(found.wishes[count - 1].size, wish.size);
            found.wishes[count - 1].isAhead |= wish.isAhead;
            found.wishes[count - 1].nearest = std::min(found.wishes[count - 1].nearest, wish.nearest);
            found.wishes[count - 1].farthest = std::max(found.wishes[count - 1].farthest, wish.farthest);
        } else {
            found.wishes[count++] = wish;
        }
    }

    found.wishes.resize(count);
}

/// How many of a list, which is sorted by falling size, are large enough at the nearest place of their tile.
uint32_t LargeEnough(const Question& question, std::span<const FarObject> objects, float nearest) {
    const auto end = std::ranges::partition_point(objects, [&](const FarObject& object) { return ShareOf(question, object.Size() * BALL_OVER_BOX, nearest) > LEAST_SEEN; });
    return static_cast<uint32_t>(end - objects.begin());
}

/// Fills s_found, one for each block.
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
            // Just past the full tiles a building goes away with the distance, however small it is.
            const uint32_t count = isBuilding && nearest < World::farClip * (1.0f + FAR_EDGE) ? static_cast<uint32_t>(list.objects.size()) : LargeEnough(question, list.objects, nearest);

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

    if (s_found.size() < s_blocks.size()) {
        s_found.resize(s_blocks.size());
    }

    Jobs::For(static_cast<uint32_t>(s_blocks.size()), 1, [&](uint32_t begin, uint32_t end) {
        for (uint32_t i = begin; i < end; i++) {
            s_found[i].seen.clear();
            s_found[i].wishes.clear();
            Look(question, s_blocks[i], s_found[i]);
        }
    });

    return s_blocks.size();
}

/**
 * Whether the full tiles draw a model in the main projection, or would were it not for the frustum: CWorldScene::AddDoodadDefModelToModelScene.
 *
 * @param[out] isAhead  they do, and will soon give it up
 */
bool IsNearDrawn(const FarObject& object, bool& isAhead) {
    isAhead = false;
    CMapDoodadDef* const doodad = CMap::FindDoodadDef(object.uniqueId);

    if (!doodad || !doodad->model || !(doodad->flags & MAPOBJ_FLAG_PREPARED)) {
        return false;
    }

    // One that is disabled is not to be seen, and one of a smaller class goes away for good.
    if (doodad->flags & MAPOBJ_FLAG_DISABLED || doodad->fadeLevel < FIRST_CLASS) {
        return true;
    }

    const float distance = (doodad->sphere.c - CWorldScene::s_activeWorldView).SquaredMag();
    const float end = std::min(CWorldView::s_fadeDistSqr[doodad->fadeLevel], World::farClip * World::farClip);
    isAhead = distance > end * AHEAD * AHEAD;
    return distance <= CWorldView::s_fadeDistSqr[doodad->fadeLevel] && !RoundView::IsPast(doodad->sphere.c, doodad->sphere.r) && doodad->model->IsDrawable(0, 0);
}

/// The same for a building. @param[out] def  that of the full tiles, null when they have none
bool IsNearDrawn(const FarObject& object, const CMapObjDef*& def) {
    CMapObjDef* const found = CMap::mapObjDefHash.Ptr(object.uniqueId, CMap::s_mapObjDefHashKey);
    def = found;

    if (!found || !(found->flags & MAPOBJ_FLAG_PREPARED) || !found->mapObj->isGroupLoaded || RoundView::IsPast(found->bbox)) {
        return false;
    }

    // Else its whole outside would go to the far one and back each time another group of it comes near.
    if (found->isOutsideShown) {
        return true;
    }

    CMapObj& building = *found->mapObj;
    bool isAny = false;

    for (uint32_t i = 0; i < building.root->groups.size(); i++) {
        // One that is past what the full tiles read is never there, however near the rest is.
        const bool isAsked = building.root->groups[i].flags & BuildingGroup::F_EXTERIOR && i < found->defGroups.Count() && CWorld::s_objectAreaOfInterest.Intersects(found->defGroups[i]->aaBox);

        isAny |= isAsked;

        if (isAsked && (!building.IsGroupLoaded(static_cast<int32_t>(i)) || !building.HasPartTextures(*building.groups[i]))) {
            return false;
        }
    }

    found->isOutsideShown = isAny;
    return true;
}

void Miss(const Seen& seen, float size) {
    Missing& missing = s_missing[seen.object->file];
    missing.size = std::max(missing.size, size / std::max(seen.distance, 1.0f));
    missing.isBuilding = seen.isBuilding;
    s_counts.missing++;
}

/// The number of the level a file is drawn at. @param distance  to the near side of the object
uint32_t LevelNumber(const Question& question, CM2Shared& file, float distance) {
    if (!file.m_draws) {
        file.MakeDraws();
    }

    const ModelExtras* const extras = file.Model().extras;
    const float density = extras && extras->level ? extras->level->density : 0.0f;
    return DetailLevels::ModelLevel(*question.details, { .eye = question.eye }, DetailLevels::Kind::Doodad, density, std::max(distance, 0.0f), file.LevelCount(), 0);
}

/// FarModels::IsReady, once a frame.
bool IsLevelReady(ModelFile& known, CM2Shared& level) {
    const uint32_t place = std::min(level.m_level, MOST_LEVELS - 1);

    if (const int32_t frame = g_theGxDevicePtr->m_frameCount; known.lookedAt[place] != frame) {
        known.lookedAt[place] = frame;
        known.isReady[place] = FarModels::IsReady(level);
    }

    return known.isReady[place];
}

/// The level of a file that is drawn at a distance. Null while there is none.
CM2Shared* LevelOf(const Question& question, ModelFile& known, float size, float distance) {
    CM2Shared* const wanted = known.file->AskLevel(LevelNumber(question, *known.file, distance - size * 0.5f));

    for (CM2Shared* const candidate : { wanted, known.shown }) {
        if (candidate && IsLevelReady(known, *candidate)) {
            known.shown = candidate;
            return candidate;
        }
    }

    return nullptr;
}

void KeepModel(const Question& question, const Seen& seen) {
    const FarObject& object = *seen.object;
    std::array<bool, SIDES> sides = seen.sides;
    const float roughSize = object.Size();
    bool isAhead = false;
    sides[NEARER] = sides[NEARER] && !IsNearDrawn(object, isAhead);
    const bool isDrawn = sides[NEARER] || sides[BEYOND];

    // One that is ahead is made ready, and not drawn.
    if (!isDrawn && !isAhead) {
        return;
    }

    const auto found = s_modelFiles.find(object.file);

    if (found == s_modelFiles.end()) {
        Miss(seen, roughSize);
        return;
    }

    ModelFile& known = found->second;
    known.askedAt = s_clock;

    // One that was refused is there, and has nothing to draw.
    if (!known.file || known.file->GetLoadState() != ModelLoadState::Ready) {
        s_counts.missing += isDrawn && IsLoading(known);
        return;
    }

    const float size = 2.0f * known.file->Model().radius * object.Scale();
    const float share = std::min(ShareOf(question, size, seen.distance), ShareAtFarEdge(seen.distance, World::farClip, question.reach));

    if (share <= LEAST_SEEN) {
        return;
    }

    CM2Shared* const level = LevelOf(question, known, size, seen.distance);

    if (!isDrawn) {
        return;
    }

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

    FarBuildings::Ready* const file = s_buildingFiles.Find(object.file, s_clock);

    if (!file || file->parts.empty()) {
        if (!file && !s_buildingFiles.Knows(object.file)) {
            Miss(seen, object.Size());
        } else {
            s_counts.missing += !file;
        }

        return;
    }

    const float share = BuildingShareOf(question, object.Size(), seen.distance);

    if (share <= LEAST_SEEN) {
        return;
    }

    if (sides[NEARER] && def) {
        s_stoodFor.push_back(def);
    }

    for (uint32_t side = 0; side < SIDES; side++) {
        if (sides[side]) {
            s_buildings[side].push_back({ &object, file, FarModels::StepOf(share) });
        }
    }
}

/// Keeps all files within the reach, and notes those that are not there.
void TakeWishes(size_t blocks, bool isShort) {
    const uint32_t now = s_clock;
    s_surveyedAt = now;
    s_wishes.clear();
    s_nextWish = 0;
    s_levelFiles.clear();
    s_nextLevelFile = 0;

    for (size_t i = 0; i < blocks; i++) {
        for (const Wish& wish : s_found[i].wishes) {
            bool isKnown = false;

            if (wish.isBuilding) {
                isKnown = s_buildingFiles.Keep(wish.file, now);
            } else if (const auto found = s_modelFiles.find(wish.file); found != s_modelFiles.end()) {
                ModelFile& known = found->second;
                known.askedAt = now;
                isKnown = true;

                if (wish.isAhead && !isShort) {
                    if (known.surveyedAt != now) {
                        known.surveyedAt = now;
                        known.nearest = FLT_MAX;
                        known.farthest = 0.0f;
                        s_levelFiles.push_back(wish.file);
                    }

                    known.nearest = std::min(known.nearest, wish.nearest);
                    known.farthest = std::max(known.farthest, wish.farthest);
                }
            }

            // While the memory is short only what is seen is read.
            if (!isKnown && wish.isAhead && !isShort) {
                s_wishes.push_back(wish);
            }
        }
    }

    std::ranges::sort(s_wishes, std::greater(), &Wish::size);
}

/// Makes the levels ready that the models of the last survey are drawn at, in view or not: some in each frame, all before the next survey.
void MakeLevelsReady(const Question& question) {
    const size_t share = (s_levelFiles.size() * s_tick + SURVEY - 1) / SURVEY;
    uint32_t asked = 0;

    for (const size_t end = std::min(s_nextLevelFile + share, s_levelFiles.size()); s_nextLevelFile < end && asked < MOST_LEVELS_ASKED; s_nextLevelFile++) {
        const auto found = s_modelFiles.find(s_levelFiles[s_nextLevelFile]);

        if (found == s_modelFiles.end() || !found->second.file || found->second.file->GetLoadState() != ModelLoadState::Ready) {
            continue;
        }

        ModelFile& known = found->second;
        const uint32_t last = LevelNumber(question, *known.file, known.farthest);

        for (uint32_t number = LevelNumber(question, *known.file, known.nearest); number <= last; number++) {
            CM2Shared* const level = known.file->AskLevel(number);

            if (level) {
                IsLevelReady(known, *level);
            } else {
                asked++;
            }
        }
    }
}

/// @return false when enough files are on their way
bool AskFor(uint32_t number, bool isBuilding, uint32_t now, uint32_t& waiting) {
    if (isBuilding) {
        return s_buildingFiles.Ask(number, now);
    }

    if (s_modelFiles.contains(number)) {
        return true;
    }

    if (waiting >= MOST_MODELS_WAITING) {
        return false;
    }

    ModelFile& added = s_modelFiles[number];
    added.file = CMap::ModelIsThere(number) ? World::s_m2Scene->m_cache->CreateShared(FileKey(number), 0) : nullptr;
    added.askedAt = now;
    added.lookedAt.fill(-1);
    waiting += IsLoading(added);
    return true;
}

/// The files that lack most on the screen first, a few at a time, then those that will be seen when the camera turns or goes on.
void AskForMissing() {
    static std::vector<std::pair<uint32_t, Missing>> s_order;
    s_order.assign(s_missing.begin(), s_missing.end());
    std::ranges::sort(s_order, [](const auto& a, const auto& b) { return a.second.size > b.second.size; });
    const uint32_t now = s_clock;
    uint32_t waiting = static_cast<uint32_t>(std::ranges::count_if(s_modelFiles, [](const auto& entry) { return IsLoading(entry.second); }));

    for (const auto& [number, missing] : s_order) {
        AskFor(number, missing.isBuilding, now, waiting);
    }

    while (s_nextWish < s_wishes.size() && AskFor(s_wishes[s_nextWish].file, s_wishes[s_nextWish].isBuilding, now, waiting)) {
        s_nextWish++;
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

/// The buildings of one side, those of a file and a step at once.
void AddBuildings(Side side, std::span<const SeenBuilding> buildings, BuildingDraw::FarPicture& picture) {
    constexpr size_t MOST = ModernPrograms::BUILDING_MAX_PLACEMENTS;
    FarBuildings::Ready* file = nullptr;
    bool isThere = false;
    uint32_t number = 0;

    for (size_t first = 0; first < buildings.size();) {
        const SeenBuilding& of = buildings[first];
        size_t end = first;

        while (end < buildings.size() && buildings[end].file == of.file && buildings[end].step == of.step) {
            end++;
        }

        if (file != of.file) {
            file = of.file;
            isThere = file->surfaces.Find(file->parts);
            number = isThere ? picture.AddFile(file->surfaces) : 0;
        }

        for (size_t from = first; isThere && from < end; from += MOST) {
            const size_t name = ((from - first) / MOST * SIDES + side) * (FarModels::SHARE_STEPS + 1) + of.step;

            if (file->names.size() <= name) {
                file->names.resize(std::max<size_t>(name + 1, SIDES * (FarModels::SHARE_STEPS + 1)));
            }

            picture.Add(file->surfaces, number, &file->names[name], static_cast<uint32_t>(from), static_cast<uint32_t>(std::min(end - from, MOST)), static_cast<float>(of.step) / static_cast<float>(FarModels::SHARE_STEPS));
        }

        first = end;
    }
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
    const std::span<SeenBuilding> buildings = s_buildings[side];
    s_counts.models[side] = s_counts.buildings[side] = 0;
    s_counts.triangles[side] = 0;

    if (models.empty() && buildings.empty()) {
        return;
    }

    C44Matrix toView;
    GxXformView(toView);
    s_picture.Open(toView, side == BEYOND ? &g_theGxDevicePtr->m_projNative : nullptr, static_cast<uint32_t>(buildings.size()));
    std::ranges::sort(buildings, [](const SeenBuilding& a, const SeenBuilding& b) { return a.file != b.file ? std::less<FarBuildings::Ready*>()(a.file, b.file) : a.step > b.step; });

    Jobs::For(static_cast<uint32_t>(buildings.size()), GRAIN, [&](uint32_t begin, uint32_t end) {
        for (uint32_t i = begin; i < end; i++) {
            s_picture.SetPlace(i, PlacementOf(*buildings[i].object));
        }
    });

    AddBuildings(side, buildings, s_picture);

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
    s_picture.Close();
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

/// The fog there is that of the room, and says nothing of what is seen again behind the door.
bool IsInRoom() {
    if (!CWorldScene::s_viewerMapObjDef || !CWorldScene::s_viewerMapObjGroups.Count()) {
        return false;
    }

    return !(CWorldScene::s_viewerMapObjDef->mapObj->GetGroupFlags(CWorldScene::s_viewerMapObjGroups[0]) & BuildingGroup::F_EXTERIOR);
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

    const float slowly = IsInRoom() ? s_fogReach : s_fogReach * std::max(1.0f - SHRINK * FrameTime::s_tickTimeSec, 0.0f);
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
    s_memoryReach.Look(memory.isShort, memory.budget, FrameTime::s_curTimeMs, s_reach, s_fogReach, World::farClip, World::viewDistance);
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
    s_tick = std::min(FrameTime::s_curTimeMs - s_updatedAt, MOST_TICK);
    s_updatedAt = FrameTime::s_curTimeMs;
    s_clock += s_tick;
    FollowMemory();
    s_reach = std::clamp(std::min(s_fogReach, s_memoryReach.Limit()), World::farClip, World::viewDistance);
    s_counts.reach = s_reach;
    // What is asked for ahead comes with the steps.
    FarObjectKeep::Update(eye, std::ceil(s_reach / REACH_STEP) * REACH_STEP);
    const uint32_t keep = g_theGxDevicePtr->m_videoMemory.isShort ? KEEP_SHORT : KEEP;
    s_buildingFiles.Update(s_clock, keep);
    DropFiles(s_clock, keep);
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
    s_wishes.clear();
    s_nextWish = 0;
    s_levelFiles.clear();
    s_nextLevelFile = 0;
    s_surveyedAt = s_clock - SURVEY;
    s_question = {};
    s_fogReach = 0.0f;
    s_memoryReach.Forget();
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

bool FarObjectsDraw::Replaces(const CMapObjDef& building) {
    if (!s_isDrawn || !s_question.details || !building.placementNumber || !(CWorld::enables & Enables::Enable_MapObjs)) {
        return false;
    }

    const FarObject* const object = FarObjectKeep::FindBuilding(building.placementNumber);
    return object && LeavesOutLowDetail(true, s_buildingFiles.HasParts(object->file), BuildingShareOf(s_question, object->Size(), std::sqrt((object->centre - s_question.eye).SquaredMag())));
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
    question.isSurvey = s_clock - s_surveyedAt >= SURVEY;
    question.modelsAhead = AHEAD * std::min(CMath::sqrt_(CWorldView::s_fadeDistSqr[FIRST_CLASS]), World::farClip);
    question.buildingsAhead = AHEAD * World::farClip;
    s_question = question;
    s_counts.missing = 0;
    s_counts.draws = 0;
    const size_t blocks = LookAtTiles(question);

    for (size_t i = 0; i < blocks; i++) {
        for (const Seen& seen : s_found[i].seen) {
            seen.isBuilding ? KeepBuilding(question, seen) : KeepModel(question, seen);
        }
    }

    if (question.isSurvey) {
        TakeWishes(blocks, g_theGxDevicePtr->m_videoMemory.isShort);
    }

    AskForMissing();
    MakeLevelsReady(question);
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
