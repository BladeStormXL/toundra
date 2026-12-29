#include "game/data/db2/Curves.h"
#include <algorithm>
#include <cmath>
#include <span>
#include <tuple>
#include <vector>
#include "game/data/Tables.h"
#include "game/data/db2/CameraEffectRows.h"

namespace {

/// The points in the order of their curves.
struct Points {
    const CurvePointRow* madeFor = nullptr; // the rows the list was made from
    std::vector<const CurvePointRow*> points;
};

std::span<const CurvePointRow* const> PointsOf(uint32_t curveId) {
    static Points s_points;
    const std::span<const CurvePointRow> rows = g_table<CurvePointRow>.NewerRows();

    if (s_points.madeFor != rows.data()) {
        s_points = Points();
        s_points.madeFor = rows.data();

        for (const CurvePointRow& point : rows) {
            s_points.points.push_back(&point);
        }

        std::ranges::sort(s_points.points, {}, [](const CurvePointRow* point) { return std::tuple(point->curveId, point->orderIndex, point->id); });
    }

    return std::ranges::equal_range(s_points.points, curveId, {}, &CurvePointRow::curveId);
}

} // namespace

bool Curves::IsPlayable(uint32_t curveId) {
    const CurveRow* curve = g_table<CurveRow>.Find(curveId);
    const std::span<const CurvePointRow* const> points = PointsOf(curveId);
    return curve && curve->type == CurveRow::TYPE_LINEAR && !points.empty() && std::ranges::all_of(points, [](const CurvePointRow* point) { return std::isfinite(point->position[0]) && std::isfinite(point->position[1]); });
}

float Curves::At(uint32_t curveId, float at) {
    const std::span<const CurvePointRow* const> points = PointsOf(curveId);

    if (points.empty()) {
        return 1.0f;
    }

    if (at <= points.front()->position[0]) {
        return points.front()->position[1];
    }

    for (size_t next = 1; next < points.size(); next++) {
        const float (&from)[2] = points[next - 1]->position;
        const float (&to)[2] = points[next]->position;

        if (at < to[0]) {
            return from[1] + (to[1] - from[1]) * (at - from[0]) / (to[0] - from[0]);
        }
    }

    return points.back()->position[1];
}
