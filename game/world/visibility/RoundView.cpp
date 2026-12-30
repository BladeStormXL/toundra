#include "game/world/visibility/RoundView.h"

#include <algorithm>
#include <cmath>
#include <vector>
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/util/Gxu.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/geometry/CAaBox.h"
#include "engine/math/geometry/CBoundingBox.h"
#include "engine/math/geometry/CRect.h"
#include "game/ui/framework/WorldFrame.h"
#include "game/world/World.h"
#include "game/world/buildings/BuildingData.h"
#include "game/world/buildings/CMapObj.h"
#include "game/world/buildings/MapObjDef.h"
#include "game/world/buildings/MapObjGroup.h"
#include "game/world/camera/Camera.h"
#include "game/world/far-objects/FarObjectsDraw.h"
#include "game/world/map/CMap.h"
#include "game/world/queries/CWorldMath.h"
#include "game/world/terrain/CoarseGroundDraw.h"
#include "game/world/terrain/FarGround.h"
#include "game/world/terrain/MapLowDetail.h"
#include "game/world/visibility/PlaceFogDraw.h"

namespace {

constexpr float CELL = 33.333332f;
/// How far the low detail goes on under the ground nearer than the circle, as it does before the far end of the projection
/// (CWorldScene::BuildHorizonProjection): the edges of the two are not at the same height.
constexpr float UNDER_THE_GROUND = 50.0f;
/// Yards both parts of the low detail have at the plane between them.
constexpr float SEAM = 1.0f;
/// Behind all of the world, and in front of the low detail past the far end of the projection.
constexpr float MIN_Z = 0.9453125f;
constexpr float MAX_Z = 0.953f;

/** What a view may have past the circle and before the plane the low detail begins at. */
struct Corners {
    FarThings things;
    /// Of that part, from the nearest place past the circle that the picture has.
    C44Matrix projection;
    /// From what is relative to the eye.
    C44Matrix toView;
    /// The depth it ends at.
    float end = 0.0f;
};

/// Those of the view of the screen.
Corners s_main;

/// From the eye to the nearest place of a box, measured flat, squared.
float NearestSquared(const CAaBox& box) {
    const C3Vector& eye = CWorldScene::s_activeWorldView;
    const float x = std::max({ box.b.x - eye.x, eye.x - box.t.x, 0.0f });
    const float y = std::max({ box.b.y - eye.y, eye.y - box.t.y, 0.0f });
    return x * x + y * y;
}

/// Whether a part of a box is before the plane.
bool StartsBeforeEnd(const Corners& corners, const CAaBox& box) {
    const C44Matrix& toView = corners.toView;
    const C3Vector low = box.b - CWorldScene::s_activeWorldView;
    const C3Vector high = box.t - CWorldScene::s_activeWorldView;
    const auto least = [](float slope, float from, float to) { return std::min(slope * from, slope * to); };
    return least(toView.a2, low.x, high.x) + least(toView.b2, low.y, high.y) + least(toView.c2, low.z, high.z) + toView.d2 < corners.end;
}

/// Finds them for the view and the projection that are set, in a part of the picture.
void Find(const CRect& part, bool isMainView, Corners& found) {
    found.things.areas.clear();
    found.things.buildings.clear();

    if (!CMap::DrawsNewer() || !(CWorld::enables & Enables::Enable_LowDetail)) {
        return;
    }

    GxXformView(found.toView);
    C3Vector corners[8];
    GxuXformCalcFrustumCorners(found.toView, g_theGxDevicePtr->m_projection, corners);
    // The farther from the middle of the picture, the less deep is what stands on the circle.
    float widest = 1.0f;

    for (const C3Vector& corner : corners) {
        widest = std::max(widest, std::hypot(corner.x, corner.y));
    }

    CGCamera* const camera = CGWorldFrame::GetActiveCamera();
    const float farZ = camera->m_clipRange.h;
    found.end = farZ - UNDER_THE_GROUND + SEAM;
    const float start = (World::farClip - UNDER_THE_GROUND) * farZ / widest;

    if (start >= found.end - SEAM) {
        return;
    }

    GxuXformCreateProjection_Exact(camera->FOV() * 0.6f, camera->m_aspect, start, found.end, found.projection);
    GxuXformCalcFrustumCorners(found.toView, found.projection, corners);

    for (C3Vector& corner : corners) {
        corner += CWorldScene::s_activeWorldView;
    }

    CWorldScene::FrustumPush();
    CWorldScene::FrustumSet(corners, part);
    CMap::s_lowDetail.FindFarThings(CWorldScene::s_activeWorldView, isMainView, found.things);
    CWorldScene::FrustumPop();

    // The far objects may have the same ones.
    if (isMainView) {
        std::erase_if(found.things.buildings, [](const CMapObjDef* building) { return FarObjectsDraw::Replaces(*building); });
    }
}

/// Whether the coarse ground stands on a cell and on those beside it: the low detail goes on for a cell under its last one, as the edges of
/// the two are not at the same height.
bool IsUnderSquares(const CoarseGroundDraw::View& nearer, uint32_t row, uint32_t column) {
    return nearer.Shows(row, column) && nearer.Shows(row - 1, column) && nearer.Shows(row + 1, column) && nearer.Shows(row, column - 1) && nearer.Shows(row, column + 1);
}

/// The cells of an area past the circle and before the plane, but for those under the coarse ground. @return false for none
bool FindCells(const Corners& corners, const CoarseGroundDraw::View& nearer, const CMapAreaLow& area, LowDetailCells& cells) {
    constexpr uint32_t PER_ROW = LOW_DETAIL_OUTER_VERTICES_PER_AXIS;
    const float reach = World::farClip - UNDER_THE_GROUND;
    const uint32_t firstRow = static_cast<uint32_t>(area.index.y) * LOW_DETAIL_CELLS_PER_AXIS;
    const uint32_t firstColumn = static_cast<uint32_t>(area.index.x) * LOW_DETAIL_CELLS_PER_AXIS;
    bool isAny = false;

    for (uint32_t row = 0; row < LOW_DETAIL_CELLS_PER_AXIS; row++) {
        cells[row] = 0;

        for (uint32_t column = 0; column < LOW_DETAIL_CELLS_PER_AXIS; column++) {
            const int16_t* const corner = area.heights + row * PER_ROW + column;
            const int16_t middle = area.heights[LOW_DETAIL_OUTER_VERTEX_COUNT + row * LOW_DETAIL_CELLS_PER_AXIS + column];
            const auto [lowest, highest] = std::minmax({ corner[0], corner[1], corner[PER_ROW], corner[PER_ROW + 1], middle });
            const float north = area.topLeft.x - static_cast<float>(row) * CELL;
            const float west = area.topLeft.y - static_cast<float>(column) * CELL;
            const CAaBox box(C3Vector(north - CELL, west - CELL, lowest), C3Vector(north, west, highest));

            if (NearestSquared(box) > reach * reach && StartsBeforeEnd(corners, box) && !IsUnderSquares(nearer, firstRow + row, firstColumn + column)) {
                cells[row] |= static_cast<uint16_t>(1u << column);
                isAny = true;
            }
        }
    }

    return isAny;
}

void DrawAreas(const Corners& corners, const CoarseGroundDraw::View& nearer) {
    struct Part {
        CMapAreaLow* area;
        LowDetailCells cells;
    };

    static std::vector<Part> s_parts;
    s_parts.clear();

    for (CMapAreaLow* const area : corners.things.areas) {
        if (Part part = { area, {} }; FindCells(corners, nearer, *area, part.cells)) {
            s_parts.push_back(part);
        }
    }

    if (PlaceFogDraw::IsOpen()) {
        // The others had their colours made with those past the far end of the projection.
        static std::vector<CMapAreaLow*> s_uncoloured;
        s_uncoloured.clear();

        for (const Part& part : s_parts) {
            if (!part.area->block || part.area->block->m_lastUsedFrame != CWorld::frameCnt) {
                s_uncoloured.push_back(part.area);
            }
        }

        FarGround::Update(s_uncoloured);
    }

    for (const Part& part : s_parts) {
        CMap::RenderLowDetail(part.area, &part.cells);
    }
}

void DrawBuildings(const Corners& corners, const C44Matrix& world) {
    static std::vector<CMapObjGroup*> s_groups;
    static std::vector<C44Matrix*> s_places;
    s_groups.clear();
    s_places.clear();

    for (CMapObjDef* const def : corners.things.buildings) {
        for (int32_t i = 0; i < def->mapObj->GroupCount(); i++) {
            // The low detail past the far end of the projection has the others loaded.
            CMapObjGroup* const group = def->mapObj->IsGroupLoaded(i) ? def->mapObj->GetGroup(i, 0) : nullptr;

            if (!group || !(group->flags & BuildingGroup::F_EXTERIOR)) {
                continue;
            }

            CAaBox box;
            CWorldMath::TransformAABox(def->mat, group->bbox, box);

            // One that is not past it is drawn whole up to the far end of the projection.
            if (RoundView::IsPast(box) && StartsBeforeEnd(corners, box)) {
                s_groups.push_back(group);
                s_places.push_back(&def->mat);
            }
        }
    }

    if (!s_groups.empty()) {
        CWorldScene::RenderFarBuildings(s_groups.data(), static_cast<uint32_t>(s_groups.size()), s_places.data(), world);
    }
}

void Draw(const Corners& corners, const CoarseGroundDraw::View& nearer) {
    if (corners.things.areas.empty() && corners.things.buildings.empty()) {
        return;
    }

    const C44Matrix projection = g_theGxDevicePtr->m_projection;
    const CBoundingBox viewport = g_theGxDevicePtr->m_viewport;
    g_theGxDevicePtr->XformSetProjection(corners.projection);
    GxXformSetViewport(viewport.x.l, viewport.x.h, viewport.y.l, viewport.y.h, MIN_Z, MAX_Z);
    g_theGxDevicePtr->RsPush();
    C44Matrix world;
    world.Translate(-CWorldScene::s_activeWorldView);
    g_theGxDevicePtr->XformPushAndSet(GxXform_World, world);
    DrawAreas(corners, nearer);
    DrawBuildings(corners, world);
    GxXformPop(GxXform_World);
    g_theGxDevicePtr->RsPop();
    GxXformSetViewport(viewport.x.l, viewport.x.h, viewport.y.l, viewport.y.h, viewport.z.l, viewport.z.h);
    g_theGxDevicePtr->XformSetProjection(projection);
}

} // namespace

bool RoundView::IsPast(const CAaBox& box) {
    return CMap::DrawsNewer() && NearestSquared(box) > World::farClip * World::farClip;
}

bool RoundView::IsPast(const C3Vector& centre, float radius) {
    const C3Vector& eye = CWorldScene::s_activeWorldView;
    const float reach = World::farClip + radius;
    const float x = centre.x - eye.x;
    const float y = centre.y - eye.y;
    return CMap::DrawsNewer() && x * x + y * y > reach * reach;
}

void RoundView::CullCorners(const CRect& rect) {
    Find(rect, true, s_main);
}

void RoundView::DrawCorners() {
    Draw(s_main, CoarseGroundDraw::Main());
    // They are of this view alone: the next may be culled without its outside.
    s_main.things.areas.clear();
    s_main.things.buildings.clear();
}

void RoundView::DrawCorners(const CRect& part, const CoarseGroundDraw::View& nearer) {
    static Corners s_other;
    Find(part, false, s_other);
    Draw(s_other, nearer);
}
