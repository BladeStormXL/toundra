#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>
#include <ankerl/unordered_dense.h>
#include "engine/graphics/device/modern-programs/KnownFields.h"
#include "engine/graphics/device/vulkan/GroundPipelines.h"
#include "engine/graphics/device/vulkan/Pipelines.h"

namespace GxVk {

/// The blocks of a draw that have such fields, by their registers in the pixel stage.
enum class FieldBlock : uint32_t {
    Surface = 0,
    Cells = 4,
    Scene = 5,
    ExtraLight = 7,
    Light = 8,
    Shadows = 9,
};

/**
 * The values a draw has of the fields a pipeline may be given (KnownFields.h), and which of them are known. They are taken from the bytes that
 * were filled for the draw, never from what the bytes were made of, and never from the memory of the card.
 */
struct DrawFields {
    /// Bit i: that of KnownFields()[i].
    uint32_t known = 0;
    ModernPrograms::FieldValues values;

    /**
     * Takes the fields of one block.
     *
     * @param block  as it was filled, in ordinary memory. A field past its end stays unknown
     */
    void Take(FieldBlock which, std::span<const std::byte> block);
    /// What `over` knows takes the place of what is here.
    void Put(const DrawFields& over);
};

/**
 * Pipelines that leave out what the values of some fields switch off, for the draws of one renderer. They draw the same as the ordinary ones, for
 * draws that have these values and for no other.
 *
 * A pixel program has two sets of values at most. A set is chosen once its values have been drawn for some seconds, and its pipelines are made after
 * all others by the thread that makes those. Until one is there, and for any other value, the ordinary pipeline is the right one: nothing waits.
 *
 * On the main thread. The order of a caller: it fills the blocks of a draw, takes the values from them, and asks Choose.
 */
class FoldedPipelines {
    public:
    /// The most sets of values of a pixel program at one time.
    static constexpr uint32_t MOST_SETS = 2;
    /// How long values are drawn, without a gap of LONGEST_GAP, before pipelines are made for them.
    static constexpr std::chrono::milliseconds STEADY{ 3000 };
    static constexpr std::chrono::milliseconds LONGEST_GAP{ 1000 };
    /// A set that was not drawn for this long gives its place to other steady values.
    static constexpr std::chrono::milliseconds UNSEEN{ 10000 };
    /// How often the sets and the pipelines that are on their way are looked at.
    static constexpr std::chrono::milliseconds STEP{ 250 };

    /// What is known of an ordinary pipeline. It stays where it is until Destroy.
    struct Folds;

    FoldedPipelines();
    ~FoldedPipelines();
    FoldedPipelines(const FoldedPipelines&) = delete;
    FoldedPipelines& operator=(const FoldedPipelines&) = delete;

    /**
     * @param maker  makes the ordinary ones too
     * @param name   of the renderer, for the log of a build with the debug features
     */
    void Create(Pipelines& pipelines, GroundPipelines& maker, const char* name);
    /// Before that of the maker and of the pipelines.
    void Destroy();

    /// Before the draws of a picture are chosen: the only place where sets change and pipelines are asked for.
    void Step(std::chrono::steady_clock::time_point now);
    /**
     * @param pipeline  the ordinary one of the description
     * @return null when its pixel program offers no field
     */
    Folds* Find(const PipelineDesc& desc, VkPipeline pipeline);
    /**
     * What a draw is made with, once its blocks are filled.
     *
     * @param folds   of `pipeline`; null for a draw that is never folded
     * @param fields  of the draw. For a call of several draws, those that all of them have
     */
    VkPipeline Choose(Folds* folds, VkPipeline pipeline, const DrawFields& fields);

    private:
    struct ProgramFolds;

    void Promote(ProgramFolds& program);
    void Ask(Folds& folds);

    Pipelines* m_pipelines = nullptr;
    GroundPipelines* m_maker = nullptr;
    std::chrono::steady_clock::time_point m_now;
    std::chrono::steady_clock::time_point m_steppedAt;
    /// Both only grow, at their ends.
    std::vector<std::unique_ptr<ProgramFolds>> m_programs;
    std::vector<std::unique_ptr<Folds>> m_folds;
    ankerl::unordered_dense::map<VkPipeline, Folds*> m_foldsOf;
    const char* m_name = "";
#ifdef TOUNDRA_DEBUG_FEATURES
    /// The draws that could have had a folded pipeline, and those that had one.
    uint64_t m_draws = 0;
    uint64_t m_folded = 0;
#endif
};

} // namespace GxVk
