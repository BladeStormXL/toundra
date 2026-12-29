#include "game/world/visibility/MirrorDraw.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <vector>
#include "engine/console/ConsoleVar.h"
#include "engine/console/Types.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/device/gpu-resources/CGxTexFlags.h"
#include "engine/graphics/device/modern-programs/Water.h"
#include "engine/graphics/shader-effects/CShaderEffect.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/graphics/util/Gxu.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/CImVector.h"
#include "engine/math/geometry/CAaBox.h"
#include "engine/math/geometry/CRect.h"
#include "engine/models/M2Light.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "engine/models/ModelFilePrograms.h"
#include "game/world/World.h"
#include "game/world/buildings/BuildingDraw.h"
#include "game/world/buildings/CMapObj.h"
#include "game/world/buildings/CPortalView.h"
#include "game/world/buildings/MapObjDef.h"
#include "game/world/buildings/MapObjGroup.h"
#include "game/world/doodads/MapDoodadDef.h"
#include "game/world/lighting/DayNight.h"
#include "game/world/liquid/WaterDraw.h"
#include "game/world/map/CMap.h"
#include "game/world/map/MapEntity.h"
#include "game/world/map/Types.h"
#include "game/world/shadows/ShadowQuery.h"
#include "game/world/terrain/CMapArea.h"
#include "game/world/terrain/CMapChunk.h"
#include "game/world/terrain/CoarseGroundDraw.h"
#include "game/world/terrain/GrassDraw.h"
#include "game/world/terrain/GroundDraw.h"
#include "game/world/visibility/MirrorHeight.h"
#include "game/world/visibility/RoundView.h"

namespace {

namespace Modern = ModernPrograms;

CVar* s_mirror;
CVar* s_downscale;
CVar* s_units;
CVar* s_farClip;
CVar* s_allWater;

/// A guess: a sheet is flat within this many yards.
constexpr float SAME_HEIGHT = Modern::MirrorHold::SAME_HEIGHT;
/// The nearest depth a corner of a sheet is looked for at.
constexpr float NEAREST = 0.1f;
/// Pixels around the sheets that are drawn too: the picture is read between pixels.
constexpr float ROOM = 2.0f;
/// The most halvings of the picture.
constexpr int32_t MOST_DOWNSCALE = 4;

/** The view of the picture of this frame. */
struct MirroredView {
    float height = 0.0f;
    /// What is wholly under it is not in the picture. The cut is a little lower (MIRROR_MARGIN).
    float lowest = 0.0f;
    /// MirrorReading::isOfAllWater.
    bool isOfAllWater = false;
    C44Matrix toView;
    /// As the device has it (CGxDevice::m_projNative), cut at the surface; none where the eye sees nothing over it.
    std::optional<C44Matrix> cut;
    /// The part of the picture that is read, from its lowest row up, 0 to 1.
    CRect part;
};

std::optional<MirroredView> s_view;
Modern::MirrorHold s_hold;
/// In its place with reflectionAllWater.
MirrorHeight s_heightOfAll;
/// The far ground of the newer maps in the mirrored view.
CoarseGroundDraw::View s_farGround;
HTEXTURE s_picture;
uint32_t s_width;
uint32_t s_height;
EGxTexFormat s_format = GxTex_Unknown;
std::chrono::steady_clock::time_point s_lastUsed;
/// When the card had no memory for it.
std::optional<std::chrono::steady_clock::time_point> s_refused;
MirrorReading s_reading;
/// The frame s_reading is of, -1 for none.
int32_t s_readIn = -1;

Modern::Matrix Values(const C44Matrix& matrix) {
    Modern::Matrix values;
    std::copy_n(&matrix.a0, values.m.size(), values.m.begin());
    return values;
}

C44Matrix Values(const Modern::Matrix& matrix) {
    C44Matrix values;
    std::copy_n(matrix.m.begin(), matrix.m.size(), &values.a0);
    return values;
}

constexpr CRect NO_PART = { 1.0f, 1.0f, 0.0f, 0.0f };

/// The part of the picture a flat sheet covers, empty for one out of sight. @param height  the one of the sheet it is asked for
CRect PartOf(const ReflectingSheet& sheet, float height, const C44Matrix& toClip) {
    struct Point {
        float x, y, w;
    };

    const C3Vector& eye = CWorldScene::s_activeWorldView;
    const float xs[] = { sheet.lowest.x - eye.x, sheet.highest.x - eye.x };
    const float ys[] = { sheet.lowest.y - eye.y, sheet.highest.y - eye.y };
    const float z = height - eye.z;
    std::array<Point, 4> corners;

    for (uint32_t i = 0; i < corners.size(); i++) {
        const float x = xs[i == 1 || i == 2];
        const float y = ys[i >= 2];
        corners[i] = { x * toClip.a0 + y * toClip.b0 + z * toClip.c0 + toClip.d0, x * toClip.a1 + y * toClip.b1 + z * toClip.c1 + toClip.d1, x * toClip.a3 + y * toClip.b3 + z * toClip.c3 + toClip.d3 };
    }

    constexpr float NOWHERE = std::numeric_limits<float>::max();
    CRect part = { NOWHERE, NOWHERE, -NOWHERE, -NOWHERE };

    const auto add = [&part](const Point& point) {
        const float x = 0.5f + 0.5f * point.x / point.w;
        const float y = 0.5f + 0.5f * point.y / point.w;
        part.minX = std::min(part.minX, x);
        part.maxX = std::max(part.maxX, x);
        part.minY = std::min(part.minY, y);
        part.maxY = std::max(part.maxY, y);
    };

    for (uint32_t i = 0; i < corners.size(); i++) {
        const Point& a = corners[i];
        const Point& b = corners[(i + 1) % corners.size()];

        if (a.w >= NEAREST) {
            add(a);
        }

        if ((a.w >= NEAREST) != (b.w >= NEAREST)) {
            const float share = (NEAREST - a.w) / (b.w - a.w);
            add({ a.x + (b.x - a.x) * share, a.y + (b.y - a.y) * share, NEAREST });
        }
    }

    part.minX = std::max(part.minX, 0.0f);
    part.minY = std::max(part.minY, 0.0f);
    part.maxX = std::min(part.maxX, 1.0f);
    part.maxY = std::min(part.maxY, 1.0f);
    return part;
}

bool IsEmpty(const CRect& part) {
    return part.maxX <= part.minX || part.maxY <= part.minY;
}

/// Both, @p all as it is where the other is empty.
void Join(CRect& all, const CRect& part) {
    if (!IsEmpty(part)) {
        all = { std::min(all.minY, part.minY), std::min(all.minX, part.minX), std::max(all.maxY, part.maxY), std::max(all.maxX, part.maxX) };
    }
}

float SizeOf(const CRect& part) {
    return IsEmpty(part) ? 0.0f : (part.maxX - part.minX) * (part.maxY - part.minY);
}

/// Of a sheet that may slope.
CRect WholePartOf(const ReflectingSheet& sheet, const C44Matrix& toClip) {
    CRect part = NO_PART;
    Join(part, PartOf(sheet, sheet.lowest.z, toClip));
    Join(part, PartOf(sheet, sheet.highest.z, toClip));
    return part;
}

/// The view that a surface mirrors; none for an eye that is not over it. @param lowest  what is under it is cut
std::optional<MirroredView> ViewOf(float height, float lowest) {
    C44Matrix toView;
    GxXformView(toView);
    const C44Matrix toGround = toView.AffineInverse();
    Modern::MirrorView mirror;

    if (!Modern::MirrorInWater(Values(toView), { toGround.d0, toGround.d1, toGround.d2 }, height - CWorldScene::s_activeWorldView.z, height - lowest + Modern::MIRROR_MARGIN, Modern::MirrorFaces::Stay, mirror)) {
        return std::nullopt;
    }

    MirroredView view;
    view.height = height;
    view.lowest = lowest;
    view.toView = Values(mirror.groundToView);
    Modern::Matrix cut;

    if (Modern::CutByPlane(Values(g_theGxDevicePtr->m_projNative), mirror.cutPlane, cut)) {
        view.cut = Values(cut);
    }

    return view;
}

/// Has the picture, for the size the world is drawn at (RenderScale), the setting and the format of the scene of now.
bool MakePicture() {
    CRect window = { 0.0f, 0.0f, 0.0f, 0.0f };
    g_theGxDevicePtr->CapsWindowSize(window);
    const int32_t downscale = s_downscale->m_intValue;
    const uint32_t width = std::max(static_cast<uint32_t>(window.maxX - window.minX) >> downscale, 1u);
    const uint32_t height = std::max(static_cast<uint32_t>(window.maxY - window.minY) >> downscale, 1u);

    const EGxTexFormat format = g_theGxDevicePtr->SceneTexFormat();

    if (s_picture && s_width == width && s_height == height && s_format == format) {
        return true;
    }

    constexpr std::chrono::seconds ASK_AGAIN(10);

    if (s_refused && std::chrono::steady_clock::now() - *s_refused < ASK_AGAIN) {
        return false;
    }

    s_refused.reset();
    MirrorDraw::Close();
    CGxTexFlags flags(GxTex_Linear, 0, 0, 0, 0, 1, 1, 0, 0, 0);
    // The card draws it: there is nothing to read.
    const auto fill = [](EGxTexCommand, uint32_t, uint32_t, uint32_t, uint32_t, void*, uint32_t&, const void*&) {};
    s_picture = TextureCreate(GxTex_NonPow2, width, height, 0, format, format, flags, nullptr, fill, "WaterMirror", 0);
    s_width = width;
    s_height = height;
    s_format = format;
    return s_picture != nullptr;
}

/** Has the device draw into the picture with the mirrored view, and puts all back at its end. Nothing may be drawn while IsReady says no. */
class PictureScope {
    public:
    PictureScope(CGxTex* picture, const MirroredView& view, const CImVector& clear) : m_view(view), m_projection(g_theGxDevicePtr->m_projection), m_viewport(g_theGxDevicePtr->m_viewport) {
        g_theGxDevicePtr->RsPush();
        g_theGxDevicePtr->XformPush(GxXform_View);
        GxRsSet(GxRs_ScissorTest, 0);
        g_theGxDevicePtr->DeviceGetRenderTarget(GxBuffers_Color, this->m_target);
        g_theGxDevicePtr->DeviceSetRenderTarget(GxBuffers_Color, picture, 0);
        this->m_isReady = g_theGxDevicePtr->DeviceDrawsInto(picture);

        if (!this->m_isReady) {
            return;
        }

        GxXformSetViewport(0.0f, 1.0f, 0.0f, 1.0f, this->m_viewport.z.l, this->m_viewport.z.h);
        GxSceneClear(GxBufferBit_Color | GxBufferBit_Depth, clear);
        g_theGxDevicePtr->XformSetView(view.toView);
        this->Scissor();
    }

    ~PictureScope() {
        this->Uncut();
        g_theGxDevicePtr->DeviceSetRenderTarget(GxBuffers_Color, this->m_target, 0);
        GxXformSetViewport(this->m_viewport.x.l, this->m_viewport.x.h, this->m_viewport.y.l, this->m_viewport.y.h, this->m_viewport.z.l, this->m_viewport.z.h);
        GxXformPop(GxXform_View);
        g_theGxDevicePtr->RsPop();
    }

    PictureScope(const PictureScope&) = delete;
    PictureScope& operator=(const PictureScope&) = delete;

    /// The picture is there, with a depth. Otherwise the draws would go to the view of the screen.
    bool IsReady() const { return this->m_isReady; }

    /// What is under the surface is no longer drawn. The projection of the client stays that of the view.
    void Cut() {
        g_theGxDevicePtr->m_projNative = *this->m_view.cut;
        CShaderEffect::UpdateProjMatrix();
    }

    void Uncut() {
        g_theGxDevicePtr->XformSetProjection(this->m_projection);
        CShaderEffect::UpdateProjMatrix();
    }

    private:
    /// The rows of a texture count from the top.
    void Scissor() const {
        const CRect& part = this->m_view.part;
        CRect rows = part;
        rows.minY = 1.0f - part.maxY;
        rows.maxY = 1.0f - part.minY;
        g_theGxDevicePtr->SetScissor(rows);
        GxRsSet(GxRs_ScissorTest, 1);
    }

    const MirroredView& m_view;
    CGxTex* m_target = nullptr;
    bool m_isReady = false;
    const C44Matrix m_projection;
    const CBoundingBox m_viewport;
};

/// What stands before the eye of the mirrored view, but for what is under the surface as a whole. Where it ends is for RoundView.h to say.
class MirroredFrustum {
    public:
    explicit MirroredFrustum(const MirroredView& view) : m_height(view.lowest), m_farthest(s_farClip->m_floatValue) {
        C3Vector corners[8];
        GxuXformCalcFrustumCorners(view.toView, g_theGxDevicePtr->m_projection, corners);
        for (C3Vector& corner : corners) {
            corner += CWorldScene::s_activeWorldView;
        }

        this->m_box = CAaBox::Bounding(corners, 8);
        CWorldScene::FrustumPush();
        CWorldScene::FrustumSet(corners, view.part);
    }

    ~MirroredFrustum() { CWorldScene::FrustumPop(); }
    MirroredFrustum(const MirroredFrustum&) = delete;
    MirroredFrustum& operator=(const MirroredFrustum&) = delete;

    /// A box around all of it.
    const CAaBox& Box() const { return this->m_box; }
    bool Sees(const CAaBox& box) const {
        CAaBox copy = box;
        return box.t.z > this->m_height && this->m_box.Intersects(box) && !CWorldScene::FrustumCull(&copy);
    }

    /// The same for what is not ground: reflectionFarClip leaves out what stands farther away.
    bool Shows(const CAaBox& box) const { return this->IsNear(box) && this->Sees(box); }

    private:
    bool IsNear(const CAaBox& box) const {
        const C3Vector& eye = CWorldScene::s_activeWorldView;
        const float x = eye.x - std::clamp(eye.x, box.b.x, box.t.x);
        const float y = eye.y - std::clamp(eye.y, box.b.y, box.t.y);
        return this->m_farthest <= 0.0f || x * x + y * y <= this->m_farthest * this->m_farthest;
    }

    CAaBox m_box;
    const float m_height;
    /// 0: as far as the view goes.
    const float m_farthest;
};

/// The chunks before the eye, the nearest first, and those past the circle too: a model of one may reach into it. By the tables of the map:
/// the lists of the culling are those of the view of the screen.
std::span<CMapChunk* const> FindChunks(const MirroredFrustum& frustum) {
    struct Seen {
        float distance;
        CMapChunk* chunk;
    };

    static std::vector<Seen> s_seen;
    static std::vector<CMapChunk*> s_chunks;
    s_seen.clear();
    s_chunks.clear();
    CiRect rect;
    CShadowQuery::GetChunkRect(frustum.Box(), rect);

    for (int32_t row = rect.minY; row <= rect.maxY; row++) {
        for (int32_t column = rect.minX; column <= rect.maxX; column++) {
            const CMapArea* const area = CMap::GetAreaForChunk(column, row);
            CMapChunk* const chunk = area && !area->asyncObject ? area->GetChunk(column, row) : nullptr;

            if (chunk && frustum.Sees(chunk->bbox)) {
                s_seen.push_back({ (chunk->sphere.c - CWorldScene::s_activeWorldView).SquaredMag(), chunk });
            }
        }
    }

    std::ranges::sort(s_seen, {}, &Seen::distance);
    std::ranges::transform(s_seen, std::back_inserter(s_chunks), &Seen::chunk);
    return s_chunks;
}

/**
 * The outside of the buildings, at the level of detail the view of the screen has them. While one goes from a level to another it is the
 * level that comes, whole. What only the programs of the game draw is left out, and so are the rooms.
 */
void DrawBuildings(const MirroredFrustum& frustum) {
    BuildingDraw::Begin(true);

    for (CMapObjDef* def = CMap::mapObjDefHash.m_fulllist.Head(); CWorld::enables & Enables::Enable_MapObjs && def; def = CMap::mapObjDefHash.Next(def)) {
        if (!(def->flags & MAPOBJ_FLAG_PREPARED) || def->flags & MAPOBJ_FLAG_DISABLED || !frustum.Shows(def->bbox)) {
            continue;
        }

        for (CMapBaseObjLink* link = def->groupLinkList.Head(); link; link = def->groupLinkList.Next(link)) {
            CMapObjDefGroup& placed = *static_cast<CMapObjDefGroup*>(link->owner);
            CMapObjGroup* const whole = def->mapObj->GetGroup(placed.groupNum, 0);

            if (!whole || !whole->IsLoaded() || !(whole->flags & BuildingGroup::F_EXTERIOR_CLASSIFICATION_MASK) || !(placed.flags & MAPOBJ_FLAG_GROUP_INIT) || !frustum.Shows(placed.aaBox) || RoundView::IsPast(placed.aaBox)) {
                continue;
            }

            CMapObjGroup* const group = def->mapObj->GetGroupLevel(whole, placed.detailLevel);

            if (!group->VertexCount()) {
                continue;
            }

            if (!(group->runtimeFlags & CMapObjGroup::RUNTIME_FLAGS::TRANS_VERTEX_ATTENUATION_HANDLED)) {
                def->mapObj->AttenTransVerts(group);
            }

            CM2Lighting lighting(placed.sphere);
            World::s_m2Scene->SelectLights(&lighting);
            placed.SelectLights(&lighting);
            BuildingDraw::SetGroup(*def, placed, lighting, false);
            CWorldScene::FrustumPush();
            CWorldScene::FrustumXform(def->invMat);
            BuildingDraw::AddGroup(*group, 0);
            CWorldScene::FrustumPop();
        }
    }

    BuildingDraw::End();
}

/// Whether the outside of a building has the group, and it is before the eye.
bool SeesOutside(const MirroredFrustum& frustum, const CMapObjDef& def, const CMapObjDefGroup& placed) {
    const CMapObjGroup* const whole = def.mapObj->GetGroup(placed.groupNum, 0);
    return whole && whole->flags & BuildingGroup::F_EXTERIOR_CLASSIFICATION_MASK && frustum.Shows(placed.aaBox) && !RoundView::IsPast(placed.aaBox);
}

/// The models on the ground and outside of the buildings, faded as the view of the screen has them where they stand.
void FindDoodads(const MirroredFrustum& frustum, std::span<CMapChunk* const> chunks, std::vector<CM2Model*>& models) {
    const int32_t tag = static_cast<int32_t>(++CMap::s_queryTag);

    const auto add = [&](const TSList<CMapBaseObjLink, TSGetExplicitLink<CMapBaseObjLink>>& links) {
        for (CMapBaseObjLink* link = links.Head(); link; link = links.Next(link)) {
            CMapDoodadDef& doodad = *static_cast<CMapDoodadDef*>(link->owner);

            // It is linked to each place it touches.
            if (doodad.queryTag == tag) {
                continue;
            }

            doodad.queryTag = tag;

            if (!doodad.model || doodad.model->m_attachParent || !(doodad.flags & MAPOBJ_FLAG_PREPARED) || doodad.flags & MAPOBJ_FLAG_DISABLED || !frustum.Shows(doodad.bbox) || RoundView::IsPast(doodad.sphere.c, doodad.sphere.r)) {
                continue;
            }

            if (const float share = CWorldScene::ShareInPicture(doodad); share > 0.0f) {
                doodad.model->SetFadeAlpha(share);
                models.push_back(doodad.model);
            }
        }
    };

    for (CMapChunk* const chunk : chunks) {
        add(chunk->doodadDefLinkList);
    }

    for (CMapObjDef* def = CMap::mapObjDefHash.m_fulllist.Head(); def; def = CMap::mapObjDefHash.Next(def)) {
        if (!(def->flags & MAPOBJ_FLAG_PREPARED) || def->flags & MAPOBJ_FLAG_DISABLED || !frustum.Shows(def->bbox)) {
            continue;
        }

        for (CMapBaseObjLink* link = def->groupLinkList.Head(); link; link = def->groupLinkList.Next(link)) {
            const CMapObjDefGroup& placed = *static_cast<CMapObjDefGroup*>(link->owner);

            if (SeesOutside(frustum, *def, placed)) {
                add(placed.doodadDefLinkList);
            }
        }
    }
}

/**
 * The units, the players and the other things that come and go. Those in a room stay out, as the rooms do.
 *
 * @param[out] models  those that stand by themselves
 * @param[out] own     those that are attached to another, as a rider is, in the order of their addresses
 */
void FindEntities(const MirroredFrustum& frustum, std::vector<CM2Model*>& models, std::vector<const CM2Model*>& own) {
    own.clear();

    for (CMapEntity* entity = CMap::entityList.Head(); entity; entity = CMap::entityList.Next(entity)) {
        CM2Model* const model = entity->model;
        const bool isInRoom = entity->flags & MAPOBJ_FLAG_INTERIOR && !(entity->staticFlags & MAP_STATIC_FLAGS::MAP_STATIC_FLAG_BLEND_OUTDOOR_LIGHT);

        if (!model || entity->staticFlags & MAP_STATIC_FLAGS::MAP_STATIC_FLAG_HIDDEN || isInRoom || !frustum.Shows(entity->bbox) || RoundView::IsPast(entity->sphere.c, entity->sphere.r)) {
            continue;
        }

        // One the view of the screen has not had yet may not be dressed.
        if (!entity->isShown) {
            continue;
        }

        if (model->m_attachParent) {
            own.push_back(model);
        } else {
            models.push_back(model);
        }
    }

    std::ranges::sort(own);
}

/**
 * Adds a model and what is attached to it, as far as it shows.
 *
 * @param isOnScreen  whether the view of the screen shows the model all the rest is attached to
 */
void AddTree(CM2Model& model, bool isOnScreen, const std::vector<const CM2Model*>& own, std::vector<CM2Model*>& models) {
    // Its body is hidden, and what else it carries is not.
    const CM2Model& body = model.IsExtraModel() ? *model.m_attachParent : model;

    if (!(body.m_runtimeFlags & M2_FLAGS::M2_UNKNOWN_4000)) {
        models.push_back(&model);
    }

    for (CM2Model* child = model.m_attachList; child; child = child->m_attachNext) {
        // Off the screen a rider is hidden with its mount: then it is as when both were last shown.
        const bool wasShown = !isOnScreen && child->m_shownStamp == model.m_shownStamp;
        const bool isShown = child->m_runtimeFlags & M2_FLAGS::M2_ATTACHED_DRAW_ENABLED || wasShown || std::ranges::binary_search(own, static_cast<const CM2Model*>(child));

        if (isShown && child->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED && !model.IsAttachmentHidden(child)) {
            AddTree(*child, isOnScreen, own, models);
        }
    }
}

/**
 * The solid parts of the models. Those the view of the screen does not show are placed for this one alone.
 *
 * @param toView  the view of the screen, that all the models are placed for
 */
void DrawModels(const MirroredView& view, const C44Matrix& toView, const MirroredFrustum& frustum, std::span<CMapChunk* const> chunks) {
    static std::vector<CM2Model*> s_roots;
    static std::vector<CM2Model*> s_models;
    static std::vector<const CM2Model*> s_own;
    CM2Scene* const scene = World::s_m2Scene;
    s_roots.clear();
    s_models.clear();
    s_own.clear();

    if (!scene) {
        return;
    }

    if (CWorld::enables & Enables::Enable_Doodads) {
        FindDoodads(frustum, chunks, s_roots);
    }

    if (s_units->m_intValue) {
        FindEntities(frustum, s_roots, s_own);
    }

    std::ranges::sort(s_roots, {}, &CM2Model::m_number);
    s_roots.erase(std::ranges::unique(s_roots).begin(), s_roots.end());
    // As where the scene animates the others: the light of the day is not the scene's to give.
    scene->m_flags |= CM2Scene::SCENE_FLAGS::WORLD_ANIMATION_ACTIVE;
    scene->AnimateBeside(s_roots, CWorldScene::s_activeWorldView);
    scene->m_flags &= ~CM2Scene::SCENE_FLAGS::WORLD_ANIMATION_ACTIVE;

    for (CM2Model* const root : s_roots) {
        if (root->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) {
            AddTree(*root, root->m_shownStamp == scene->m_frameStamp, s_own, s_models);
        }
    }

    ModelFilePrograms::DrawBeside(*scene, toView, view.toView, s_models);
}

/// The particles and the ribbons the view of the screen has. Those in rooms stay out, as the rooms do.
void DrawEffects(const MirroredView& view) {
    static std::vector<const CM2Model*> s_without;
    s_without.clear();

    if (!World::s_m2Scene) {
        return;
    }

    for (CMapEntity* entity = CMap::entityList.Head(); !s_units->m_intValue && entity; entity = CMap::entityList.Next(entity)) {
        if (entity->model) {
            s_without.push_back(entity->model);
        }
    }

    std::ranges::sort(s_without);
    const MirroredFrustum frustum(view);

    World::s_m2Scene->DrawEffectsBeside(view.toView, [&frustum](CM2Model& model) {
        if ((model.m_currentLighting && model.m_currentLighting->m_flags & CM2Lighting::INTERIOR) || !frustum.Shows(model.GetCurrentBoundingBox())) {
            return false;
        }

        const CM2Model* root = &model;

        while (!s_without.empty() && root->m_attachParent) {
            root = root->m_attachParent;
        }

        return !std::ranges::binary_search(s_without, root);
    });
}

/// Around the eye alone: the sky is as far from the mirrored one.
void DrawSky(const MirroredView& view) {
    C44Matrix turn = view.toView;
    turn.d0 = turn.d1 = turn.d2 = 0.0f;
    g_theGxDevicePtr->XformSetView(turn);
    CPortalView part;
    part.m_rect = view.part;
    part.m_rect.minY = 1.0f - view.part.maxY;
    part.m_rect.maxY = 1.0f - view.part.minY;
    DayNight::RenderSky(&part);
    g_theGxDevicePtr->XformSetView(view.toView);
}

/** All that the picture shows. @param toView  the view of the screen */
void DrawScene(PictureScope& scope, const MirroredView& view, const C44Matrix& toView) {
    if (view.cut) {
        const MirroredFrustum frustum(view);
        scope.Cut();
        const std::span<CMapChunk* const> chunks = FindChunks(frustum);
        static std::vector<CMapChunk*> s_ground;
        s_ground.clear();
        std::ranges::copy_if(chunks, std::back_inserter(s_ground), [](const CMapChunk* chunk) { return !RoundView::IsPast(chunk->bbox2); });
        GroundDraw::DrawMirrored(s_ground, s_farGround);
        DrawBuildings(frustum);
        DrawModels(view, toView, frustum, chunks);

        if (view.isOfAllWater) {
            GrassDraw::DrawMirrored(chunks);
        }

        scope.Uncut();
    }

    // Their projections start at the far end of the view: nothing of them is in front of the surface.
    CWorldScene::DrawFarGround(view.part, s_farGround);
    RoundView::DrawCorners(view.part, s_farGround);

    if (CWorldScene::ShowsSky()) {
        DrawSky(view);
    }

    if (view.cut) {
        scope.Cut();
        BuildingDraw::DrawSeenThrough();

        if (view.isOfAllWater) {
            DrawEffects(view);
        }
    }
}

double Now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

/// Finds the surface of the view among all its waters.
void FindAmongAll() {
    static std::vector<OpenWater> s_waters;
    static std::vector<WaterLevel> s_levels;
    static std::vector<WaterLevel> s_pieces;
    const float eye = CWorldScene::s_activeWorldView.z;
    s_waters.clear();
    s_levels.clear();
    WaterDraw::FindAll(*CWorldScene::s_liquidRenderer, s_waters);
    // One of two heights at once, a fall of water, has no mirror.
    std::erase_if(s_waters, [](const OpenWater& water) { return water.bounds.highest.z - water.bounds.lowest.z > 2.0f * MirrorHeight::REACH; });

    if (s_waters.empty()) {
        return;
    }

    C44Matrix toView;
    GxXformView(toView);
    const C44Matrix toClip = toView * g_theGxDevicePtr->m_projNative;

    // The height of one that slopes is where most of it is seen: near the eye.
    for (const OpenWater& water : s_waters) {
        s_pieces.clear();

        for (const ReflectingSheet& piece : water.pieces) {
            s_pieces.push_back({ (piece.lowest.z + piece.highest.z) * 0.5f, SizeOf(WholePartOf(piece, toClip)) });
        }

        s_levels.push_back(MirrorHeight::Middle(s_pieces));
        s_levels.back().isHeld = water.mirrored;
    }

    const std::optional<float> found = s_heightOfAll.Choose(s_levels, Now());

    if (!found) {
        return;
    }

    /// Yards from the surface to the eye, at least: a river that slopes may be higher than the eye farther on.
    constexpr float LEAST_OVER = 0.1f;
    const float height = std::min(*found, eye - LEAST_OVER);
    size_t taken = 0;
    s_pieces.clear();

    for (size_t i = 0; i < s_waters.size(); i++) {
        if (s_levels[i].covered > 0.0f && MirrorHeight::Reaches(height, s_levels[i])) {
            for (const ReflectingSheet& piece : s_waters[i].pieces) {
                s_pieces.push_back({ piece.lowest.z, SizeOf(WholePartOf(piece, toClip)) });
            }

            s_waters[taken++] = s_waters[i];
        }
    }

    s_waters.resize(taken);
    std::optional<MirroredView> view = ViewOf(height, height - s_heightOfAll.Cut(s_pieces));

    if (!view) {
        return;
    }

    view->isOfAllWater = true;
    view->part = NO_PART;
    const C44Matrix mirroredToClip = view->toView * g_theGxDevicePtr->m_projNative;

    for (const OpenWater& water : s_waters) {
        Join(view->part, WholePartOf(water.bounds, mirroredToClip));
    }

    if (!IsEmpty(view->part)) {
        WaterDraw::SetMirroring(s_waters);
        s_view = view;
    }
}

} // namespace

bool MirrorReading::IsOf(float lowest, float highest) const {
    return std::fabs(lowest - this->height) <= SAME_HEIGHT && std::fabs(highest - this->height) <= SAME_HEIGHT;
}

void MirrorDraw::Register() {
    const auto add = [](const char* name, const char* help, const char* value, const CVarLimits& limits) { return CVar::Register(name, help, CVAR_FLAGS::CVAR_ARCHIVE, value, nullptr, CATEGORY_GRAPHICS, false, nullptr, false, limits); };
    s_mirror = add("modernWaterMirror", "With the newer water and waterDetail and reflectionMode at 3: draws the scene a second time for the water that reflects (0-1)", "1", CVarLimits::Switch());
    s_downscale = add("reflectionDownscale", "With modernWaterMirror: how many times the size of the picture the water mirrors is halved (0-4)", "0", CVarLimits::Whole(0, MOST_DOWNSCALE));
    s_units = add("reflectionUnits", "With modernWaterMirror: the water mirrors the units, the players and what else comes and goes too, not the scenery alone (0-1). At once", "1", CVarLimits::Switch());
    s_farClip = add("reflectionFarClip", "With modernWaterMirror: how far away the buildings, the models and the units the water mirrors are, in yards (183-1583), 0 for as far as the view goes. The ground is mirrored at any distance. At once", "0", CVarLimits::Between(183.0f, 1583.0f).OrZero());
    s_allWater = add("reflectionAllWater", "With modernWaterMirror, and waterDetail and reflectionMode at 3: the lakes, the rivers and the canals mirror the scene as the seas do, on every map, with the grass, the particles and the ribbons in it (0-1). For strong cards. At once", "0", CVarLimits::Switch());
}

void MirrorDraw::Find() {
    constexpr std::chrono::seconds KEEP_UNUSED(10);
    s_view.reset();
    // That of a former view of the frame is not this one's.
    s_readIn = -1;

    if (s_picture && std::chrono::steady_clock::now() - s_lastUsed >= KEEP_UNUSED) {
        MirrorDraw::Close();
    }

    if (!s_mirror || !s_mirror->m_intValue || !CWorldScene::s_liquidRenderer || !(CWorld::enables & Enables::Enable_Water)) {
        return;
    }

    if (s_allWater->m_intValue) {
        FindAmongAll();
        return;
    }

    static std::vector<ReflectingSheet> s_sheets;
    s_sheets.clear();
    WaterDraw::FindReflecting(*CWorldScene::s_liquidRenderer, s_sheets);
    std::erase_if(s_sheets, [](const ReflectingSheet& sheet) { return sheet.highest.z - sheet.lowest.z > SAME_HEIGHT || sheet.highest.z >= CWorldScene::s_activeWorldView.z; });

    if (s_sheets.empty()) {
        return;
    }

    static std::vector<MirroredView> s_views;
    static std::vector<Modern::MirrorSurface> s_surfaces;
    s_views.clear();
    s_surfaces.clear();

    for (const ReflectingSheet& sheet : s_sheets) {
        size_t number = std::ranges::find_if(s_views, [&](const MirroredView& one) { return std::fabs(one.height - sheet.highest.z) <= SAME_HEIGHT; }) - s_views.begin();

        if (number == s_views.size()) {
            const std::optional<MirroredView> view = ViewOf(sheet.highest.z, sheet.highest.z);

            if (!view) {
                continue;
            }

            s_views.push_back(*view);
            s_views.back().part = NO_PART;
            s_surfaces.push_back({ view->height });
        }

        MirroredView& view = s_views[number];
        const CRect part = PartOf(sheet, sheet.highest.z, view.toView * g_theGxDevicePtr->m_projNative);

        if (!IsEmpty(part)) {
            Join(view.part, part);
            s_surfaces[number].covered += SizeOf(part);
        }
    }

    const size_t chosen = s_hold.Choose(s_surfaces, Now());

    if (chosen < s_views.size()) {
        s_view = s_views[chosen];
    }
}

void MirrorDraw::Draw(const CImVector& clear) {
    if (!s_view || !MakePicture()) {
        return;
    }

    CGxTex* const picture = TextureGetGxTex(s_picture, 1, nullptr);

    if (!picture) {
        return;
    }

    const float across = ROOM / static_cast<float>(s_width);
    const float up = ROOM / static_cast<float>(s_height);
    CRect& part = s_view->part;
    part = { std::max(part.minY - up, 0.0f), std::max(part.minX - across, 0.0f), std::min(part.maxY + up, 1.0f), std::min(part.maxX + across, 1.0f) };
    s_lastUsed = std::chrono::steady_clock::now();
    C44Matrix toView;
    GxXformView(toView);

    s_farGround.Clear();
    bool isDrawn = false;

    {
        PictureScope scope(picture, *s_view, clear);
        isDrawn = scope.IsReady();

        if (isDrawn) {
            DrawScene(scope, *s_view, toView);
        }
    }

    if (!isDrawn) {
        MirrorDraw::Close();
        s_refused = std::chrono::steady_clock::now();
        return;
    }

    s_reading = { picture, Values(s_view->toView), s_view->height, s_view->isOfAllWater };
    s_readIn = g_theGxDevicePtr->m_frameCount;
}

const MirrorReading* MirrorDraw::Reading() {
    return s_picture && s_readIn == g_theGxDevicePtr->m_frameCount ? &s_reading : nullptr;
}

void MirrorDraw::Close() {
    if (s_picture) {
        TextureClose(s_picture);
        s_picture = nullptr;
    }

    s_readIn = -1;
}
