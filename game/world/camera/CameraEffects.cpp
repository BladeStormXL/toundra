#include "game/world/camera/CameraEffects.h"
#include <algorithm>
#include <cmath>
#include <span>
#include <tuple>
#include <vector>
#include "engine/platform/TimeManager.h"
#include "game/data/Tables.h"
#include "game/data/db2/CameraEffectRows.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/ui/framework/WorldFrame.h"
#include "game/world/camera/Camera.h"

// See CameraEffects.h.

namespace {

/// The parts by effect and the points by curve, each in their order.
struct Lists {
    const CameraEffectEntryRow* madeFor = nullptr; // the rows the lists were made from
    std::vector<const CameraEffectEntryRow*> parts;
    std::vector<const CurvePointRow*> points;
};

const Lists& TheLists() {
    static Lists s_lists;
    const CameraEffectEntryRow* rows = g_table<CameraEffectEntryRow>.Rows().data();

    if (s_lists.madeFor != rows) {
        s_lists = Lists();
        s_lists.madeFor = rows;

        for (const CameraEffectEntryRow& part : g_table<CameraEffectEntryRow>.Rows()) {
            s_lists.parts.push_back(&part);
        }

        for (const CurvePointRow& point : g_table<CurvePointRow>.Rows()) {
            s_lists.points.push_back(&point);
        }

        std::ranges::sort(s_lists.parts, {}, [](const CameraEffectEntryRow* part) { return std::tuple(part->effectId, part->orderIndex, part->id); });
        std::ranges::sort(s_lists.points, {}, [](const CurvePointRow* point) { return std::tuple(point->curveId, point->orderIndex, point->id); });
    }

    return s_lists;
}

std::span<const CurvePointRow* const> PointsOf(uint32_t curveId) {
    return std::ranges::equal_range(TheLists().points, curveId, {}, &CurvePointRow::curveId);
}

/// The height of a curve of straight lines; before its first point and after its last, that of the point.
float HeightOf(std::span<const CurvePointRow* const> points, float at) {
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

/// Whether the part is a shake along one axis whose every number is understood, and which ends.
bool IsShake(const CameraEffectEntryRow& part) {
    return CameraEffects::HasNumbers(part) && part.type == CameraEffectEntryRow::TYPE_MOVE && part.movement == CameraEffectEntryRow::MOVEMENT_SINE && part.attenuation == CameraEffectEntryRow::ATTENUATION_LINEAR && !part.flags
        && part.direction >= CameraEffectEntryRow::DIRECTION_FORWARD && part.direction <= CameraEffectEntryRow::DIRECTION_UP && part.amplitude > 0.0f && part.duration > 0.0f && part.radiusMax > part.radiusMin
        && CameraEffects::HasPlayableCurve(part);
}

} // namespace

bool CameraEffects::HasNumbers(const CameraEffectEntryRow& part) {
    const float numbers[] = { part.duration, part.delay, part.phase, part.amplitude, part.frequency, part.radiusMin, part.radiusMax };
    return std::ranges::all_of(numbers, [](float number) { return std::isfinite(number); });
}

bool CameraEffects::HasPlayableCurve(const CameraEffectEntryRow& part) {
    if (!part.amplitudeCurveId) {
        return true;
    }

    const CurveRow* curve = g_table<CurveRow>.Find(part.amplitudeCurveId);
    const std::span<const CurvePointRow* const> points = PointsOf(part.amplitudeCurveId);
    return curve && curve->type == CurveRow::TYPE_LINEAR && !points.empty() && std::ranges::all_of(points, [](const CurvePointRow* point) { return std::isfinite(point->position[0]) && std::isfinite(point->position[1]); });
}

float CameraEffects::CurveAt(const CameraEffectEntryRow& part, float share) {
    const std::span<const CurvePointRow* const> points = PointsOf(part.amplitudeCurveId);
    return points.empty() ? 1.0f : HeightOf(points, share);
}

float CameraEffects::ReachAt(const CameraEffectEntryRow& part, float distance) {
    return std::clamp((part.radiusMax - distance) / (part.radiusMax - part.radiusMin), 0.0f, 1.0f);
}

CameraEffects::Played CameraEffects::Play(uint32_t effectId, const C3Vector& place, WOWGUID caster) {
    Played played;
    const CameraEffectRow* effect = g_table<CameraEffectRow>.Find(effectId);
    played.known = effect != nullptr;
    played.ofOther = effect && (effect->flags & CameraEffectRow::FLAG_CASTER_ONLY) && (!caster || caster != ClntObjMgrGetActivePlayer());
    CGCamera* camera = CGWorldFrame::GetActive() ? CGWorldFrame::GetActiveCamera() : nullptr;

    if (!played.known || played.ofOther || !camera) {
        return played;
    }

    for (const CameraEffectEntryRow* part : std::ranges::equal_range(TheLists().parts, effectId, {}, &CameraEffectEntryRow::effectId)) {
        if (IsShake(*part)) {
            camera->AddShake(*part, place);
            played.started++;
        } else if (CameraMotions::Plays(*part)) {
            camera->m_motions.Add(*part, place, OsGetAsyncTimeMs());
            played.started++;
        } else {
            played.leftOut++;
        }
    }

    return played;
}

CameraEffects::Now CameraEffects::At(const CameraEffectEntryRow& part, float elapsed, float distance) {
    Now now;
    const float since = elapsed - std::max(part.delay, 0.0f);

    if (since < 0.0f) {
        now.waits = true;
        return now;
    }

    if (since >= part.duration) {
        now.over = true;
        return now;
    }

    // The phase is in turns: the parts that 3.3.5 has too, all without a phase there, have 1 here at any frequency.
    now.time = part.frequency > 0.0f ? since + part.phase / part.frequency : since;
    now.reach = ReachAt(part, distance);
    now.curve = CurveAt(part, since / part.duration);
    return now;
}
