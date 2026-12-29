#pragma once

#include "engine/graphics/device/modern-programs/Frame.h"
#include "engine/graphics/device/modern-programs/SpirvRecords.h"
#include "engine/graphics/device/vulkan/Pipelines.h"

namespace GxVk {

class GroundPipelines;
class TranslatedPrograms;

/** The two programs of a draw, once somebody has them. */
struct FoundPrograms {
    enum class State {
        Ready,
        /// Ask again: they are on their way.
        Later,
        /// There are none for this kind, and there will be none for this device.
        Never,
    };

    State state = State::Never;
    /// Both, when they are ready.
    const Program* vertex = nullptr;
    const Program* pixel = nullptr;
    /// What they were asked for. A call of several draws, each with a record of its own, asserts that it is Many: with One a pixel may read
    /// the record of the first draw in all of them, and nothing else sees it.
    ModernPrograms::CallRecords records = ModernPrograms::CallRecords::One;
};

/**
 * Two programs of the player's files, for a device. It never waits: both are asked for before one of them is looked at.
 *
 * @param records  One where each call drawn with them is a direct one, of one copy or of many, Many for an indirect call
 * @return Never also for two that do not find the same record in such a call
 */
FoundPrograms FindPlayerPrograms(TranslatedPrograms& programs, Pipelines& pipelines, const ModernPrograms::ProgramPair& chosen, ModernPrograms::CallRecords records);
/// The same, with the programs made by the thread of `maker`: for who has many of them.
FoundPrograms FindPlayerPrograms(TranslatedPrograms& programs, GroundPipelines& maker, const ModernPrograms::ProgramPair& chosen, ModernPrograms::CallRecords records);

/// From the view to the clip space of this device, where up is the other way than in the one the caller has.
ModernPrograms::Matrix TurnOver(ModernPrograms::Matrix viewToClip);

} // namespace GxVk
