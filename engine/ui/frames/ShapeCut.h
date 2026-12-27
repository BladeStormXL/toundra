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
    /** The texture coordinates of a corner: those of a plain shape, and those of one with up to three masks. */
    constexpr std::size_t PLAIN_SETS = 1;
    constexpr std::size_t MASKED_SETS = 4;

    /** A triangle grows by one corner at most with each edge. */
    constexpr std::size_t MOST_CORNERS = 3 + 4;

    template <std::size_t SETS>
    struct Corner {
        C3Vector place;
        CImVector color;
        std::array<C2Vector, SETS> coordinates;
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

    template <std::size_t SETS>
    struct Polygon {
        std::array<Corner<SETS>, MOST_CORNERS> corners;
        uint32_t count = 0;
    };

    Edges EdgesOf(const CRect& rect);
    /** Those of a rectangle that was turned or slanted, by its corners in a row. Nothing is inside one without an area. */
    Edges EdgesOf(const std::array<C2Vector, 4>& corners);

    /** Where the places lie. A shape that passes an edge by less than the layout can tell apart is inside. */
    Side Compare(const Edges& edges, std::span<const C3Vector> places);

    /** The part of a triangle within the edges, as a fan around its first corner. No corner when nothing is left. */
    template <std::size_t SETS>
    Polygon<SETS> CutTriangle(const Edges& edges, const std::array<Corner<SETS>, 3>& triangle);

    extern template Polygon<PLAIN_SETS> CutTriangle(const Edges& edges, const std::array<Corner<PLAIN_SETS>, 3>& triangle);
    extern template Polygon<MASKED_SETS> CutTriangle(const Edges& edges, const std::array<Corner<MASKED_SETS>, 3>& triangle);
}
