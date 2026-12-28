#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <vector>
#include "engine/graphics/device/vulkan/Buildings.h"
#include "engine/graphics/device/vulkan/Frames.h"

namespace GxVk {

/**
 * What the models of a window are drawn with in place of the scene the buildings make ready for the world (SceneOfPicture): the view and the
 * projection of the window, its own lamps, and neither sun maps nor anything else a pass of the world gives. It needs no world.
 *
 * The blocks of each scene are in the mapped memory of the submission, so that no window writes what the draws of another read, however many
 * there are. The programs find the lamps by a binding, so there are only so many lists of them: one is shared by all scenes with the same
 * lamps in the view, from frame to frame too, and written again once no draw reads it. The scenes without lamps share an empty one.
 */
class WindowScenes {
    public:
    /// All of them are in the one cell a list has.
    static constexpr uint32_t MOST_LAMPS = ModernPrograms::LAMPS_IN_A_CELL;
    /// How many windows may have lamps of their own at a time, the submissions under way included.
    static constexpr uint32_t LISTS = 16;

    ~WindowScenes() { this->Destroy(); }

    void Create(Context& context, Frames& frames);
    /// The card is done with everything.
    void Destroy();

    /**
     * Makes the scene of a window ready for the draws of this submission.
     *
     * @param frame  its view, with the projection, the slots and the samplers of this device
     * @param ways   those of the world: the programs that read sun maps are told that there are none
     * @param fogs   whether the player wants the fogs: for the particles, which read the quality of their scene
     * @param lamps  the first MOST_LAMPS are taken. Where all lists are in use the scene is made without
     * @return good until the next call; null without memory
     */
    const SceneOfPicture* Make(const ModernPrograms::SceneFrame& frame, const ModernPrograms::SceneWays& ways, std::span<const ModernPrograms::Lamp> lamps = {}, bool fogs = true);

    private:
    /** The lamps of a window: a part of m_lamps, and a cell with their numbers. */
    struct List {
        /// As the card has them.
        std::vector<std::byte> lamps;
        VkBufferView cell = VK_NULL_HANDLE;
        /// The last submission that reads it.
        uint64_t usedIn = 0;
    };

    bool MakeLists();
    /// @return null when all are in use
    const List* FindList(const ModernPrograms::SceneFrame& frame, std::span<const ModernPrograms::Lamp> lamps);

    Context* m_context = nullptr;
    Frames* m_frames = nullptr;
    /// MOST_LAMPS for each list.
    Buffer m_lamps;
    /// One for each list, then one that names no lamp.
    Buffer m_cells;
    VkBufferView m_emptyCell = VK_NULL_HANDLE;
    std::array<List, LISTS> m_lists;
    bool m_saidShort = false;
    SceneOfPicture m_scene;
};

} // namespace GxVk
