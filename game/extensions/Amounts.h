#pragma once

#include <cstdint>
#include <string>
#include "game/extensions/ext_tables.h"

/**
 * The numbers of the game as they are shown: multiplied by the factor an extension gave for their kind (the table "amounts"
 * of ext_tables.h). Only what is written goes through here: the client counts, compares and chooses with the real numbers.
 */
namespace Amounts {
    enum class Kind : uint32_t {
        Damage = EXT_AMOUNT_DAMAGE,
        Healing = EXT_AMOUNT_HEALING,
        Absorb = EXT_AMOUNT_ABSORB,
        Threat = EXT_AMOUNT_THREAT,
        WeaponDamage = EXT_AMOUNT_WEAPON_DAMAGE,
        Stat = EXT_AMOUNT_STAT,
        Rating = EXT_AMOUNT_RATING,
        AttackPower = EXT_AMOUNT_ATTACK_POWER,
        SpellPower = EXT_AMOUNT_SPELL_POWER,
        Armor = EXT_AMOUNT_ARMOR,
        Block = EXT_AMOUNT_BLOCK,
        Resistance = EXT_AMOUNT_RESISTANCE,
        Health = EXT_AMOUNT_HEALTH,
        Mana = EXT_AMOUNT_MANA,
        None = EXT_AMOUNT_KINDS, // always real
    };

    // Whether a kind has another factor than 1.
    extern bool g_multiplied;
    double Multiply(Kind kind, double value);

    /** The number to show for `value`, not rounded: `value` itself as long as no extension asked for another. */
    inline double Shown(Kind kind, double value) {
        return g_multiplied ? Multiply(kind, value) : value;
    }

    /** The kind of an amount of this POWER_TYPE: only mana has one. */
    Kind OfPower(int32_t powerType);

    /** The number to show, whole, as text: the nearest one, half away from zero. */
    std::string Print(Kind kind, double value);
    /** The same for the texts over the heads, which an extension may want short. */
    std::string PrintOverHead(Kind kind, double value);
}
