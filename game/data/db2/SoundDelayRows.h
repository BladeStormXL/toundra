#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/formats/tables/NewerRows.h"

/** What a newer sound adds to its row (SoundKitRow::soundKitAdvancedId): of it the time it waits before it is heard. The rest is not read. */
struct SoundKitAdvancedRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SoundKitAdvanced", .with = "SoundKit" };

    uint32_t id = 0;
    /// In milliseconds: a time between the two, another one each time it plays.
    uint32_t delayMin = 0;
    uint32_t delayMax = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(SoundKitAdvancedRow, id), 1, U32 },
            { "DelayMin", offsetof(SoundKitAdvancedRow, delayMin), 1, U32 },
            { "DelayMax", offsetof(SoundKitAdvancedRow, delayMax), 1, U32 },
        };
        return COLUMNS;
    }
};
