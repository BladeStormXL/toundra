#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/formats/tables/NewerRows.h"
#include "engine/formats/tables/StockRows.h"
#include "engine/formats/tables/TableFiles.h"

/**
 * The rows of the tables of the small plants of the ground, as the client holds them: one type a table, with the
 * columns of the newer file. A row is filled from the 3.3.5 file (.dbc) or from the newer one (.db2), each from its own fields. When both
 * have its id each row stays as its file has it; Tables.h says which one the id finds.
 * A member neither gives keeps the value given here.
 */

/** What grows on a ground texture: up to four models, how often each, and how many in all. */
struct GroundEffectTextureRow {
    static constexpr Formats::TableFiles FILES = { .stock = "GroundEffectTexture", .newer = "GroundEffectTexture" };
    static constexpr uint32_t DOODADS = 4;

    uint32_t id = 0;
    uint32_t density = 0;
    /// The kind of ground, for the sound of steps.
    uint32_t sound = 0;
    /// GroundEffectDoodad rows. A place that is not used holds all its bits set, in the width of its file.
    uint32_t doodadId[DOODADS] = {};
    int32_t doodadWeight[DOODADS] = {};

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(GroundEffectTextureRow, id), 1, U32 },
            { "Density", offsetof(GroundEffectTextureRow, density), 1, U32 },
            { "Sound", offsetof(GroundEffectTextureRow, sound), 1, U32 },
            { "DoodadID", offsetof(GroundEffectTextureRow, doodadId), DOODADS, U32 },
            { "DoodadWeight", offsetof(GroundEffectTextureRow, doodadWeight), DOODADS, I32 },
        };
        return COLUMNS;
    }

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&GroundEffectTextureRow::id),
            &GroundEffectTextureRow::doodadId,
            &GroundEffectTextureRow::doodadWeight,
            &GroundEffectTextureRow::density,
            &GroundEffectTextureRow::sound);
    }
};

/** One small model of the ground. */
struct GroundEffectDoodadRow {
    static constexpr Formats::TableFiles FILES = { .stock = "GroundEffectDoodad", .newer = "GroundEffectDoodad", .with = "GroundEffectTexture", .neededBy = "GroundEffectTexture" };

    uint32_t id = 0;
    /// FileDataID of the model, in a newer file; 0 in a 3.3.5 one, which names it by `path`.
    uint32_t model = 0;
    /// The file of the model inside the folder of the small models, in a 3.3.5 file; empty in a newer one.
    const char* path = "";
    uint32_t flags = 0;
    float animScale = 0.0f;
    float pushScale = 0.0f;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(GroundEffectDoodadRow, id), 1, U32 },
            { "ModelFileID", offsetof(GroundEffectDoodadRow, model), 1, U32 },
            { "Flags", offsetof(GroundEffectDoodadRow, flags), 1, U32 },
            { "Animscale", offsetof(GroundEffectDoodadRow, animScale), 1, F32 },
            { "Pushscale", offsetof(GroundEffectDoodadRow, pushScale), 1, F32 },
        };
        return COLUMNS;
    }

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&GroundEffectDoodadRow::id),
            &GroundEffectDoodadRow::path,
            &GroundEffectDoodadRow::flags);
    }
};
