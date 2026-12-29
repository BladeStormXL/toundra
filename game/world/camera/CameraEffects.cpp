#include "game/world/camera/CameraEffects.h"
#include <algorithm>
#include <cmath>
#include <tuple>
#include <vector>
#include "engine/platform/TimeManager.h"
#include "game/data/Tables.h"
#include "game/data/db2/CameraEffectRows.h"
#include "game/data/db2/Curves.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/ui/framework/WorldFrame.h"
#include "game/world/camera/Camera.h"

// See CameraEffects.h.

namespace {

/// The parts in the order of their effects.
struct Lists {
    const CameraEffectEntryRow* madeFor = nullptr; // the rows the lists were made from
    std::vector<const CameraEffectEntryRow*> parts;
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

        std::ranges::sort(s_lists.parts, {}, [](const CameraEffectEntryRow* part) { return std::tuple(part->effectId, part->orderIndex, part->id); });
    }

    return s_lists;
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
    return !part.amplitudeCurveId || Curves::IsPlayable(part.amplitudeCurveId);
}

float CameraEffects::CurveAt(const CameraEffectEntryRow& part, float share) {
    return Curves::At(part.amplitudeCurveId, share);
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
