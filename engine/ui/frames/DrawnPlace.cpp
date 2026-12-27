#include "engine/ui/frames/DrawnPlace.h"
#include <algorithm>
#include <array>
#include <cmath>
#include "engine/ui/animations/AnimatedLook.h"

namespace {
    bool IsSame(const C2Vector& one, const C2Vector& other) {
        return one.x == other.x && one.y == other.y;
    }
}

DrawnPlace::DrawnPlace(const Placing& placing, const CRect& rect) : right(placing.across.x, -placing.across.y), up(-placing.down.x, placing.down.y) {
    // Written so that nothing is left of the place of the rectangle when it only moves.
    origin.x = placing.corner.x + (rect.minX - rect.minX * right.x) - rect.maxY * up.x;
    origin.y = (rect.maxY - rect.maxY * up.y) - placing.corner.y - rect.minX * right.y;
}

bool DrawnPlace::IsAtRest() const {
    return *this == DrawnPlace();
}

C3Vector DrawnPlace::Of(const C3Vector& place) const {
    const C2Vector placed = this->Of(place.x, place.y);
    return C3Vector(placed.x, placed.y, place.z);
}

DrawnPlace DrawnPlace::After(const DrawnPlace& inner) const {
    return {
        C2Vector(inner.right.x * right.x + inner.right.y * up.x, inner.right.x * right.y + inner.right.y * up.y),
        C2Vector(inner.up.x * right.x + inner.up.y * up.x, inner.up.x * right.y + inner.up.y * up.y),
        this->Of(inner.origin.x, inner.origin.y),
    };
}

DrawnPlace DrawnPlace::Upright(const CRect& rect) const {
    if (this->IsUpright()) {
        return *this;
    }

    const C2Vector middle((rect.minX + rect.maxX) * 0.5f, (rect.minY + rect.maxY) * 0.5f);
    const C2Vector placed = this->Of(middle.x, middle.y);
    const float across = std::hypot(right.x, right.y);
    const float down = std::hypot(up.x, up.y);
    return { C2Vector(across, 0.0f), C2Vector(0.0f, down), C2Vector(placed.x - middle.x * across, placed.y - middle.y * down) };
}

CRect DrawnPlace::Around(const CRect& rect) const {
    const std::array corners = { this->Of(rect.minX, rect.minY), this->Of(rect.minX, rect.maxY), this->Of(rect.maxX, rect.minY), this->Of(rect.maxX, rect.maxY) };
    const auto [left, last] = std::ranges::minmax(corners, {}, &C2Vector::x);
    const auto [bottom, top] = std::ranges::minmax(corners, {}, &C2Vector::y);
    CRect around;
    around.minX = left.x;
    around.maxX = last.x;
    around.minY = bottom.y;
    around.maxY = top.y;
    return around;
}

bool DrawnPlace::operator==(const DrawnPlace& other) const {
    return IsSame(right, other.right) && IsSame(up, other.up) && IsSame(origin, other.origin);
}
