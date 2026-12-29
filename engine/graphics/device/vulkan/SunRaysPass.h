#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>
#include "engine/graphics/device/SunRaysRenderer.h"
#include "engine/graphics/device/vulkan/Bindless.h"
#include "engine/graphics/device/vulkan/Frames.h"
#include "engine/graphics/device/vulkan/GroundPipelines.h"
#include "engine/graphics/device/vulkan/PlayerPrograms.h"

namespace GxVk {

/** The picture of the depth the mask is made from. */
struct SunRaysDepth {
    /// Its slot among the shared images, and that of a sampler that clamps and takes the nearest texel.
    uint32_t slot = 0;
    uint32_t sampler = 0;
    /// The image, when it is to be brought into the state for reading; null when it is in it.
    Image* image = nullptr;
};

/** What the glare of a view is drawn into, and with. It is read during the call alone. */
struct SunRaysPicture {
    TargetFormats targets;
    uint32_t width = 0;
    uint32_t height = 0;
    SunRaysDepth depth;
    /// A slot of a sampler that clamps and mixes four texels.
    uint32_t clampSampler = 0;
    /// Those of the texture of the glare.
    uint32_t texture = 0;
    uint32_t textureSampler = 0;
};

/**
 * The rays of the sun (modern-programs/SunRays.h): the mask of the sky and its spreads in two small pictures, then the glare over the
 * scene. It takes no memory before the first Prepare that has everything else, and none that the card does not have. Nothing waits for a
 * program. On the main thread.
 */
class SunRaysPass {
    public:
    /// How long the pictures are kept without rays.
    static constexpr std::chrono::seconds KEPT_FOR{ 10 };

    enum class State : uint8_t {
        Ready,
        /// A program or a pipeline is on its way, or memory was refused not long ago.
        Loading,
        /// The settings have no rays, the player has no such programs, or the card refused them.
        Never,
    };

    SunRaysPass() = default;
    ~SunRaysPass() { this->Destroy(); }
    SunRaysPass(const SunRaysPass&) = delete;
    SunRaysPass& operator=(const SunRaysPass&) = delete;

    void Create(Context& context, Frames& frames, Bindless& bindless, Pipelines& pipelines, std::shared_ptr<TranslatedPrograms> programs);
    /// The card is done with everything.
    void Destroy();
    /// Once a frame, after its draws: the pictures go some seconds after the last Prepare that used them.
    void Update(std::chrono::steady_clock::time_point now);
    /// The pictures go now. The pipelines stay.
    void Leave();

    /// Asks for the programs of these settings in a scene with these targets. No memory is taken.
    State Find(const ModernPrograms::SunRaySettings& settings, const TargetFormats& targets);

    /**
     * Makes a view ready.
     *
     * @return whether the two calls below are to follow, in this order and in the same submission
     */
    bool Prepare(const SunRaysView& view, const SunRaysPicture& picture);
    /// Draws the mask and the spreads, outside of a pass. The dynamic states, the pipeline and the push constants are others afterwards.
    void DrawSteps(VkCommandBuffer commands);
    /**
     * Adds the glare to the scene, in its pass, whose dynamic states are set for triangles without depth and without culling. The viewport,
     * the pipeline, the push constants and the first vertex buffer are others afterwards.
     *
     * @param viewport  of the draws of the scene, up being down as this device has it
     */
    void DrawGlare(VkCommandBuffer commands, const VkViewport& viewport);

    /// Of the pictures.
    uint64_t Bytes() const;
    /// The picture the last steps left, for the tests.
    Image& Result() { return this->At(this->m_choice.Result()).image; }

    private:
    /// The mask, a spread, the glare.
    static constexpr size_t KINDS = 3;

    /// Memory that was refused: how long it is not asked for again, longer after each refusal.
    struct Refusal {
        /// The submission it was refused in, 0 for none.
        uint64_t in = 0;
        uint64_t submissions = 0;

        bool Holds(uint64_t submission) const { return this->in && submission < this->in + this->submissions; }
        void Add(uint64_t submission);
    };

    struct Made {
        ModernPrograms::ProgramPair names;
        TargetFormats targets;
        FoundPrograms found = { FoundPrograms::State::Later };
        VkPipeline pipeline = VK_NULL_HANDLE;
        bool isRefused = false;
    };

    /// A picture, with its slot in the shared images.
    struct Picture {
        Image image;
        uint32_t slot = 0;
    };

    Made FindPipeline(const ModernPrograms::ProgramPair& names, const TargetFormats& targets, bool isGlare);
    State FindAll(const ModernPrograms::SunRayChoice& choice, VkFormat format, const TargetFormats& targets, std::array<VkPipeline, KINDS>& pipelines);
    /// The first or the second picture.
    Picture& At(ModernPrograms::SunRayPicture picture) { return this->m_pictures[picture == ModernPrograms::SunRayPicture::Second ? 1 : 0]; }
    bool MakeRecords();
    bool MakePictures(const ModernPrograms::SunRayPictures& wanted);
    /// The records and the pictures. Where there is no room for the pictures they are smaller, a quarter of the screen at the least, and the
    /// larger ones are asked for again later. After a refusal of these too, or of the records, neither is asked for for a while.
    bool MakeMemory(const SunRaysView& view, const SunRaysPicture& picture);
    void Release(Picture& picture);
    bool Fill(const SunRaysView& view, const SunRaysPicture& picture);
    void PushRecord(VkCommandBuffer commands, uint32_t record) const;

    Context* m_context = nullptr;
    Frames* m_frames = nullptr;
    Bindless* m_bindless = nullptr;
    std::shared_ptr<TranslatedPrograms> m_programs;
    GroundPipelines m_maker;
    std::vector<Made> m_made;

    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    VkDescriptorSet m_set = VK_NULL_HANDLE;
    /// Those of the pixel stage, then those of the vertex stage.
    Buffer m_records;
    std::array<Picture, 2> m_pictures;

    // Of the last Prepare.
    uint64_t m_submission = 0;
    /// 0 stands for no record.
    uint32_t m_nextRecord = 1;
    ModernPrograms::SunRayChoice m_choice;
    SunRaysDepth m_depth;
    std::array<VkPipeline, KINDS> m_pipelines = {};
    /// The record of the mask. Those of the spreads follow, then the one of the glare.
    uint32_t m_firstRecord = 0;
    Slice m_corners;

    /// Of any memory at all, and of pictures as large as asked for.
    Refusal m_refused;
    Refusal m_largeRefused;
    /// What was asked for last, and what the pictures have.
    ModernPrograms::PictureScale m_askedScale = ModernPrograms::PictureScale::Quarter;
    ModernPrograms::PictureScale m_scale = ModernPrograms::PictureScale::Quarter;
    bool m_isUsed = false;
    std::optional<std::chrono::steady_clock::time_point> m_lastUsed;
};

} // namespace GxVk
