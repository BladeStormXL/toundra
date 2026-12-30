#pragma once

#include "engine/math/C44Matrix.h"
#include "engine/math/geometry/CBoundingBox.h"

/**
 * The part of the view past the far end of its projection, while an object of this class lives: the device has the projection of
 * CWorldScene::BuildHorizonProjection, and its own narrow range of the depth buffer behind all of the world and in front of the sky.
 *
 * The passes over the screen know nothing of what is drawn here: their picture of the depth is made before, and holds its far value there. The
 * depth buffer does hold it, so that neither the sky nor the rays of the sun come through a mountain.
 */
class HorizonPart {
    public:
    HorizonPart();
    ~HorizonPart();

    HorizonPart(const HorizonPart&) = delete;
    HorizonPart& operator=(const HorizonPart&) = delete;

    private:
    C44Matrix m_projection;
    CBoundingBox m_viewport;
};
