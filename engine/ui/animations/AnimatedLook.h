#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>
#include "engine/math/C2Vector.h"

class CSimpleAnim;

/** 0 to 1, in the bytes of the interface. */
uint8_t AlphaByte(float alpha);

/** What an animation changes on its target, and the numbers it goes through. */
enum class AnimatedProperty : uint8_t {
    Alpha, // One.
    Scale, // Across, and up and down.
    Move, // To the right and up, in units of the interface.
    Turn, // Turns, clockwise.
    Coordinates, // Along the file and down it, in parts of the part of the file in use.
    Frames, // None: the cells of a sheet, one after the other.
    Angles, // Both ends of the sweep, in turns.
    Colour, // Red, green, blue and alpha.
};

/** What an animation does once an extension has said it, in place of what its class does. */
struct AnimationChange {
    AnimatedProperty property = AnimatedProperty::Alpha;
    /** It adds to the state of the target, else it replaces it. */
    bool isAdded = false;
    /** While it waits for its start it stands at `from`, unless another one of its order already changes the same. */
    bool isHeldAtStart = false;
    std::array<float, 4> from = {};
    std::array<float, 4> to = {};
    /** For the scale and the turn, in parts of the rectangle of the target: 0, 0 is its upper left. */
    std::array<float, 2> origin = {};
    /** Of the sheet. */
    uint32_t columns = 1;
    uint32_t rows = 1;
    uint32_t frames = 1;
};

/** How a piece of the interface is grown, turned and moved: lengths of the layout from its upper left corner, to the right and down. */
struct Placing {
    /** What one length to the right and one down become. */
    C2Vector across = C2Vector(1.0f, 0.0f);
    C2Vector down = C2Vector(0.0f, 1.0f);
    C2Vector corner = C2Vector(0.0f, 0.0f);

    /** The cosine and the sine. Those of the quarters are exact: what is turned by one lies on the same pixels. */
    static C2Vector DirectionOf(float turns);

    C2Vector Of(const C2Vector& place) const;
    void ThenScale(const C2Vector& origin, float x, float y);
    void ThenTurn(const C2Vector& origin, float turns);
    void ThenMove(float right, float up);
};

/**
 * What the animations of an extension make of a frame, a texture or a text now. It lies over the state of the target, which
 * is only read: a script changes and reads that one as if nothing played.
 */
struct AnimatedLook {
    /** Some numbers of the target: replaced by the last animation that does, then added to by all those that add. */
    struct Numbers {
        bool isUsed = false;
        bool isReplaced = false;
        std::array<float, 4> replaced = {};
        std::array<float, 4> added = {};

        float Of(std::size_t place, float own) const { return (isReplaced ? replaced[place] : own) + added[place]; }
        void Add(const std::array<float, 4>& values, bool isAdded);
        bool operator==(const Numbers&) const = default;
    };

    /** A scale or a turn around a point of the rectangle. */
    struct Around {
        std::array<float, 2> origin = {};
        std::array<float, 2> amount = {};

        bool operator==(const Around&) const = default;
    };

    /** A cell of a sheet. */
    struct Cell {
        uint32_t column = 0;
        uint32_t row = 0;
        uint32_t columns = 1;
        uint32_t rows = 1;

        bool operator==(const Cell&) const = default;
    };

    Numbers alpha;
    Numbers move;
    Numbers coordinates;
    Numbers angles;
    Numbers colour;
    std::optional<Around> scale;
    std::vector<Around> addedScales;
    /** In place of the turn the target has. */
    std::optional<Around> turn;
    std::vector<Around> addedTurns;
    std::optional<Cell> cell;

    /** Lays the change of an animation, 0 to 1 of the way, over those laid before. */
    void Lay(const AnimationChange& change, float progress);
    void Clear();
    bool HasColours() const { return alpha.isUsed || colour.isUsed; }
    /** It is drawn at another place, or in another size. */
    bool IsPlaced() const { return scale || !addedScales.empty() || turn || !addedTurns.empty() || move.isUsed; }
    /**
     * The scale, the turn and the move, in that order.
     *
     * @param unit     one unit of the interface in lengths of the layout
     * @param ownTurn  the turn the target has, which holds unless an animation replaces it
     */
    Placing PlacingIn(float width, float height, float unit, const Around& ownTurn) const;
    bool operator==(const AnimatedLook&) const = default;
};

/** What a target keeps as long as an animation of an extension names it. */
struct AnimatedTarget {
    /** They all name it. */
    std::vector<CSimpleAnim*> animations;
    AnimatedLook look;
    /** That of the update before. */
    AnimatedLook last;
    /** The cell a group left when it ended, and the animation it is of: it shows while no other one lays a cell. */
    std::optional<AnimatedLook::Cell> keptCell;
    const CSimpleAnim* keeper = nullptr;
    /** One of them plays: the look holds. */
    bool isActive = false;
    bool wasActive = false;
};
