#pragma once

#include <cstdint>
#include "game/extensions/Amounts.h"

class SpellRec;

namespace Amounts {
    Kinds KindsOfEffect(const SpellRec& spell, uint32_t effect);

    /** The kinds of the points of an effect, Kind::None when they have none. Not looked for while nothing is multiplied. */
    inline Kinds OfEffect(const SpellRec& spell, uint32_t effect) {
        return g_multiplied ? KindsOfEffect(spell, effect) : Kinds();
    }
}
