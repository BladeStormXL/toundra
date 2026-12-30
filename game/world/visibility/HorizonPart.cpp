#include "game/world/visibility/HorizonPart.h"

#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/Gx.h"
#include "game/world/World.h"

namespace {

/// Behind RoundView. Buildings stand here too: with this share of the depth a step is less than a tenth of a yard at 10,000 yards.
constexpr float MIN_Z = 0.953125f;
/// The sky starts there.
constexpr float MAX_Z = 0.9990234375f;

} // namespace

HorizonPart::HorizonPart() : m_projection(g_theGxDevicePtr->m_projection), m_viewport(g_theGxDevicePtr->m_viewport) {
    C44Matrix projection;
    CWorldScene::BuildHorizonProjection(&projection);
    g_theGxDevicePtr->XformSetProjection(projection);
    GxXformSetViewport(this->m_viewport.x.l, this->m_viewport.x.h, this->m_viewport.y.l, this->m_viewport.y.h, MIN_Z, MAX_Z);
}

HorizonPart::~HorizonPart() {
    GxXformSetViewport(this->m_viewport.x.l, this->m_viewport.x.h, this->m_viewport.y.l, this->m_viewport.y.h, this->m_viewport.z.l, this->m_viewport.z.h);
    g_theGxDevicePtr->XformSetProjection(this->m_projection);
}
