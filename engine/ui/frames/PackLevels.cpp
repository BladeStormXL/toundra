#include "engine/ui/frames/PackLevels.h"
#include <algorithm>

uint32_t PackLevels(std::span<PackedLevel> levels, uint32_t topLevel) {
    if (std::ranges::any_of(levels, &PackedLevel::isFixed)) {
        uint32_t next = 0;

        for (PackedLevel& level : levels) {
            level.to = level.isFixed ? level.from : next;
            next = level.to + 1;
        }

        return next;
    }

    uint32_t moved = 0; // How far the gaps closed so far have moved the levels that remain.
    uint32_t looked = 0; // The level the search for a gap is at.

    for (std::size_t i = 0; i < levels.size();) {
        const uint32_t level = levels[i].from - moved;

        if (level < looked) {
            // The search went on from where this one was before it moved: a gap before it is not seen.
            levels[i++].to = level;
        } else if (level == looked) {
            levels[i++].to = level;
            looked++;
        } else {
            moved += level - looked;
            topLevel -= level - looked;
            looked = level;
        }
    }

    return std::min(topLevel, looked);
}
