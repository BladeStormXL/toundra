#pragma once

#include "engine/graphics/device/vulkan/Buildings.h"
#include "engine/graphics/device/vulkan/Frames.h"

namespace GxVk {

/**
 * What the models of a window are drawn with in place of the scene the buildings make ready for the world (SceneOfPicture): the view and the
 * projection of the window, and neither sun maps, nor lamps, nor anything else a pass of the world gives. It needs no world.
 *
 * The blocks of each scene are in the mapped memory of the submission, so that no window writes what the draws of another read, however many
 * there are. All share one empty list of lamps.
 */
class WindowScenes {
    public:
    ~WindowScenes() { this->Destroy(); }

    void Create(Context& context, Frames& frames);
    /// The card is done with everything.
    void Destroy();

    /**
     * Makes the scene of a window ready for the draws of this submission.
     *
     * @param frame  its view, with the projection, the slots and the samplers of this device
     * @param ways   those of the world: the programs that read sun maps or lamps are told that there are none
     * @return good until the next call; null without memory
     */
    const SceneOfPicture* Make(const ModernPrograms::SceneFrame& frame, const ModernPrograms::SceneWays& ways);

    private:
    bool MakeEmptyList();

    Context* m_context = nullptr;
    Frames* m_frames = nullptr;
    /// Zeros, for the lamps and for the cells.
    Buffer m_empty;
    VkBufferView m_cells = VK_NULL_HANDLE;
    SceneOfPicture m_scene;
};

} // namespace GxVk
