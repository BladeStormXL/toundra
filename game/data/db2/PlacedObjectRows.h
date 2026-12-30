#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/formats/tables/NewerRows.h"

/**
 * The rows of the two newer tables (.db2) by which a map has props that none of its tiles names. They have no 3.3.5 file: the 3.3.5
 * GameObjectDisplayInfo stays with the game objects a server sends. game/world/doodads/PlacedObjects.h places them.
 */

/** An object of a map: where it stands, what it looks like, and who sees it. */
struct PlacedObjectRow {
    static constexpr Formats::TableFiles FILES = { .newer = "GameObjects" };

    enum TYPE : uint32_t {
        /// An object that does nothing when it is used. The other types are the types of the game objects of a server.
        TYPE_GENERIC = 5,
    };

    enum PHASE_USE : uint32_t {
        /// Seen by everybody, whatever the phase.
        PHASE_USE_ALWAYS = 0x1,
        /// Seen by who is not in the phase.
        PHASE_USE_INVERSE = 0x2,
    };

    static constexpr uint32_t PROPERTIES = 8;
    /// For TYPE_GENERIC, the property that keeps the object from the players.
    static constexpr uint32_t PROPERTY_SERVER_ONLY = 2;

    uint32_t id = 0;
    /// In the world: x to the north, y to the west, z up.
    float position[3] = {};
    /// A quaternion: x, y, z, w.
    float rotation[4] = {};
    uint32_t map = 0;
    /// The row of PlacedObjectDisplayRow.
    uint32_t display = 0;
    float scale = 1.0f;
    uint32_t type = 0;
    uint32_t phaseUse = 0;
    /// A phase, or a group of phases. Both 0: the object is there outside of all phases.
    uint32_t phase = 0;
    uint32_t phaseGroup = 0;
    /// What they mean depends on the type.
    uint32_t properties[PROPERTIES] = {};

    /// Whether the object is a prop. An object of another type does something for who uses it: it is left to the server.
    bool IsProp() const { return this->type == TYPE_GENERIC && !this->properties[PROPERTY_SERVER_ONLY]; }
    bool HasPhase() const { return this->phase || this->phaseGroup; }

    /**
     * Whether a player sees the object.
     *
     * @param inPhase    the player is in its phase, or in one of its group; not asked for an object without a phase
     */
    bool IsSeen(bool inPhase) const {
        return (this->phaseUse & PHASE_USE_ALWAYS) || (!this->HasPhase() || inPhase) != ((this->phaseUse & PHASE_USE_INVERSE) != 0);
    }

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(PlacedObjectRow, id), 1, U32 },
            { "Pos", offsetof(PlacedObjectRow, position), 3, F32 },
            { "Rot", offsetof(PlacedObjectRow, rotation), 4, F32 },
            { "OwnerID", offsetof(PlacedObjectRow, map), 1, U32 },
            { "DisplayID", offsetof(PlacedObjectRow, display), 1, U32 },
            { "Scale", offsetof(PlacedObjectRow, scale), 1, F32 },
            { "TypeID", offsetof(PlacedObjectRow, type), 1, U32 },
            { "PhaseUseFlags", offsetof(PlacedObjectRow, phaseUse), 1, U32 },
            { "PhaseID", offsetof(PlacedObjectRow, phase), 1, U32 },
            { "PhaseGroupID", offsetof(PlacedObjectRow, phaseGroup), 1, U32 },
            { "PropValue", offsetof(PlacedObjectRow, properties), PROPERTIES, U32 },
        };
        return COLUMNS;
    }
};

/** What an object looks like. */
struct PlacedObjectDisplayRow {
    static constexpr Formats::TableFiles FILES = { .newer = "GameObjectDisplayInfo", .with = "GameObjects", .neededBy = "GameObjects" };

    uint32_t id = 0;
    /// The room its file takes, before the size and the turn of the object: the lowest corner, then the highest.
    float box[6] = {};
    /// FileDataID of the model, 0 for a display that is a creature or an item.
    uint32_t model = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(PlacedObjectDisplayRow, id), 1, U32 },
            { "GeoBox", offsetof(PlacedObjectDisplayRow, box), 6, F32 },
            { "FileDataID", offsetof(PlacedObjectDisplayRow, model), 1, U32 },
        };
        return COLUMNS;
    }
};
