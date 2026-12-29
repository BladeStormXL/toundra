#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/formats/tables/NewerRows.h"

/** What a newer sound adds to its row (SoundKitRow::soundKitAdvancedId): of it the time it waits before it is heard. The rest is not read. */
struct SoundKitAdvancedRow {
    static constexpr Formats::TableFiles FILES = { .newer = "SoundKitAdvanced", .layout = 0xF65DB810, .with = "SpellVisual" };

    uint32_t id = 0;
    /// In milliseconds: a time between the two, another one each time it plays.
    uint32_t delayMin = 0;
    uint32_t delayMax = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(SoundKitAdvancedRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(SoundKitAdvancedRow, delayMin), 11, 1, U32 },
            { offsetof(SoundKitAdvancedRow, delayMax), 12, 1, U32 },
        };
        return COLUMNS;
    }
};
