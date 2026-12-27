#pragma once

#include <cstdint>
#include <span>
#include <vector>
#include "engine/math/C3Vector.h"

class C44Matrix;
class CChunkLiquid;

namespace Liquid {
class CMeshGeomFactory;
class CRenderer;
class ISheet;
}

/** A sheet of water that reflects what stands around it: where it is in the world. */
struct ReflectingSheet {
    C3Vector lowest;
    C3Vector highest;
};

/**
 * Has the water of the maps of CMap::DrawsNewer drawn with the programs of the player's files (WaterRenderer.h): the rivers, the lakes
 * and the seas, on the ground and in the open groups of buildings, whose row of the newer LiquidType says it is that water. All other
 * liquids stay with their materials (Liquid.h), and so does a sheet that is not ready, or that is seen from under it: nothing waits,
 * and nothing is missing.
 *
 * It takes the colours of the light tables from the day and night code, and the light and the fogs of the view from ViewFrame.
 *
 * They are choices of the player, read each frame: modernWater (0 for the water of the game), waterDetail, reflectionMode, rippleDetail,
 * refraction, modernWaterBelow and modernWaves. On the main thread.
 */
namespace WaterDraw {

/** Once, with the other settings of the world. */
void Register();

/// Whether the newer tables say a liquid of the files is water of these programs, whether or not they can draw it now.
bool IsWater(uint32_t type);

/**
 * What draws the liquids of a batch in the place of their material, whatever the settings say now.
 *
 * @param liquids  of one liquid of the files. They stay as long as what is returned
 * @return null where the tables have no such water: its material draws it always
 */
Liquid::ISheet* MakeSheet(std::span<CChunkLiquid* const> liquids);

/**
 * The same for the liquid of a group of a building. The programs light it with the sun: it is for a group that the sun lights.
 *
 * @param type     its row of LiquidType
 * @param surface  stays as long as what is returned
 * @param place    from the space of the building to the world
 */
Liquid::ISheet* MakeSheet(uint32_t type, const Liquid::CMeshGeomFactory& surface, const C44Matrix& place);

/**
 * Adds the queued sheets of the ground that reflect, each a surface the scene may be drawn a second time for (MirrorDraw.h); none where the
 * settings of the player have no use for that picture. Those of buildings are queued later: they take the picture, and no picture is drawn
 * for them alone.
 */
void FindReflecting(Liquid::CRenderer& renderer, std::vector<ReflectingSheet>& sheets);

/**
 * For a view with a lit fog over the screen (ScreenFogDraw.h), right before that fog is drawn: makes the liquids that are queued ready and
 * copies what is seen through them. Draw then gives them the fog at their own depth, and what is under them has it once. The queue stays as
 * it is.
 */
void CopyBeforeFog(Liquid::CRenderer& renderer);

/// Draws what it can of the blended liquids that are queued, and takes them out of the queue. Before CRenderer::Flush.
void Draw(Liquid::CRenderer& renderer);

/// Gives the pictures of the liquids back. Once no sheet is left.
void Close();

} // namespace WaterDraw
