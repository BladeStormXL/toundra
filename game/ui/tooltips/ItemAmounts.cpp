#include "game/ui/tooltips/ItemAmounts.h"
#include <cmath>
#include "game/ui/tooltips/Tooltip.h"

namespace Amounts {
    Kind OfItemStat(uint32_t type) {
        switch (type) {
            case ITEM_MOD_MANA:
            case ITEM_MOD_MANA_REGENERATION:
                return Kind::Mana;

            case ITEM_MOD_HEALTH:
            case ITEM_MOD_HEALTH_REGEN:
                return Kind::Health;

            case ITEM_MOD_AGILITY:
            case ITEM_MOD_STRENGTH:
            case ITEM_MOD_INTELLECT:
            case ITEM_MOD_SPIRIT:
            case ITEM_MOD_STAMINA:
                return Kind::Stat;

            case ITEM_MOD_ATTACK_POWER:
            case ITEM_MOD_RANGED_ATTACK_POWER:
            case ITEM_MOD_VERSATILITY:
                return Kind::AttackPower;

            case ITEM_MOD_SPELL_HEALING_DONE:
            case ITEM_MOD_SPELL_DAMAGE_DONE:
            case ITEM_MOD_SPELL_POWER:
                return Kind::SpellPower;

            case ITEM_MOD_ARMOR_PENETRATION_RATING:
                return Kind::Rating;

            case ITEM_MOD_SPELL_PENETRATION:
                return Kind::Resistance;

            case ITEM_MOD_BLOCK_VALUE:
                return Kind::Block;

            default:
                return type >= ITEM_MOD_DEFENSE_SKILL_RATING && type <= ITEM_MOD_EXPERTISE_RATING ? Kind::Rating : Kind::None;
        }
    }

    Kind OfItemTotal(uint32_t total) {
        if (total >= STAT_SUMMARY_ITEM_MOD && total < STAT_SUMMARY_BLOCK_VALUE) {
            return OfItemStat(total - STAT_SUMMARY_ITEM_MOD);
        }

        switch (total) {
            case STAT_SUMMARY_RESISTANCE:
                return Kind::Armor;

            case STAT_SUMMARY_ATTACK_POWER:
            case STAT_SUMMARY_MELEE_ATTACK_POWER:
            case STAT_SUMMARY_RANGED_ATTACK_POWER:
            case STAT_SUMMARY_FERAL_ATTACK_POWER:
                return Kind::AttackPower;

            case STAT_SUMMARY_BLOCK_VALUE:
                return Kind::Block;

            case STAT_SUMMARY_POWER_REGEN:
                return Kind::Mana;

            case STAT_SUMMARY_HEALTH_REGEN:
                return Kind::Health;

            default:
                return total < STAT_SUMMARY_ATTACK_POWER ? Kind::Resistance : Kind::None;
        }
    }

    template <typename Number>
    static Number WholeBelow(Number value) {
        return std::trunc(value <= 0 ? value - static_cast<Number>(0.99995) : value);
    }

    template <typename Number>
    static Number WholeAbove(Number value) {
        return std::trunc(value > 0 ? value + static_cast<Number>(0.99995) : value);
    }

    Both<int32_t> LeastDamage(float value) {
        return { static_cast<int32_t>(WholeBelow(value)), WholeBelow(ShownToCut(Kind::WeaponDamage, value)) };
    }

    Both<int32_t> MostDamage(float value) {
        return { static_cast<int32_t>(WholeAbove(value)), WholeAbove(ShownToCut(Kind::WeaponDamage, value)) };
    }
}
