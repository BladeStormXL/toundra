#pragma once

#include <array>
#include <cstdint>
#include <span>
#include "engine/graphics/device/modern-programs/Model.h"
#include "engine/graphics/device/modern-programs/Ribbon.h"
#include "engine/graphics/device/modern-programs/Scene.h"

/** A ribbon of a newer file. */
struct FileRibbonDraw {
    /// In FileRibbonView::pieces.
    uint32_t firstPiece = 0;
    /// In FileRibbonView::parts: its draws, which have its pieces one after the other.
    uint32_t firstPart = 0;
    uint32_t partCount = 0;
    /// Without the slots of the pictures, which the renderer finds.
    ModernPrograms::RibbonLook look;
    /// WorldRenderer::TextureWord of each texture of the look.
    std::array<uint32_t, ModernPrograms::RIBBON_MOST_TEXTURES> textures = {};
    /// By the numbers of a material.
    ModernPrograms::ModelBlend blend = ModernPrograms::ModelBlend::Blended;
    bool testsDepth = true;
    bool writesDepth = false;
    /// It is not whole: what is not blended is mixed with what is behind it by its alpha, and writes no depth. The others fade by their
    /// colours and their alphas.
    bool fades = false;
};

/** The ribbons of a pass. */
struct FileRibbonView {
    /// From the space of the pieces to view space.
    ModernPrograms::Matrix toView;
    std::span<const ModernPrograms::RibbonPiece> pieces;
    std::span<const ModernPrograms::RibbonPart> parts;
    std::span<const FileRibbonDraw> draws;
};

/** Ribbons of the last FileRibbonView. */
struct FileRibbonCounts {
    uint32_t drawn = 0;
    /// Their programs, their pipeline or a picture are on their way: nothing of them shows.
    uint32_t loading = 0;
    /// The player has no such programs, or the card refused them.
    uint32_t refused = 0;
    /// No memory, or no frame of the buildings to share.
    uint32_t notReady = 0;
};

/**
 * Draws the ribbons of the newer models with the ribbon programs of the player's files (modern-programs/Ribbon.h). It never waits: what
 * is on its way is not to be drawn yet, and the rest of what it does not draw is left to the caller. On the main thread, outside of jobs.
 */
class FileRibbonRenderer {
    public:
    /// The most draws of one pass, a ribbon being several when it is long or changes its colour: the ribbons after those are left to the caller.
    static constexpr uint32_t MOST_PARTS = 2048;

    /// False once it is known that the player has no such programs. It is asked for again now and then.
    virtual bool HasPrograms() = 0;
    /**
     * Makes the ribbons of a pass ready, before any of them is drawn. What `view` points to is read during the call alone.
     *
     * @return how many can be drawn
     */
    virtual uint32_t Prepare(const FileRibbonView& view) = 0;
    /// False for all once the frame was cut in two or draws to something else.
    virtual bool CanDraw(uint32_t draw) const = 0;
    /// Its programs, its pipeline or a picture are on their way.
    virtual bool IsLoading(uint32_t draw) const = 0;
    /// One that CanDraw says yes to. @return false when nothing was drawn
    virtual bool Draw(uint32_t draw) = 0;
    virtual FileRibbonCounts Counts() const = 0;

    protected:
    ~FileRibbonRenderer() = default;
};
