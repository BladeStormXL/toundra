#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>
#include "engine/graphics/device/OutlineRenderer.h"
#include "engine/graphics/device/vulkan/Bindless.h"
#include "engine/graphics/device/vulkan/Frames.h"
#include "engine/graphics/device/vulkan/GroundPipelines.h"
#include "engine/graphics/device/vulkan/PlayerPrograms.h"

namespace GxVk {

/** An OutlinePart as the card has it. */
struct OutlineItem {
    VkBuffer vertexBuffer = VK_NULL_HANDLE;
    VkDeviceSize vertexOffset = 0;
    VkBuffer indices = VK_NULL_HANDLE;
    uint32_t firstIndex = 0;
    uint32_t indexCount = 0;
    uint32_t bones = 0;
    bool blendsBones = false;
    /// Of a texture whose alpha leaves pixels out, 0 for none, and that of its sampler.
    uint32_t cutOut = 0;
    uint32_t cutOutSampler = 0;
};

/** What the lines of a view are found in and drawn over. It is read during the call alone, but for the depth. */
struct OutlinePicture {
    /// That of the world, of any number of samples. It is only read.
    Image* depth = nullptr;
    /// Of the draws of the world, in the picture of that depth.
    VkViewport viewport = {};
    VkRect2D scissor = {};
    /// The slot of the picture of the distance along the view, in yards. 0 for none: what stands before a line does not hide it then.
    uint32_t distance = 0;
    /// What the lines are drawn over.
    TargetFormats targets;
    uint32_t width = 0;
    uint32_t height = 0;
};

/**
 * The lines around things. Each writes its number into a small picture where it is seen, two steps spread the numbers by some pixels with
 * the way back to where they come from, and the last draw gives each pixel around a thing the colour of its number, the less the farther.
 *
 * It takes no memory before the first Prepare that has its programs. Nothing waits. On the main thread.
 */
class OutlinePass {
    public:
    /// How long the pictures are kept without lines.
    static constexpr std::chrono::seconds KEPT_FOR{ 10 };
    /// Draws of a submission: what is over it has no line.
    static constexpr uint32_t MOST_DRAWS = 512;

    OutlinePass() = default;
    ~OutlinePass() { this->Destroy(); }
    OutlinePass(const OutlinePass&) = delete;
    OutlinePass& operator=(const OutlinePass&) = delete;

    void Create(Context& context, Frames& frames, Bindless& bindless, Pipelines& pipelines, std::shared_ptr<TranslatedPrograms> programs);
    /// The card is done with everything.
    void Destroy();
    /// Once a frame, after its draws: the pictures go some seconds after the last Prepare that used them.
    void Update(std::chrono::steady_clock::time_point now);
    /// The pictures go now. The pipelines stay.
    void Leave();

    /**
     * Makes a view ready.
     *
     * @param view   its parts are not read: `items` are those, in the same order
     * @return how many times the two calls below are to follow, in this order, for the layers 0 to one under it, in the same submission
     */
    uint32_t Prepare(const OutlineView& view, std::span<const OutlineItem> items, const OutlinePicture& picture);
    /// Finds the lines, outside of a pass. The dynamic states, the pipeline and the push constants are others afterwards.
    void DrawSteps(VkCommandBuffer commands, uint32_t layer);
    /**
     * Draws the lines in the pass of what they are drawn over, whose dynamic states are set for triangles without depth and without culling.
     * The viewport, the pipeline, the push constants and the first vertex buffer are others afterwards.
     */
    void DrawLines(VkCommandBuffer commands, uint32_t layer);

    /// Programs and pipelines asked for that are not there yet.
    uint32_t Waiting() const { return this->m_maker.Waiting() + (this->m_isPending ? 1 : 0); }
    /// Of the pictures.
    uint64_t Bytes() const;

    private:
    enum Kind : uint32_t {
        FILL_ONE_BONE,
        FILL,
        FILL_CUT_OUT_ONE_BONE,
        FILL_CUT_OUT,
        ACROSS,
        DOWN,
        ACROSS_BY_DISTANCE,
        DOWN_BY_DISTANCE,
        LINES,
        KINDS,
    };

    struct Made {
        FoundPrograms found = { FoundPrograms::State::Later };
        VkPipeline pipeline = VK_NULL_HANDLE;
        TargetFormats targets;
        bool isRefused = false;
    };

    struct Picture {
        Image image;
        uint32_t slot = 0;
    };

    /// A draw of the fill.
    struct FillDraw {
        uint32_t item = 0;
        /// In OutlineView::things.
        uint32_t thing = 0;
        /// It takes the number away where the thing is seen, in place of writing it where it is hidden.
        bool clears = false;
    };

    /// Things that are shown in the same way, drawn at once.
    struct Layer {
        OutlineWay way = OutlineWay::Around;
        std::vector<FillDraw> fills;
        /// The record of the first of them. Those of the three steps after the fill follow the last one.
        uint32_t firstRecord = 0;
        uint32_t StepRecord(uint32_t step) const { return this->firstRecord + static_cast<uint32_t>(this->fills.size()) + step; }
    };

    VkPipeline FindPipeline(Kind kind, const TargetFormats& targets);
    static Kind FillOf(const OutlineItem& item);
    /// Asks for all that the view needs. @return whether what every line needs is there: a part whose own pipeline is missing is left out
    bool FindAll(const OutlineView& view, std::span<const OutlineItem> items, const OutlinePicture& picture);
    /// Fills the layers: the first things get their room first, and one that does not fit whole has no line.
    void ChooseDraws(const OutlineView& view, std::span<const OutlineItem> items);
    bool MakeRecords();
    bool MakePicture(Picture& picture, VkFormat format, uint32_t width, uint32_t height, const char* name);
    bool MakeMemory(const OutlinePicture& picture);
    void Release(Picture& picture);
    bool Write(const OutlineView& view, std::span<const OutlineItem> items, const OutlinePicture& picture);
    void PushRecord(VkCommandBuffer commands, uint32_t record) const;
    void SetStates(VkCommandBuffer commands) const;
    void DrawFill(VkCommandBuffer commands, const Layer& layer);
    void DrawStep(VkCommandBuffer commands, Kind kind, Picture& target, uint32_t record);
    /// The depth of each pixel in one sample, for a depth of several.
    void TakeOneSample(VkCommandBuffer commands);

    Context* m_context = nullptr;
    Frames* m_frames = nullptr;
    Bindless* m_bindless = nullptr;
    std::shared_ptr<TranslatedPrograms> m_programs;
    GroundPipelines m_maker;
    std::array<Made, KINDS> m_made;

    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    VkDescriptorSet m_set = VK_NULL_HANDLE;
    /// Those of the pixel stage, then those of the vertex stage.
    Buffer m_records;
    /// The numbers, then what the steps make of them.
    Picture m_numbers;
    Picture m_across;
    Picture m_down;
    /// Of one sample, where that of the world has several.
    Image m_oneSample;
    /// Which one the card can give.
    VkResolveModeFlagBits m_sampleTaken = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
    uint32_t m_nearestSampler = 0;

    // Of the last Prepare.
    uint64_t m_submission = 0;
    /// 0 stands for no record.
    uint32_t m_nextRecord = 1;
    std::vector<Layer> m_layers;
    std::vector<OutlineItem> m_items;
    OutlinePicture m_picture;
    bool m_hasManySamples = false;
    Slice m_corners;
    std::array<VkPipeline, KINDS> m_pipelines = {};

    /// The submission memory was refused in, 0 for none: it is not asked for again for some of them.
    uint64_t m_refusedIn = 0;
    /// Programs of the last view are on their way from the files.
    bool m_isPending = false;
    bool m_isUsed = false;
    std::optional<std::chrono::steady_clock::time_point> m_lastUsed;
};

} // namespace GxVk
