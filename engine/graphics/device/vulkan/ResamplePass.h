#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include "engine/graphics/device/modern-programs/Resample.h"
#include "engine/graphics/device/vulkan/GroundPipelines.h"
#include "engine/graphics/device/vulkan/PlayerPrograms.h"

namespace GxVk {

/**
 * Draws the picture of the world into that of the window, which has another size, with the programs of the player's files
 * (modern-programs/Resample.h).
 *
 * On the main thread. Nothing waits: until all is there Prepare says no, and the card copies the picture (CopyScaled).
 */
class ResamplePass {
    public:
    ResamplePass() = default;
    ~ResamplePass() { this->Destroy(); }
    ResamplePass(const ResamplePass&) = delete;
    ResamplePass& operator=(const ResamplePass&) = delete;

    void Create(Context& context, Frames& frames, Bindless& bindless, Pipelines& pipelines, std::shared_ptr<TranslatedPrograms> programs);
    /// The card is done with everything.
    void Destroy();
    /// The picture of the last Prepare goes away.
    void Forget();

    /**
     * Asks for what the draw needs. Outside a pass.
     *
     * @param choice  drawn, for these two pictures
     * @param source  of one sample a pixel, made to be sampled
     * @param target  of one sample a pixel
     * @return whether Draw can be called, in the submission being recorded
     */
    bool Prepare(const ModernPrograms::ResampleChoice& choice, const Image& source, const Image& target);
    /**
     * Opens a rendering of its own over the whole target. The states of the draws and what is bound are not those of before.
     *
     * @param source  and
     * @param target  those of the last Prepare. Each is left in the layout it is used in
     */
    void Draw(VkCommandBuffer commands, Image& source, Image& target);

    /// Programs and pipelines asked for that are not there yet.
    uint32_t Waiting() const;

    private:
    /// The one read, and the sixteen.
    struct Way {
        FoundPrograms found = { FoundPrograms::State::Later };
        /// The programs were asked for and are on their way.
        bool isPending = false;
        VkPipeline pipeline = VK_NULL_HANDLE;
        /// What the pipeline is for.
        VkFormat format = VK_FORMAT_UNDEFINED;
        bool isRefused = false;
    };

    /// What the kept buffer was written for.
    struct Written {
        uint32_t slot = 0;
        ModernPrograms::ResampleSize size;
        bool mixes = false;

        bool operator==(const Written&) const = default;
    };

    VkPipeline FindPipeline(const ModernPrograms::ResampleChoice& choice, VkFormat target);
    bool MakeMemory();
    bool WriteRecords(const ModernPrograms::ResampleChoice& choice, const Image& source);

    Context* m_context = nullptr;
    Frames* m_frames = nullptr;
    Bindless* m_bindless = nullptr;
    std::shared_ptr<TranslatedPrograms> m_programs;
    GroundPipelines m_maker;
    std::array<Way, 2> m_ways;
    /// That of the last Prepare.
    VkPipeline m_pipeline = VK_NULL_HANDLE;

    /// The two records and the blocks they name.
    Buffer m_kept;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    VkDescriptorSet m_set = VK_NULL_HANDLE;
    /// What fails to be made is not asked for again.
    bool m_isMemoryRefused = false;
    uint32_t m_nearestSampler = 0;
    uint32_t m_clampSampler = 0;
    /// Of the picture, and its Image::number.
    uint32_t m_slot = 0;
    uint64_t m_picture = 0;
    Written m_written;
};

} // namespace GxVk
