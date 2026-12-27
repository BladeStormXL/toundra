#pragma once

#include <cstdint>
#include <memory>
#include "engine/graphics/device/vulkan/DitherPicture.h"
#include "engine/graphics/device/vulkan/GroundPipelines.h"
#include "engine/graphics/device/vulkan/PlayerPrograms.h"

namespace GxVk {

/**
 * Draws a picture of more than 8 bits a colour into the image of a window of 8 bits, with the noise that hides the steps between two
 * shades (modern-programs/LastCopy.h). The programs are the player's.
 *
 * On the main thread. Nothing waits: until all is there Prepare says no, and the picture is copied without the noise.
 */
class LastCopyPass {
    public:
    LastCopyPass();
    ~LastCopyPass() { this->Destroy(); }
    LastCopyPass(const LastCopyPass&) = delete;
    LastCopyPass& operator=(const LastCopyPass&) = delete;

    void Create(Context& context, Frames& frames, Bindless& bindless, Pipelines& pipelines, std::shared_ptr<TranslatedPrograms> programs);
    /// The card is done with everything.
    void Destroy();
    /// The picture of the last Prepare goes away.
    void Forget();

    /**
     * Asks for what the draw needs.
     *
     * @param source  of one sample a pixel, made to be sampled
     * @param window  the format of the image it is drawn into
     * @return whether Draw can be called, in the submission being recorded
     */
    bool Prepare(const Image& source, VkFormat window);
    /**
     * Opens a rendering of its own over the whole target. The states of the draws and what is bound are not those of before.
     *
     * @param source  that of the last Prepare; left in the layout it is sampled in
     * @param target  in COLOR_ATTACHMENT_OPTIMAL. The picture is scaled to it when the sizes differ.
     */
    void Draw(VkCommandBuffer commands, Image& source, VkImageView target, VkExtent2D extent);

    /// Programs and pipelines asked for that are not there yet.
    uint32_t Waiting() const { return this->m_maker.Waiting() + (this->m_isPending ? 1 : 0); }

    private:
    VkPipeline FindPipeline(VkFormat window);
    bool MakeMemory();
    bool WriteRecords();

    Context* m_context = nullptr;
    Frames* m_frames = nullptr;
    Bindless* m_bindless = nullptr;
    std::shared_ptr<TranslatedPrograms> m_programs;
    GroundPipelines m_maker;
    FoundPrograms m_found = { FoundPrograms::State::Later };
    /// The programs were asked for and are on their way.
    bool m_isPending = false;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
    /// What m_pipeline is for.
    VkFormat m_window = VK_FORMAT_UNDEFINED;
    bool m_isPipelineRefused = false;

    /// The two records, the blocks they name and the corners.
    Buffer m_kept;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    VkDescriptorSet m_set = VK_NULL_HANDLE;
    /// What fails to be made is not asked for again.
    bool m_isMemoryRefused = false;
    DitherPicture m_pattern;
    uint32_t m_sampler = 0;
    /// Of the picture, and its Image::number.
    uint32_t m_slot = 0;
    uint64_t m_picture = 0;
    /// The slot the records name, 0 for none yet.
    uint32_t m_writtenSlot = 0;
};

} // namespace GxVk
