#include "engine/graphics/device/vulkan/PlayerPrograms.h"
#include "engine/graphics/device/vulkan/GroundPipelines.h"
#include "engine/graphics/device/vulkan/ProgramNeeds.h"
#include "engine/graphics/device/vulkan/TranslatedPrograms.h"
#include "engine/storm/storm.h"

namespace GxVk {

// MayPair is not to be asked for programs of RecordForm::Single, whose record is the same for every draw of a call.
static_assert(TranslatedPrograms::CHOICES.form == ModernPrograms::RecordForm::NumberedByDraw);

/**
 * @param get  the program of words that are there: nothing while it is on its way, null when this device has none of it
 */
template <typename GetProgram>
static FoundPrograms FindPair(TranslatedPrograms& programs, const ModernPrograms::ProgramPair& chosen, ModernPrograms::CallRecords records, GetProgram&& get) {
    // A path that forgot to say One: the start has not translated what it asks for.
    STORM_ASSERT(records == ModernPrograms::CallRecords::One || !ModernPrograms::IsPushedOnly(TranslatedPrograms::CHOICES, chosen.pixel.container));

    const auto find = [&](const ModernPrograms::ProgramName& name) -> std::optional<const Program*> {
        const auto words = programs.Find(name, records);
        return !words ? std::nullopt : words->empty() ? std::optional<const Program*>(nullptr) : get(*words);
    };
    const std::optional<const Program*> vertex = find(chosen.vertex);
    const std::optional<const Program*> pixel = find(chosen.pixel);

    if ((vertex && !*vertex) || (pixel && !*pixel)) {
        return {};
    }

    if (!vertex || !pixel) {
        return { FoundPrograms::State::Later };
    }

    const bool isPair = ModernPrograms::MayPair((*vertex)->recordNumber, (*pixel)->recordNumber, records);
    STORM_ASSERT(isPair);
    return isPair ? FoundPrograms{ FoundPrograms::State::Ready, *vertex, *pixel, records } : FoundPrograms{};
}

FoundPrograms FindPlayerPrograms(TranslatedPrograms& programs, Pipelines& pipelines, const ModernPrograms::ProgramPair& chosen, ModernPrograms::CallRecords records) {
    return FindPair(programs, chosen, records, [&pipelines](std::span<const uint32_t> words) -> std::optional<const Program*> {
        return HasNeeds(pipelines.GetFeatures(), words) ? pipelines.GetProgram(words.data(), words.size_bytes(), "main", nullptr, 0) : nullptr;
    });
}

FoundPrograms FindPlayerPrograms(TranslatedPrograms& programs, GroundPipelines& maker, const ModernPrograms::ProgramPair& chosen, ModernPrograms::CallRecords records) {
    return FindPair(programs, chosen, records, [&maker](std::span<const uint32_t> words) { return maker.GetProgram(words); });
}

ModernPrograms::Matrix TurnOver(ModernPrograms::Matrix viewToClip) {
    for (uint32_t row = 0; row < 4; row++) {
        viewToClip.m[row * 4 + 1] = -viewToClip.m[row * 4 + 1];
    }

    return viewToClip;
}

} // namespace GxVk
