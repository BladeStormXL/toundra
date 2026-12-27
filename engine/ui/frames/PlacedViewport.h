#pragma once

#include "engine/math/geometry/CRect.h"

/**
 * The viewport of a model or a map that animations of an extension grow or move. The stock call brings its sides into the screen,
 * which squeezes the picture, and does nothing at all when none of it is there.
 */
namespace PlacedViewport {
    /** @param screen  in parts of the screen, 0 to 1, or outside of them */
    bool IsSeen(const CRect& screen);
    /** Cut at the sides of the screen, for one that is seen. One too large for the graphics card is squeezed as in the stock interface. */
    void Set(const CRect& screen);
}
