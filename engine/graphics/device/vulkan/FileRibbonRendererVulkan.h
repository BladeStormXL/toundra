#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>
#include "engine/graphics/device/FileRibbonRenderer.h"
#include "engine/graphics/device/vulkan/GroundMemory.h"
#include "engine/graphics/device/vulkan/GroundPipelines.h"
#include "engine/graphics/device/vulkan/PlayerPrograms.h"

class CGxDeviceVulkan;

/**
 * Draws the ribbons of the newer models in the passes of the Vulkan device, between its other draws.
 *
 * What stays from a submission to the next is the pipelines. Blocks and records are written again in each. The projection and the space
 * of the light are those of the buildings (Buildings::Scene).
 */
class FileRibbonRendererVulkan final : public FileRibbonRenderer {
    public:
    /// Submissions after which programs that are missing are asked for again.
    static constexpr uint64_t ASK_EVERY = 600;

    explicit FileRibbonRendererVulkan(CGxDeviceVulkan& device);
    ~FileRibbonRendererVulkan();

    void Create();
    /// The card is done with everything.
    void Destroy();
    /// Once a frame: gives back the memory nothing was drawn with for a while.
    void Update();

    bool HasPrograms() override;
    bool HasFrame() const override;
    bool Refuses(uint32_t textures, ModernPrograms::ModelBlend blend) override;
    ModernPrograms::RibbonRoom Room() const override;
    uint32_t Prepare(const FileRibbonView& view) override;
    bool CanDraw(uint32_t draw) const override;
    bool Draw(uint32_t draw) override;
    FileRibbonCounts Counts() const override { return this->m_counts; }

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
        GxVk::FoundPrograms found = { GxVk::FoundPrograms::State::Later };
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
    State FindPipeline(const FileRibbonDraw& draw, bool canBeSoft, Drawn& drawn);
    Choice FindChoice(const FileRibbonDraw& draw, bool isSoft);
    VkDescriptorSet FindSet();
    /// Room in the memory of the submission. @return nothing without room
    std::span<std::byte> Allocate(size_t bytes, VkDeviceSize& offset);
    void ReleaseMemory();
    bool HoldsMemory() const;

    CGxDeviceVulkan& m_device;
    bool m_created = false;
    /// Those of the ribbons alone, so that they do not wait for the others.
    GxVk::GroundPipelines m_maker;
    std::vector<Choice> m_choices;
    std::vector<GxVk::TargetFormats> m_targetsSeen;
    bool m_hasNone = false;
    uint64_t m_askedIn = 0;
    /// The log has its line.
    bool m_said = false;

    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    std::vector<Set> m_sets;
    GxVk::CardArray m_pixelRecords;
    GxVk::CardArray m_vertexRecords;
    /// The numbers of the vertices and the blocks of a submission, one after the other.
    GxVk::Buffer m_blocks;
    VkDeviceSize m_blocksUsed = 0;

    // Of the last Prepare.
    uint64_t m_submission = 0;
    uint32_t m_nextRecord = 1;
    bool m_waited = false;
    bool m_isUsed = false;
    std::optional<std::chrono::steady_clock::time_point> m_unusedSince;
    GxVk::TargetFormats m_targets;
    VkDeviceSize m_numbersAt = 0;
    VkDescriptorSet m_set = VK_NULL_HANDLE;
    std::vector<Drawn> m_drawn;
    std::vector<Part> m_parts;
    FileRibbonCounts m_counts;
};
