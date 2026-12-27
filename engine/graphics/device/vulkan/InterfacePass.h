#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>
#include "engine/graphics/device/InterfaceRenderer.h"
#include "engine/graphics/device/vulkan/Bindless.h"
#include "engine/graphics/device/vulkan/Frames.h"
#include "engine/graphics/device/vulkan/GroundPipelines.h"
#include "engine/graphics/device/vulkan/PlayerPrograms.h"

namespace GxVk {

/** A picture of a shape of the interface, as the card has it. */
struct InterfaceImage {
    /// Its slot among the shared images; 0 for one that has nothing to show.
    uint32_t slot = 0;
    uint32_t sampler = 0;
    /// The size of the first level of its view.
    ModernPrograms::InterfacePicture size;
    /// What share of the whole texture that size is, along each axis: under 1 while the largest levels are not there.
    float shareAcross = 1.0f;
    float shareDown = 1.0f;

    bool operator==(const InterfaceImage& other) const {
        return this->slot == other.slot && this->sampler == other.sampler && this->size.width == other.size.width && this->size.height == other.size.height && this->shareAcross == other.shareAcross && this->shareDown == other.shareDown;
    }
};

/** The picture, then the masks. */
using InterfaceImages = std::array<InterfaceImage, 1 + ModernPrograms::MAX_INTERFACE_MASKS>;

/**
 * The draws of the interface that ask for masks, a sweep, grey or soft edges, in a pass the caller has open.
 *
 * The vertices, the indices and the blocks are in the memory of the submission. The records are in a buffer the card reads where the
 * processor writes it, with a part for each submission that may be under way.
 */
class InterfacePass {
    public:
    /// The most looks of a submission, counted each time one differs from that of the draw before it. The next ones are left to the caller.
    static constexpr uint32_t MOST_RECORDS = 1024;

    InterfacePass() = default;
    ~InterfacePass() { this->Destroy(); }
    InterfacePass(const InterfacePass&) = delete;
    InterfacePass& operator=(const InterfacePass&) = delete;

    void Create(Context& context, Frames& frames, Bindless& bindless, Pipelines& pipelines, std::shared_ptr<TranslatedPrograms> programs);
    /// The card is done with everything.
    void Destroy();

    /// Whether the programs for every number of masks are ready. It asks for them.
    bool HasPrograms();
    /// Has all the pipelines for these targets made, behind those that a draw waits for. To be called now and then until they are there.
    void PrepareAll(const TargetFormats& targets);
    /// @return null while it is not ready; it is asked for
    VkPipeline FindPipeline(uint32_t masks, InterfaceBlend blend, const TargetFormats& targets) { return this->Find(masks, blend, targets, false); }

    /**
     * Records a draw. The viewport, the scissor and the other dynamic states are set for triangles, without depth and without culling. The
     * pipeline, the push constants, the first vertex buffer, the indices and the set of the records are others afterwards.
     *
     * @param view  the clip space as Direct3D has it, up being up
     * @param images  of `draw`, whose own are not looked at
     * @return false, with nothing recorded, without memory or records
     */
    bool Draw(VkCommandBuffer commands, VkPipeline pipeline, const InterfaceDraw& draw, const ModernPrograms::InterfaceView& view, const InterfaceImages& images);

    /// How often the look changed from one draw to the next in the submission of now, for the tests.
    uint32_t RecordCount() const { return this->m_submission == this->m_frames->Current() ? this->m_recordCount : 0; }

    private:
    struct Made {
        uint32_t masks = 0;
        InterfaceBlend blend = InterfaceBlend::Over;
        TargetFormats targets;
        VkPipeline pipeline = VK_NULL_HANDLE;
        bool isRefused = false;
    };

    /// What a record is made from.
    struct Drawn {
        /// Settled, its borders in texels of the images.
        ModernPrograms::InterfaceLook look;
        ModernPrograms::InterfaceView view;
        InterfaceImages images;
    };

    VkPipeline Find(uint32_t masks, InterfaceBlend blend, const TargetFormats& targets, bool ahead);
    bool MakeRecords();
    static bool IsSame(const Drawn& a, const Drawn& b);
    /// Writes the blocks and the two records. @param record  among all of the buffer
    bool Fill(const Drawn& drawn, const Slice& blocks, uint32_t record);

    Context* m_context = nullptr;
    Frames* m_frames = nullptr;
    Bindless* m_bindless = nullptr;
    std::shared_ptr<TranslatedPrograms> m_programs;
    GroundPipelines m_maker;
    std::array<FoundPrograms, 1 + ModernPrograms::MAX_INTERFACE_MASKS> m_found;
    std::vector<Made> m_made;

    /// Those of the pixel stage for each submission under way, then those of the vertex stage.
    Buffer m_records;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    VkDescriptorSet m_set = VK_NULL_HANDLE;
    /// The submission memory was refused in, 0 for none: it is not asked for again before the next one.
    uint64_t m_refusedIn = 0;

    // Of the submission of the last draw.
    uint64_t m_submission = 0;
    uint32_t m_recordCount = 0;
    /// The last draw, whose record the next one takes when it is the same.
    Drawn m_last;
};

} // namespace GxVk
