#pragma once

#include <span>
#include "engine/graphics/device/OutlineRenderer.h"

class CM2Model;

/**
 * Lines around models: the one place that takes a list of them, whoever made it. What is not in the list costs nothing.
 *
 * On the main thread, outside of jobs.
 */
namespace ModelOutlines {

struct Line {
    /// With all that hangs on it, but for the passengers it carries. One that is not drawn in this frame has no line.
    CM2Model* model = nullptr;
    /// As it is shown, 0 to 1.
    ModernPrograms::Vector3 colour;
    /// 0 to 1.
    float strength = 1.0f;
    OutlineWay way = OutlineWay::Around;
};

/**
 * Draws them over the world, by the projection and the viewport of now, which are to be those the world was drawn with: OutlineRenderer::Draw
 * says when.
 *
 * @param lines  the first MAX_OUTLINES of those that are drawn. The later ones are written over the earlier ones where both are seen
 * @param sortsByDepth  OutlineView::sortsByDepth
 * @return false when nothing was drawn: there is no line, or the programs of the player's files are missing or on their way
 */
bool Draw(std::span<const Line> lines, bool sortsByDepth);

} // namespace ModelOutlines
