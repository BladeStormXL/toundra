#include "engine/ui/frames/ShapeCut.h"
#include <cmath>

namespace {
    // The layout takes two rectangles that differ by less than half of this for the same one.
    constexpr float SAME_PLACE = 0.00002f;

    float Distance(const ShapeCut::Edge& edge, const C3Vector& place) {
        return edge.normal.x * place.x + edge.normal.y * place.y + edge.offset;
    }

    float Between(float from, float to, float part) {
        return from + (to - from) * part;
    }

    uint8_t Between(uint8_t from, uint8_t to, float part) {
        return static_cast<uint8_t>(std::lround(Between(static_cast<float>(from), static_cast<float>(to), part)));
    }

    template <std::size_t SETS>
    ShapeCut::Corner<SETS> Between(const ShapeCut::Corner<SETS>& from, const ShapeCut::Corner<SETS>& to, float part) {
        ShapeCut::Corner<SETS> corner;
        corner.place = C3Vector(Between(from.place.x, to.place.x, part), Between(from.place.y, to.place.y, part), Between(from.place.z, to.place.z, part));
        corner.color = CImVector(Between(from.color.b, to.color.b, part), Between(from.color.g, to.color.g, part), Between(from.color.r, to.color.r, part), Between(from.color.a, to.color.a, part));

        for (std::size_t set = 0; set < SETS; set++) {
            corner.coordinates[set] = C2Vector(Between(from.coordinates[set].x, to.coordinates[set].x, part), Between(from.coordinates[set].y, to.coordinates[set].y, part));
        }

        return corner;
    }
}

ShapeCut::Edges ShapeCut::EdgesOf(const CRect& rect) {
    return { {
        { C2Vector(1.0f, 0.0f), -rect.minX },
        { C2Vector(-1.0f, 0.0f), rect.maxX },
        { C2Vector(0.0f, 1.0f), -rect.minY },
        { C2Vector(0.0f, -1.0f), rect.maxY },
    } };
}

ShapeCut::Edges ShapeCut::EdgesOf(const std::array<C2Vector, 4>& corners) {
    const C2Vector middle((corners[0].x + corners[2].x) * 0.5f, (corners[0].y + corners[2].y) * 0.5f);
    Edges edges;

    for (std::size_t i = 0; i < edges.size(); i++) {
        const C2Vector& from = corners[i];
        const C2Vector& to = corners[(i + 1) % corners.size()];
        const float length = std::hypot(to.x - from.x, to.y - from.y);

        if (!(length > 0.0f)) {
            edges.fill({ C2Vector(0.0f, 0.0f), -1.0f });
            return edges;
        }

        C2Vector normal((from.y - to.y) / length, (to.x - from.x) / length);

        if ((middle.x - from.x) * normal.x + (middle.y - from.y) * normal.y < 0.0f) {
            normal = C2Vector(-normal.x, -normal.y);
        }

        edges[i] = { normal, -(from.x * normal.x + from.y * normal.y) };
    }

    return edges;
}

ShapeCut::Side ShapeCut::Compare(const Edges& edges, std::span<const C3Vector> places) {
    Side side = Side::Inside;

    for (const Edge& edge : edges) {
        std::size_t outside = 0;
        bool isAcross = false;

        for (const C3Vector& place : places) {
            const float distance = Distance(edge, place);
            outside += distance <= 0.0f;
            isAcross |= distance < -SAME_PLACE;
        }

        if (outside == places.size()) {
            return Side::Outside;
        }

        if (isAcross) {
            side = Side::Across;
        }
    }

    return side;
}

template <std::size_t SETS>
ShapeCut::Polygon<SETS> ShapeCut::CutTriangle(const Edges& edges, const std::array<Corner<SETS>, 3>& triangle) {
    Polygon<SETS> kept;
    kept.count = 3;
    kept.corners[0] = triangle[0];
    kept.corners[1] = triangle[1];
    kept.corners[2] = triangle[2];

    for (const Edge& edge : edges) {
        const Polygon<SETS> whole = kept;
        kept.count = 0;

        for (uint32_t i = 0; i < whole.count; i++) {
            const Corner<SETS>& from = whole.corners[i];
            const Corner<SETS>& to = whole.corners[(i + 1) % whole.count];
            const float fromDistance = Distance(edge, from.place);
            const float toDistance = Distance(edge, to.place);

            if (fromDistance >= 0.0f) {
                kept.corners[kept.count++] = from;
            }

            // Always from the kept corner to the other one: two triangles that share a side get the same new corner.
            if (fromDistance > 0.0f && toDistance < 0.0f) {
                kept.corners[kept.count++] = Between(from, to, fromDistance / (fromDistance - toDistance));
            } else if (fromDistance < 0.0f && toDistance > 0.0f) {
                kept.corners[kept.count++] = Between(to, from, toDistance / (toDistance - fromDistance));
            }
        }

        if (kept.count < 3) {
            kept.count = 0;
            break;
        }
    }

    return kept;
}

template ShapeCut::Polygon<ShapeCut::PLAIN_SETS> ShapeCut::CutTriangle(const Edges& edges, const std::array<Corner<PLAIN_SETS>, 3>& triangle);
template ShapeCut::Polygon<ShapeCut::MASKED_SETS> ShapeCut::CutTriangle(const Edges& edges, const std::array<Corner<MASKED_SETS>, 3>& triangle);
