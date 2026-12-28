#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>
#include "engine/graphics/device/FileRibbonRenderer.h"
#include "engine/graphics/device/vulkan/Bindless.h"
#include "engine/graphics/device/vulkan/Buildings.h"
#include "engine/graphics/device/vulkan/GroundMemory.h"
#include "engine/graphics/device/vulkan/GroundPipelines.h"
#include "engine/graphics/device/vulkan/PlayerPrograms.h"

namespace GxVk {

class WorldTables;

/** What the ribbons of a pass are drawn with and into. */
struct FileRibbonPass {
    /// Null: nothing is drawn.
    const SceneOfPicture* scene = nullptr;
    /// The slot of the depth of the view, which the edges fade by, and its sampler; 0 without: all edges are hard.
    uint32_t viewDepth = 0;
    uint32_t nearestSampler = 0;
    /// As for any other draw. The programs take the whole picture of the depth for what it covers: all edges are hard when it does not.
    VkViewport viewport = {};
    bool coversDepth = false;
};

/**
 * Draws the ribbons of the newer models with the ribbon programs of the player's files.
 *
 * What stays from a submission to the next is the pipelines. Blocks and records are written again in each. The projection and the space
 * of the light are those of the scene of the pass.
 */
class FileRibbons {
    public:
    /// Submissions after which programs that are missing are asked for again.
    static constexpr uint64_t ASK_EVERY = 600;

    FileRibbons();
    ~FileRibbons();

    void Create(Context& context, Frames& frames, Bindless& bindless, Pipelines& pipelines, std::shared_ptr<TranslatedPrograms> programs);
    /// The card is done with everything.
    void Destroy();
    /// Once a frame: gives back the memory nothing was drawn with for a while.
    void Update();

    bool HasPrograms() const;
    /// As FileRibbonRenderer::Refuses, for these targets.
    bool Refuses(uint32_t textures, ModernPrograms::ModelBlend blend, const TargetFormats& targets);
    ModernPrograms::RibbonRoom Room() const;
    /// Makes the ribbons of a pass ready. @return how many can be drawn
    uint32_t Prepare(const FileRibbonView& view, const FileRibbonPass& pass, const TargetFormats& targets, WorldTables& tables);
    bool CanDraw(uint32_t draw, const TargetFormats& targets) const;
    /// For the states of a draw, which are the caller's.
    bool TestsDepth(uint32_t draw) const { return this->m_drawn[draw].testsDepth; }
    bool WritesDepth(uint32_t draw) const { return this->m_drawn[draw].writesDepth; }
    /// The viewport the ribbons are drawn in: the same pixels as `viewport`, that of the pass.
    static VkViewport Viewport(const VkViewport& viewport);
    /// One that CanDraw says yes to, as a strip of triangles.
    void Draw(VkCommandBuffer commands, uint32_t draw);
    const FileRibbonCounts& Counts() const { return this->m_counts; }

    private:
    enum class State : uint8_t {
        Ready,
        Loading,
        Refused,
    };

    /// What a ribbon is drawn with: by its count of textures, its blend, its edge and the targets.
    struct Choice {
        uint64_t key = 0;
        State state = State::Loading;
        bool isAsked = false;
        VkPipeline pipeline = VK_NULL_HANDLE;
        uint64_t askedIn = 0;
        FoundPrograms found = { FoundPrograms::State::Later };
    };

    struct Drawn {
        VkPipeline pipeline = VK_NULL_HANDLE;
        bool isSoft = false;
        bool testsDepth = false;
        bool writesDepth = false;
        /// Of its first part. Each has its own.
        uint32_t firstRecord = 0;
        /// In m_parts.
        uint32_t firstPart = 0;
        uint32_t parts = 0;
    };

    struct Part {
        uint32_t firstVertex = 0;
        uint32_t vertices = 0;
    };

    struct Set {
        VkBuffer pixelRecords = VK_NULL_HANDLE;
        VkBuffer vertexRecords = VK_NULL_HANDLE;
        VkDescriptorSet set = VK_NULL_HANDLE;
        uint64_t usedIn = 0;
    };

    /// @param drawn  its pipeline and its edge are written when it is ready
    State FindPipeline(const FileRibbonDraw& draw, const TargetFormats& targets, bool canBeSoft, WorldTables& tables, Drawn& drawn);
    Choice FindChoice(const FileRibbonDraw& draw, const TargetFormats& targets, bool isSoft);
    VkDescriptorSet FindSet();
    /// Room in the memory of the submission. @return nothing without room
    std::span<std::byte> Allocate(size_t bytes, VkDeviceSize& offset);
    void ReleaseMemory();
    bool HoldsMemory() const;

    Context* m_context = nullptr;
    Frames* m_frames = nullptr;
    Bindless* m_bindless = nullptr;
    std::shared_ptr<TranslatedPrograms> m_programs;
    /// Those of the ribbons alone, so that they do not wait for the others.
    GroundPipelines m_maker;
    std::vector<Choice> m_choices;
    std::vector<TargetFormats> m_targetsSeen;
    bool m_hasNone = false;
    uint64_t m_askedIn = 0;
    /// The log has its line.
    bool m_said = false;

    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    std::vector<Set> m_sets;
    CardArray m_pixelRecords;
    CardArray m_vertexRecords;
    /// The numbers of the vertices and the blocks of a submission, one after the other.
    Buffer m_blocks;
    VkDeviceSize m_blocksUsed = 0;

    // Of the last Prepare.
    uint64_t m_submission = 0;
    uint32_t m_nextRecord = 1;
    bool m_waited = false;
    bool m_isUsed = false;
    std::optional<std::chrono::steady_clock::time_point> m_unusedSince;
    TargetFormats m_targets;
    VkDeviceSize m_numbersAt = 0;
    VkDescriptorSet m_set = VK_NULL_HANDLE;
    std::vector<Drawn> m_drawn;
    std::vector<Part> m_parts;
    FileRibbonCounts m_counts;
};

} // namespace GxVk
