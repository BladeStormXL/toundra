#pragma once

#include <array>
#include <cstdint>
#include <span>
#include "engine/graphics/device/modern-programs/Model.h"
#include "engine/graphics/device/modern-programs/Ribbon.h"
#include "engine/graphics/device/modern-programs/Scene.h"

/** A ribbon of a newer file. */
struct FileRibbonDraw {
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
    /// Of each draw, in `pieces` and in `parts`.
    std::span<const ModernPrograms::RibbonCut> cuts;
    /// In how many steps a piece is drawn, within ModernPrograms::RIBBON_STEPS_BOUNDS.
    uint32_t steps = ModernPrograms::RIBBON_STEPS;
    /// Of a window: its own frame, as for ModelView::window, and nothing of the world is read. All edges are hard. Null in the world.
    const ModernPrograms::SceneFrame* window = nullptr;
};

/** Ribbons of the last FileRibbonView. */
struct FileRibbonCounts {
    uint32_t drawn = 0;
    /// Their programs, their pipeline or a picture are on their way: nothing of them shows.
    uint32_t loading = 0;
    /// The player has no such programs, or the card refused them.
    uint32_t refused = 0;
    /// No room, no memory, or no frame of the buildings to share: nothing of them shows.
    uint32_t notReady = 0;
};

/**
 * Draws the ribbons of the newer models with the ribbon programs of the player's files (modern-programs/Ribbon.h). It never waits: what
 * is on its way is not to be drawn yet. On the main thread, outside of jobs.
 */
class FileRibbonRenderer {
    public:
    /// The most curve blocks of a pass: a ribbon has one, a long one several. 3.4 kB each, 7 MB together.
    static constexpr uint32_t MOST_CURVES = 2048;
    /// The most draws of a pass: a ribbon is several while its colours change, 15 at most in the files seen. 1.4 kB each with the records of
    /// both stages, 11.5 MB together.
    static constexpr uint32_t MOST_PARTS = 8192;

    /// False once it is known that the player has no such programs. It is asked for again now and then.
    virtual bool HasPrograms() = 0;
    /// Without it nothing can be drawn in this pass, which is not one of a window.
    virtual bool HasFrame() const = 0;
    /**
     * Asks for the programs and the pipeline of a kind of ribbon.
     *
     * @return whether the player does not have them or the card refused them: the caller has to draw such ribbons itself
     */
    virtual bool Refuses(uint32_t textures, ModernPrograms::ModelBlend blend) = 0;
    /// For the pass that is made ready next.
    virtual ModernPrograms::RibbonRoom Room() const = 0;
    /**
     * Makes the ribbons of a pass ready, before any of them is drawn. What `view` points to is read during the call alone.
     *
     * @return how many can be drawn
     */
    virtual uint32_t Prepare(const FileRibbonView& view) = 0;
    /// False for all once the frame was cut in two or draws to something else.
    virtual bool CanDraw(uint32_t draw) const = 0;
    /// One that CanDraw says yes to. @return false when nothing was drawn
    virtual bool Draw(uint32_t draw) = 0;
    virtual FileRibbonCounts Counts() const = 0;

    protected:
    ~FileRibbonRenderer() = default;
};
