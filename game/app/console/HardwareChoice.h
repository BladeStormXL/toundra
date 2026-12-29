#pragma once

#include <cstdint>
#include <vector>
#include "engine/math/C2iVector.h"

/**
 * The choices of a first start that depend on the computer, apart from what reads the computer, so that they can be
 * checked with the values of any other one.
 */
namespace HardwareChoice {
    /**
     * @param rates the refresh rates the screen has at the size asked for
     * @return the rate nearest to the one asked for, the higher of two as near; 0 when the screen gives none
     */
    inline uint32_t NearestRefreshRate(const std::vector<uint32_t>& rates, uint32_t asked) {
        uint32_t nearest = 0;
        uint32_t nearestGap = UINT32_MAX;

        for (const uint32_t rate : rates) {
            const uint32_t gap = rate > asked ? rate - asked : asked - rate;

            if (gap < nearestGap || (gap == nearestGap && rate > nearest)) {
                nearest = rate;
                nearestGap = gap;
            }
        }

        return nearest;
    }

    /**
     * The sizes offered for a full screen, of those a screen has: from 640x480, about as wide as 5 to 4 at least. The desktop's own is always
     * one of them, whatever its shape: a screen may stand upright.
     *
     * @param desktop  0 by 0 when it is not known
     * @return in the order they came, a size once when the same ones follow each other
     */
    inline std::vector<C2iVector> OfferedSizes(const std::vector<C2iVector>& sizes, const C2iVector& desktop) {
        std::vector<C2iVector> offered;
        bool hasDesktop = desktop.x <= 0 || desktop.y <= 0;

        for (const C2iVector& size : sizes) {
            const bool isDesktop = size.x == desktop.x && size.y == desktop.y;

            if (!isDesktop && (size.x < 640 || size.y < 480 || static_cast<float>(size.x) / static_cast<float>(size.y) < 1.248f)) {
                continue;
            }

            if (offered.empty() || size.x != offered.back().x || size.y != offered.back().y) {
                offered.push_back(size);
                hasDesktop = hasDesktop || isDesktop;
            }
        }

        if (!hasDesktop) {
            offered.push_back(desktop);
        }

        return offered;
    }

    /**
     * Those of the sizes offered that the player chooses from: without the smallest, too small for the windows of the game, but all of them
     * for a screen that has nothing else.
     */
    inline std::vector<C2iVector> ShownSizes(const std::vector<C2iVector>& offered) {
        std::vector<C2iVector> shown;

        for (const C2iVector& size : offered) {
            if (size.x > 640 && size.y > 480) {
                shown.push_back(size);
            }
        }

        return shown.empty() ? offered : shown;
    }

    /**
     * Whether the size goes with the game to another screen as that of its desktop: it was the whole desktop of the screen the game leaves,
     * and the player asked for no size with the screen.
     *
     * @param desktop  that of the screen the game leaves
     */
    inline bool SizeFollowsScreen(const C2iVector& size, const C2iVector& desktop, bool isSizeAsked) {
        return !isSizeAsked && size.x == desktop.x && size.y == desktop.y;
    }

    /**
     * Whether the first settings are the low ones of the two the processor chooses between. The name of a processor
     * gives the speed it is sold at, which says little: a recent laptop sold at 1.1 GHz runs at three times that. Only a
     * computer with fewer than four processors, none sold at more than 1.5 GHz, is slow; an unknown speed is not.
     *
     * @param megahertz the speed the processor is sold at, 0 when unknown
     */
    inline bool IsSlowProcessor(uint32_t processors, uint32_t megahertz) {
        return processors < 4 && megahertz != 0 && megahertz <= 1500;
    }
}
