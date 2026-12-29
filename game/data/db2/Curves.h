#pragma once

#include <cstdint>

/**
 * The curves of the newer files (CurveRow), read by the number of the curve. Only the ones made of straight lines are
 * followed. The table keeps the curves something of the client follows: KeepFollowedCurves in Tables.cpp.
 */
namespace Curves {

/** Whether the client can follow this curve. */
bool IsPlayable(uint32_t curveId);
/** Its height; before its first point and after its last, that of the point. 1 when it has no point. */
float At(uint32_t curveId, float at);

} // namespace Curves
