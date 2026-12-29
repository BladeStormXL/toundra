#include "engine/graphics/device/vulkan/FoldedPipelines.h"
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <cstring>
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/vulkan/FoldCheck.h"

namespace GxVk {

namespace {

namespace Modern = ModernPrograms;
using Clock = std::chrono::steady_clock;

/// Values a program is drawn with that no set has.
constexpr uint32_t CANDIDATES = 4;

/// Calls @p visit with the number of each bit.
template <typename Visit>
void ForEachBit(uint32_t bits, Visit&& visit) {
    for (; bits; bits &= bits - 1) {
        visit(static_cast<uint32_t>(std::countr_zero(bits)));
    }
}

/// The fields pipelines are given. Debug feature: WOW_VK_FOLD_FIELDS has the bits of those that are, to measure what one brings.
uint32_t FieldsInUse() {
#ifdef TOUNDRA_DEBUG_FEATURES
    if (const char* const bits = getenv("WOW_VK_FOLD_FIELDS"); bits && *bits) {
        return static_cast<uint32_t>(strtoul(bits, nullptr, 0));
    }
#endif

    return (1u << Modern::KNOWN_FIELDS) - 1;
}

} // namespace

struct FoldedPipelines::ProgramFolds {
    struct Set {
        /// Null for a free place.
        const Program* program = nullptr;
        Modern::FieldValues values;
        Clock::time_point seen;
    };

    struct Candidate {
        Modern::FieldValues values;
        uint64_t draws = 0;
        Clock::time_point first;
        Clock::time_point last;
    };

    const Program* pixel = nullptr;
    Modern::OfferedFields offered;
    std::array<Set, MOST_SETS> sets;
    std::array<Candidate, CANDIDATES> candidates;
};

struct FoldedPipelines::Folds {
    struct Folded {
        VkPipeline pipeline = VK_NULL_HANDLE;
        /// Something was drawn that would have had it.
        bool isWanted = false;
        bool isRefused = false;
    };

    PipelineDesc desc;
    ProgramFolds* program = nullptr;
    /// For the sets of the program.
    std::array<Folded, MOST_SETS> folded;
};

void DrawFields::Take(FieldBlock which, std::span<const std::byte> block) {
    const std::span fields = Modern::KnownFields();

    for (uint32_t i = 0; i < fields.size(); i++) {
        if (fields[i].blockRegister == static_cast<uint32_t>(which) && fields[i].byteOffset + sizeof(uint32_t) <= block.size()) {
            memcpy(&this->values.words[i], block.data() + fields[i].byteOffset, sizeof(uint32_t));
            this->known |= 1u << i;
        }
    }
}

void DrawFields::Put(const DrawFields& over) {
    this->known |= over.known;
    ForEachBit(over.known, [&](uint32_t i) { this->values.words[i] = over.values.words[i]; });
}

FoldedPipelines::FoldedPipelines() = default;

FoldedPipelines::~FoldedPipelines() = default;

void FoldedPipelines::Create(Pipelines& pipelines, GroundPipelines& maker, const char* name) {
    this->m_name = name;
    this->m_pipelines = &pipelines;
    this->m_maker = &maker;
}

void FoldedPipelines::Destroy() {
#ifdef TOUNDRA_DEBUG_FEATURES
    if (this->m_draws) {
        size_t ready = 0;

        for (const std::unique_ptr<Folds>& folds : this->m_folds) {
            ready += std::ranges::count_if(folds->folded, [](const Folds::Folded& folded) { return folded.pipeline != VK_NULL_HANDLE; });
        }

        CGxDevice::Log("Vulkan: folded pipelines of the %s: %zu for %zu ordinary ones of %zu programs, for %llu of %llu draws", this->m_name, ready, this->m_folds.size(), this->m_programs.size(),
            static_cast<unsigned long long>(this->m_folded), static_cast<unsigned long long>(this->m_draws));
    }

    this->m_draws = this->m_folded = 0;
#endif
    this->m_foldsOf.clear();
    this->m_folds.clear();
    this->m_programs.clear();
    this->m_pipelines = nullptr;
    this->m_maker = nullptr;
}

FoldedPipelines::Folds* FoldedPipelines::Find(const PipelineDesc& desc, VkPipeline pipeline) {
    if (!this->m_maker || !pipeline || !desc.pixel) {
        return nullptr;
    }

    const auto found = this->m_foldsOf.find(pipeline);

    if (found != this->m_foldsOf.end()) {
        return found->second;
    }

    const Modern::OfferedFields offered = { desc.pixel->offered.bits & FieldsInUse() };
    Folds* folds = nullptr;

    if (offered.bits) {
        auto program = std::ranges::find_if(this->m_programs, [&desc](const auto& one) { return one->pixel == desc.pixel; });

        if (program == this->m_programs.end()) {
            this->m_programs.push_back(std::make_unique<ProgramFolds>());
            program = this->m_programs.end() - 1;
            (*program)->pixel = desc.pixel;
            (*program)->offered = offered;
        }

        folds = this->m_folds.emplace_back(std::make_unique<Folds>()).get();
        folds->desc = desc;
        folds->program = program->get();
    }

    this->m_foldsOf.emplace(pipeline, folds);
    return folds;
}

VkPipeline FoldedPipelines::Choose(Folds* folds, VkPipeline pipeline, const DrawFields& fields) {
    if (!folds || !CGxDevice::s_wantsFoldedPipelines) {
        return pipeline;
    }

    ProgramFolds& program = *folds->program;
#ifdef TOUNDRA_DEBUG_FEATURES
    this->m_draws++;
#endif

    // Nothing is known of such a draw.
    if ((fields.known & program.offered.bits) != program.offered.bits) {
        return pipeline;
    }

    Modern::FieldValues values;
    ForEachBit(program.offered.bits, [&](uint32_t i) { values.words[i] = fields.values.words[i]; });

    for (uint32_t i = 0; i < MOST_SETS; i++) {
        ProgramFolds::Set& set = program.sets[i];

        if (set.program && set.values == values) {
            Folds::Folded& folded = folds->folded[i];
            set.seen = this->m_now;
            folded.isWanted = true;
#ifdef TOUNDRA_DEBUG_FEATURES
            this->m_folded += folded.pipeline != VK_NULL_HANDLE;
#endif
            return folded.pipeline ? folded.pipeline : pipeline;
        }
    }

    // Those that are not drawn any more give their place first.
    ProgramFolds::Candidate* to = &program.candidates[0];

    for (ProgramFolds::Candidate& candidate : program.candidates) {
        if (candidate.draws && candidate.values == values) {
            to = &candidate;
            break;
        }

        if (candidate.last < to->last) {
            to = &candidate;
        }
    }

    const bool isOld = !to->draws || this->m_now - to->last > LONGEST_GAP;

    // All places have values that are still drawn: if these took one, and others then took theirs, none would ever become steady.
    if (!isOld && to->values != values) {
        return pipeline;
    }

    if (isOld) {
        *to = { values, 0, this->m_now, this->m_now };
    }

    to->draws++;
    to->last = this->m_now;
    return pipeline;
}

void FoldedPipelines::Step(Clock::time_point now) {
    this->m_now = now;

    if (!this->m_maker || !CGxDevice::s_wantsFoldedPipelines || now - this->m_steppedAt < STEP) {
        return;
    }

    this->m_steppedAt = now;

    for (const std::unique_ptr<ProgramFolds>& program : this->m_programs) {
        this->Promote(*program);
    }

    for (const std::unique_ptr<Folds>& folds : this->m_folds) {
        this->Ask(*folds);
    }
}

void FoldedPipelines::Promote(ProgramFolds& program) {
    ProgramFolds::Candidate* best = nullptr;

    for (ProgramFolds::Candidate& candidate : program.candidates) {
        const bool isSteady = candidate.draws && this->m_now - candidate.last <= LONGEST_GAP && candidate.last - candidate.first >= STEADY;

        if (isSteady && (!best || candidate.draws > best->draws)) {
            best = &candidate;
        }
    }

    if (!best) {
        return;
    }

    const auto place = std::ranges::find_if(program.sets, [this](const ProgramFolds::Set& set) { return !set.program || this->m_now - set.seen >= UNSEEN; });

    if (place == program.sets.end()) {
        return;
    }

    const size_t number = static_cast<size_t>(place - program.sets.begin());

    if (place->program) {
        // The pipelines themselves stay with the others: values that come back find them.
        for (const std::unique_ptr<Folds>& folds : this->m_folds) {
            if (folds->program == &program) {
                folds->folded[number] = {};
            }
        }
    }

    *place = { this->m_pipelines->GetFolded(*program.pixel, program.offered, best->values), best->values, this->m_now };
    *best = {};
}

void FoldedPipelines::Ask(Folds& folds) {
    for (uint32_t i = 0; i < MOST_SETS; i++) {
        Folds::Folded& folded = folds.folded[i];

        if (folded.isWanted && !folded.pipeline && !folded.isRefused) {
            PipelineDesc desc = folds.desc;
            desc.pixel = folds.program->sets[i].program;
            folded.pipeline = this->m_maker->Get(desc, &folded.isRefused, true);
#ifdef TOUNDRA_DEBUG_FEATURES
            FoldCheck::Get().NotePipeline(folded.pipeline, folds.program->offered, folds.program->sets[i].values);
#endif
        }
    }
}

} // namespace GxVk
