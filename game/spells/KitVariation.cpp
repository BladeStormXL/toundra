#include "game/spells/KitVariation.h"
#include <cmath>
#include "engine/math/crandom.h"
#include "game/data/db2/SpellVisualRows.h"

// See KitVariation.h.

namespace {

float Draw(float value, float variation) {
    return variation != 0.0f && std::isfinite(variation) ? value + variation * CRandom::sfloat_(g_rndSeed) : value;
}

} // namespace

KitVariation::Placement KitVariation::DrawPlacement(const SpellVisualKitModelAttachRow& attach) {
    Placement placement;
    placement.offset.x = Draw(attach.offset[0], attach.offsetVariation[0]);
    placement.offset.y = Draw(attach.offset[1], attach.offsetVariation[1]);
    placement.offset.z = Draw(attach.offset[2], attach.offsetVariation[2]);
    placement.yaw = Draw(attach.yaw, attach.yawVariation);
    placement.pitch = Draw(attach.pitch, attach.pitchVariation);
    placement.roll = Draw(attach.roll, attach.rollVariation);
    placement.scale = Draw(attach.scale, attach.scaleVariation);

    // A size drawn down to nothing is no size: the row's own stays.
    if (!(placement.scale > 0.0f)) {
        placement.scale = attach.scale;
    }

    return placement;
}

uint32_t KitVariation::DrawDelay(const SpellVisualKitRow& kit) {
    return kit.delayMax > kit.delayMin ? kit.delayMin + CRandom::dice_(kit.delayMax - kit.delayMin + 1, g_rndSeed) : kit.delayMin;
}
