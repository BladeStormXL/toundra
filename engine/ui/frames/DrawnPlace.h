#pragma once

#include "engine/math/C2Vector.h"
#include "engine/math/C3Vector.h"
#include "engine/math/geometry/CRect.h"

struct Placing;

/**
 * Where a frame and all it holds are drawn while animations of an extension grow, turn or move it: x to the right and y up in the
 * layout are drawn at x * right + y * up + origin. The layout itself does not change.
 */
struct DrawnPlace {
    C2Vector right = C2Vector(1.0f, 0.0f);
    C2Vector up = C2Vector(0.0f, 1.0f);
    C2Vector origin = C2Vector(0.0f, 0.0f);

    DrawnPlace() = default;
    DrawnPlace(const C2Vector& right, const C2Vector& up, const C2Vector& origin) : right(right), up(up), origin(origin) {}
    /** @param rect  what @p placing is about, in the layout */
    DrawnPlace(const Placing& placing, const CRect& rect);

    /** All is drawn where the layout has it. */
    bool IsAtRest() const;
    /** Sides stay upright and nothing is mirrored. */
    bool IsUpright() const { return right.y == 0.0f && up.x == 0.0f && right.x > 0.0f && up.y > 0.0f; }
    C2Vector Of(float x, float y) const { return C2Vector(x * right.x + y * up.x + origin.x, x * right.y + y * up.y + origin.y); }
    C3Vector Of(const C3Vector& place) const;
    /** What lies in something that is placed: first @p inner, then this. */
    DrawnPlace After(const DrawnPlace& inner) const;
    /** The same place of the middle of the rectangle and the same size, without the turn: for what cannot be drawn turned. */
    DrawnPlace Upright(const CRect& rect) const;
    /** A rectangle in a place without a turn, side for side: one whose sides are the wrong way round stays so, and is not drawn. */
    CRect OfUpright(const CRect& rect) const;
    bool operator==(const DrawnPlace& other) const;
};
