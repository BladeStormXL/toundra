#pragma once

#include <cstdint>
#include <span>

struct CurvePointRow;

/**
 * The curves of the newer files (CurveRow), read by the number of the curve. Only the ones made of straight lines are
 * followed. The table keeps the curves another row names: KeepNamedCurves in Tables.cpp.
 */
namespace Curves {

/** The points of a curve, in their order. They hold until the program ends, as the rows of a table do. */
using Points = std::span<const CurvePointRow* const>;

/** The points of a curve the client can follow, none for another: found once by who reads the curve many times a frame. */
Points Playable(uint32_t curveId);
/** Whether the client can follow this curve. */
bool IsPlayable(uint32_t curveId);
/** Its height; before its first point and after its last, that of the point. 1 when it has no point. */
float At(uint32_t curveId, float at);
float At(Points points, float at);

} // namespace Curves
