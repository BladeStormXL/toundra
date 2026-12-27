#pragma once

#include <array>
#include <cstdint>
#include <span>
#include "engine/graphics/device/modern-programs/Interface.h"
#include "engine/math/C2Vector.h"
#include "engine/math/C3Vector.h"
#include "engine/math/CImVector.h"

class CGxTex;

/** A corner of a shape of the interface. */
struct InterfaceVertex {
    /// In the space of the plain draws of the interface: the view and the projection the device has now bring it to the screen.
    C3Vector place;
    /// As the interface keeps it. It is multiplied with the picture.
    CImVector colour;
    /// Where the place falls on the picture, then on each mask: 0 and 1 are the sides, y down. The program reads those of the picture and
    /// of as many masks as the look has.
    std::array<C2Vector, 1 + ModernPrograms::MAX_INTERFACE_MASKS> coordinates;
};

enum class InterfaceBlend : uint32_t {
    /// Laid over what is there, by its alpha.
    Over,
    /// Added to it, by its alpha.
    Added,
};

/** One draw. It is read during the call alone. The caller holds a reference to each texture for as long: filling one may give others back. */
struct InterfaceDraw {
    /// Borders and drawn sizes in texels of the whole texture (CGxTex::m_width), also while the card has only its smaller levels. Soft edges and
    /// their sides in the units of InterfaceVertex::place.
    ModernPrograms::InterfaceLook look;
    CGxTex* picture = nullptr;
    /// The first InterfaceLook::masks of them count, and none of these is null.
    std::array<CGxTex*, ModernPrograms::MAX_INTERFACE_MASKS> masks = {};
    InterfaceBlend blend = InterfaceBlend::Over;
    std::span<const InterfaceVertex> vertices;
    /// Three a triangle, whichever side it shows.
    std::span<const uint16_t> indices;
};

/**
 * Draws the shapes of the interface that ask for more than a plain texture, with the programs of the player's files
 * (modern-programs/Interface.h): masks, a sweep, an amount of grey, soft edges, borders that keep their size.
 *
 * It never waits, and has nothing of its own for a player without the files: when it does not draw, the caller draws the plain way. On the
 * main thread, outside of jobs.
 */
class InterfaceRenderer {
    public:
    /// Whether the player's files have the programs, for every number of masks. False until they are ready. It asks for them.
    virtual bool HasPrograms() = 0;
    /**
     * Whether Draw would draw it into the targets of now: the look is not a plain one (IsPlainInterfaceLook), and the programs, the pipeline
     * and the pictures are there. It asks for what is missing.
     */
    virtual bool CanDraw(const InterfaceDraw& draw) = 0;
    /**
     * Draws now, after what was drawn before and under what comes next, in the viewport and the scissor of the device, without depth. The states
     * the next draw finds are those it would have found.
     *
     * Draws in a row with the same look and textures share their numbers. A submission holds 1024 sets of them, and CanDraw does not count them.
     *
     * @return false when nothing was drawn: CanDraw says no, there was no memory, or the submission has all the sets it can hold
     */
    virtual bool Draw(const InterfaceDraw& draw) = 0;

    protected:
    ~InterfaceRenderer() = default;
};
