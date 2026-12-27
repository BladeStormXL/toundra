#pragma once

#include <cstdint>
#include <span>

class C44Matrix;
class CM2Scene;
struct M2Element;

/**
 * Draws the ribbons of the newer files with the ribbon programs of the player's files (FileRibbonRenderer.h). The emitters are those of
 * the game, which move them as they move the ribbons of a stock file. What cannot be drawn this way is left to the programs of the
 * game, which put the first texture of the ribbon on it. What is on its way is not drawn: that texture may be the mask of the others.
 * The ribbons of the stock files are never drawn here.
 *
 * The ribbons of a pass are prepared at once, before any is drawn, and each is drawn at the place of its element.
 *
 * Only for the main thread.
 */
namespace ModelFileRibbons {
    /**
     * Prepares the ribbons of a pass that is about to be drawn, and forgets the pass before.
     *
     * @param toView  the view of the scene, before the draws of the models replace it
     * @param order   the places of the elements of the pass, in the order they are drawn
     * @return the number of the pass, for Draw
     */
    uint32_t Write(const CM2Scene& scene, const C44Matrix& toView, std::span<const M2Element> elements, std::span<const uint32_t> order);

    /**
     * Draws the ribbon of an element of a pass.
     *
     * @param index  in the order
     * @return false for one that is left to the programs of the game: the states of the device are as they were. True too for one whose
     * textures, programs or pipeline are on their way, of which nothing shows
     */
    bool Draw(uint32_t pass, uint32_t index);
} // namespace ModelFileRibbons
