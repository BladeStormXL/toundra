#pragma once

// The programs of the particles of the newer models that bend nothing (Bending.h has those that do): a texture times a colour, or
// three textures and a colour. Nothing here knows a graphics device.
//
// The entries are those with the list of fogs and the full light. Which entries the newer clients take for an emitter is not known.

#include "engine/graphics/device/modern-programs/Frame.h"

namespace ModernPrograms {

/**
 * The two programs of a draw of particles.
 *
 * @param softEdge  what is blended fades out where it comes near what is behind it
 * @param cutOut    a pixel is drawn or left out by its alpha
 */
ProgramPair ParticlePrograms(bool threeTextures, bool softEdge, bool cutOut);

} // namespace ModernPrograms
