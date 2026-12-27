#pragma once

#include <cstdint>
#include <span>

/** A level of a strata that at least one frame has. */
struct PackedLevel {
    uint32_t from;
    uint32_t to;
    bool isFixed;
};

/**
 * Gives the levels in use, from the lowest, their new numbers: the gaps close and the order stays. Without a fixed level the
 * numbers are those of the 3.3.5 client, which leaves some of the gaps that follow another one: scripts read them.
 *
 * @param topLevel  the first level above all the others, until now
 * @return the new one
 */
uint32_t PackLevels(std::span<PackedLevel> levels, uint32_t topLevel);
