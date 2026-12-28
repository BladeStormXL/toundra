#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>
#include "engine/graphics/device/FileParticleRenderer.h"
#include "engine/graphics/device/vulkan/Bindless.h"
#include "engine/graphics/device/vulkan/Buildings.h"
#include "engine/graphics/device/vulkan/GroundMemory.h"
#include "engine/graphics/device/vulkan/GroundPipelines.h"
#include "engine/graphics/device/vulkan/PlayerPrograms.h"

namespace GxVk {

class WorldTables;

/** The particles of a pass, and what they are drawn with. */
struct FileParticlePass {
    /// Null: nothing is drawn.
    const SceneOfPicture* scene = nullptr;
    /// As in FileParticleView::frame: the scene has none.
    std::span<const ModernPrograms::Fog> fogs;
    std::span<const ModernPrograms::Fog> groupFogs;
    /// The slot of the depth of the view, which the edges fade by, and its sampler; 0 without: all edges are hard.
    uint32_t viewDepth = 0;
    uint32_t nearestSampler = 0;
    std::span<const FileParticleVertex> vertices;
    std::span<const FileParticleDraw> draws;
    /// As in FileParticleView.
    float edgeForm = 0.0f;
    float oneOverFarthest = 0.0f;
    /// The light of a draw stands in place of the whole light of the scene for it, and its particles face up in the axes of the world, as in
    /// the older programs. Without, it goes to the rows for rooms alone, which the programs mix in by a share nothing gives them so far.
    bool ownLights = false;

    /// What a view gives. The scene and the depth are the caller's.
    static FileParticlePass Of(const FileParticleView& view);
};

/**
 * Draws the particles of the newer models with the particle programs of the player's files.
 *
 * What stays from a submission to the next is the pipelines. Vertices, blocks and records are written again in each. The frame,
 * its light, its lamps and the maps of the sun are those of the scene of the pass.
 */
class FileParticles {
    public:
    using State = FileParticleRenderer::State;

    /// Submissions after which programs that are missing are asked for again.
    static constexpr uint64_t ASK_EVERY = 600;

    FileParticles();
    ~FileParticles();

    void Create(Context& context, Frames& frames, Bindless& bindless, Pipelines& pipelines, std::shared_ptr<TranslatedPrograms> programs);
    /// The card is done with everything.
    void Destroy();
    /// Once a frame: gives back the memory nothing was drawn with for a while.
    void Update();

    bool HasPrograms() const;
    /// What there is to draw an emitter with, into these targets.
    State Find(const FileParticleDraw& draw, const TargetFormats& targets, bool hasViewDepth, WorldTables& tables);
    /// Makes the draws of a pass ready. @return how many can be drawn
    uint32_t Prepare(const FileParticlePass& pass, const TargetFormats& targets, WorldTables& tables);
    bool CanDraw(uint32_t draw, const TargetFormats& targets) const;
    /// For the states of a draw, which are the caller's.
    bool WritesDepth(uint32_t draw) const { return this->m_drawn[draw].writesDepth; }
    uint32_t Vertices(uint32_t draw) const { return this->m_drawn[draw].vertexCount; }
    /// Before the first Draw, and after a draw of anything else.
    void Begin(VkCommandBuffer commands);
    /// One that CanDraw says yes to.
    void Draw(VkCommandBuffer commands, uint32_t draw);
    const FileParticleCounts& Counts() const { return this->m_counts; }
    bool HoldsMemory() const;

    private:
    /// What an emitter is drawn with: by its count of textures, its blend, its edge and the targets.
    struct Choice {
        uint64_t key = 0;
        State state = State::Loading;
        bool isAsked = false;
        VkPipeline pipeline = VK_NULL_HANDLE;
        uint64_t askedIn = 0;
    };

    struct Pair {
        ModernPrograms::ProgramPair names;
        FoundPrograms found = { FoundPrograms::State::Later };
    };

    struct Drawn {
        VkPipeline pipeline = VK_NULL_HANDLE;
        uint32_t record = 0;
        uint32_t firstVertex = 0;
        uint32_t vertexCount = 0;
        bool writesDepth = false;
    };

    struct Set {
        VkBuffer pixelRecords = VK_NULL_HANDLE;
        VkBuffer vertexRecords = VK_NULL_HANDLE;
        VkBuffer lamps = VK_NULL_HANDLE;
        VkBufferView lampCells = VK_NULL_HANDLE;
        uint64_t memory = 0;
        VkDescriptorSet set = VK_NULL_HANDLE;
        uint64_t usedIn = 0;
    };

    /**
     * What draws an emitter as things are now, its pictures counted.
     *
     * @param pipeline  written when it is ready
     */
    State FindPipeline(const FileParticleDraw& draw, const TargetFormats& targets, bool hasViewDepth, WorldTables& tables, VkPipeline& pipeline);
    Choice FindChoice(const FileParticleDraw& draw, const TargetFormats& targets, bool isSoft);
    VkDescriptorSet FindSet(const SceneOfPicture& scene);
    /// Room in the memory of the submission. @return nothing without room
    std::span<std::byte> Allocate(Buffer& buffer, VkDeviceSize& used, VkBufferUsageFlags usage, const char* name, size_t bytes, VkDeviceSize* offset);
    void ReleaseMemory();

    Context* m_context = nullptr;
    Frames* m_frames = nullptr;
    Bindless* m_bindless = nullptr;
    std::shared_ptr<TranslatedPrograms> m_programs;
    /// Those of the particles alone, so that they do not wait for the others.
    GroundPipelines m_maker;
    std::vector<Pair> m_pairs;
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
    /// The blocks and the vertices of a submission, one after the other.
    Buffer m_blocks;
    VkDeviceSize m_blocksUsed = 0;
    Buffer m_vertices;
    VkDeviceSize m_verticesUsed = 0;

    // Of the last Prepare.
    uint64_t m_submission = 0;
    uint32_t m_nextRecord = 1;
    bool m_waited = false;
    bool m_isUsed = false;
    std::optional<std::chrono::steady_clock::time_point> m_unusedSince;
    TargetFormats m_targets;
    ModernPrograms::SceneFrame m_frame;
    ModernPrograms::ModelQuality m_quality;
    VkDescriptorSet m_set = VK_NULL_HANDLE;
    std::vector<Drawn> m_drawn;
    FileParticleCounts m_counts;
    VkPipeline m_bound = VK_NULL_HANDLE;
};

} // namespace GxVk
