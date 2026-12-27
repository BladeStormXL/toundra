#pragma once

#include <array>
#include "engine/graphics/device/modern-programs/Interface.h"
#include "engine/math/C2Vector.h"
#include "engine/math/C3Vector.h"

class CGxTex;
class CSimpleTexture;
struct DrawnPlace;

/** Where each place of the interface falls on the picture of a mask. A mask keeps its corners in line, turned or animated. */
struct MaskPlane {
    C3Vector origin;
    C2Vector first;
    /** What one length of the layout to the right and one up add. */
    C2Vector right;
    C2Vector up;

    C2Vector Of(const C3Vector& place) const;
};

/** A texture as the newer program of the interface draws it: the numbers, and what goes with its masks. */
struct TextureLook {
    /** Settled: equal looks have equal bytes. */
    ModernPrograms::InterfaceLook look;
    std::array<CGxTex*, ModernPrograms::MAX_INTERFACE_MASKS> masks = {};
    std::array<MaskPlane, ModernPrograms::MAX_INTERFACE_MASKS> planes;
    /** The program cuts the slices of the picture too: they are too many to be laid piece by piece. */
    bool isWhole = false;

    /**
     * Reads the masks and the effect of the texture as they are now. A mask that is hidden, or whose file is not read yet,
     * does nothing.
     *
     * @param pixels  the pixels in one length of the layout
     * @param place   where its frame is drawn. The planes stay for places of the layout, before that.
     * @return false when a plain draw gives the same
     */
    bool Read(CSimpleTexture& texture, float pixels, const DrawnPlace& place);
};
