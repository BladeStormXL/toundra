#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include "engine/graphics/device/PictureColours.h"
#include "engine/graphics/device/vulkan/GroundPipelines.h"
#include "engine/graphics/device/vulkan/PlayerPrograms.h"

namespace GxVk {

/**
 * The colours of the finished picture as the player wants them: help for the colour blind, then contrast, brightness and gamma. The programs are the
 * player's. The picture itself is only read: what comes out is one of the pass, made when it is first wanted.
 *
 * On the main thread. Nothing waits: a step that is not there yet, or whose program the player does not have, is left out, and without any the picture is shown
 * as it is.
 */
class PictureColoursPass {
    public:
    PictureColoursPass() = default;
    ~PictureColoursPass() { this->Destroy(); }
    PictureColoursPass(const PictureColoursPass&) = delete;
    PictureColoursPass& operator=(const PictureColoursPass&) = delete;

    void Create(Context& context, Frames& frames, Bindless& bindless, Pipelines& pipelines, std::shared_ptr<TranslatedPrograms> programs);
    /// The card is done with everything.
    void Destroy();
    /// The picture of the last Draw goes away, or none is wanted any more: the pass gives its own back.
    void Forget();

    /**
     * Records the draws, outside a pass. The states of the draws and what is bound are not those of before.
     *
     * @param source  of one sample a pixel, made to be sampled; left in the layout it is sampled in
     * @return the picture to show, of the size and the format of the source, or null when there is none
     */
    Image* Draw(Image& source, const ColourCorrection& correction, const ColourHelp& help);

    /// Programs and pipelines asked for that are not there yet.
    uint32_t Waiting() const;

    private:
    /// In the order they are drawn, each from the picture of the one before.
    enum Step : uint32_t {
        STEP_HELP,
        STEP_CORRECTION,
        STEPS,
    };

    struct Way {
        FoundPrograms found = { FoundPrograms::State::Later };
        /// The programs were asked for and are on their way.
        bool isPending = false;
        VkPipeline pipeline = VK_NULL_HANDLE;
        /// What the pipeline is for.
        VkFormat format = VK_FORMAT_UNDEFINED;
        bool isRefused = false;
        /// What it draws into.
        Image target;
        /// There was no memory for it: not asked for again before Forget.
        bool isTargetRefused = false;
        /// Of what it reads, and its Image::number.
        uint32_t slot = 0;
        uint64_t picture = 0;
    };

    /// What the kept buffer was written for.
    struct Written {
        std::array<uint32_t, STEPS> slots = {};
        ColourCorrection correction;
        ColourHelp help;

        bool operator==(const Written&) const = default;
    };

    bool FindPipeline(Step step, VkFormat format);
    bool MakeMemory();
    bool MakeTarget(Way& way, const Image& source);
    bool Read(Way& way, const Image& picture);
    bool WriteRecords(const Image& source, const ColourCorrection& correction, const ColourHelp& help);
    void DrawStep(VkCommandBuffer commands, Step step, Image& source);

    Context* m_context = nullptr;
    Frames* m_frames = nullptr;
    Bindless* m_bindless = nullptr;
    std::shared_ptr<TranslatedPrograms> m_programs;
    GroundPipelines m_maker;
    std::array<Way, STEPS> m_ways;

    /// The records of the steps and the blocks they name.
    Buffer m_kept;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    VkDescriptorSet m_set = VK_NULL_HANDLE;
    /// What fails to be made is not asked for again.
    bool m_isMemoryRefused = false;
    uint32_t m_nearestSampler = 0;
    Written m_written;
};

} // namespace GxVk
