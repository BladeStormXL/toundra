#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/math/C2Vector.h"
#include "engine/math/C3Vector.h"
#include "engine/math/CImVector.h"
#include "engine/math/geometry/CRect.h"

/**
 * Cuts the shapes of the interface to a rectangle. The colour and the texture coordinates of a new corner lie on the side
 * it was cut from, so what stays looks as it did in the whole shape.
 */
namespace ShapeCut {
    /** The texture coordinates of one corner. A shape with more textures only needs a larger number here. */
    constexpr std::size_t COORDINATE_SETS = 1;

    /** A triangle grows by one corner at most with each edge. */
    constexpr std::size_t MOST_CORNERS = 3 + 4;

    struct Corner {
        C3Vector place;
        CImVector color;
        std::array<C2Vector, COORDINATE_SETS> coordinates;
    };

    /** What is kept lies on the side the normal points to: normal . place + offset >= 0. */
    struct Edge {
        C2Vector normal;
        float offset;
    };

    using Edges = std::array<Edge, 4>;

    enum class Side : uint8_t {
        Inside,
        Outside,
        Across,
    };

    struct Polygon {
        std::array<Corner, MOST_CORNERS> corners;
        uint32_t count = 0;
    };

    Edges EdgesOf(const CRect& rect);

    /** Where the places lie. A shape that passes an edge by less than the layout can tell apart is inside. */
    Side Compare(const Edges& edges, std::span<const C3Vector> places);

    /** The part of a triangle within the edges, as a fan around its first corner. No corner when nothing is left. */
    Polygon CutTriangle(const Edges& edges, const std::array<Corner, 3>& triangle);
}
