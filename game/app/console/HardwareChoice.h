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
     * The level of graphicsQuality of the first start and of the defaults, by the kind of the card and its memory: the two that every driver tells, and that say most.
     * It is only where the player starts from, so the names of cards are not looked at.
     *
     *   the processor draws          0   whatever is left out counts
     *   a part of the processor      1   at 1920x1080 a recent one of AMD takes 16 ms for a town at 0 and 48 at 3, which is under 30 frames a second
     *   a card with 5000 MB or more  9   the highest level holds all its pictures and textures there, with room for a city
     *   from 3500 MB                 7   the shadows and the textures of 9 leave a card of 4 GB short of memory
     *   from 2500 MB                 5   as large as the textures of 7 are, those of a card of 3 GB would come and go
     *   from 1500 MB                 3   the smaller textures begin under 5, and a card of 2 GB is an old one
     *   less                         1
     *
     * The limits lie under the round numbers, since the driver keeps a part for itself.
     */
    inline uint32_t FirstQuality(bool isPartOfProcessor, bool isSoftware, uint64_t megabytes) {
        if (isSoftware) {
            return 0;
        }

        if (isPartOfProcessor) {
            return 1;
        }

        return megabytes >= 5000 ? 9 : megabytes >= 3500 ? 7 : megabytes >= 2500 ? 5 : megabytes >= 1500 ? 3 : 1;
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
