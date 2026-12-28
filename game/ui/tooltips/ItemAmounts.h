#pragma once

#include <cstdint>
#include "game/extensions/Amounts.h"

/** The numbers of the items, as an extension wants them shown. */
namespace Amounts {
    /** The kind of an ITEM_MOD_TYPE. */
    Kind OfItemStat(uint32_t type);
    /** The kind of a total of CGItemStatsSummary, by its STAT_SUMMARY place. */
    Kind OfItemTotal(uint32_t total);

    // The two ends of the damage of a weapon, each made whole towards the outside, a hair excepted.
    Both<int32_t> LeastDamage(float value);
    Both<int32_t> MostDamage(float value);
}
