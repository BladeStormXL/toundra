#include "game/spells/SpellAmounts.h"
#include "game/data/records/SpellRec.h"
#include "game/entities/objects/Types.h"
#include "game/spells/SpellEnums.h"

// What the points of an effect count. An effect that is not here has points of another sort: a percentage, a number of
// charges, a distance, a creature... They are always shown as they are.

namespace Amounts {
    static Kinds OfSchools(int32_t schoolMask) {
        constexpr int32_t PHYSICAL = 0x01;
        constexpr int32_t MAGIC = 0x7E;
        Kinds kinds;

        if (schoolMask & PHYSICAL) {
            kinds.Add(Kind::Armor);
        }

        if (schoolMask & MAGIC) {
            kinds.Add(Kind::Resistance);
        }

        return schoolMask & (PHYSICAL | MAGIC) ? kinds : Kind::None;
    }

    static Kinds OfAura(int32_t aura, int32_t misc) {
        switch (aura) {
            case SPELL_AURA_PERIODIC_DAMAGE:
            case SPELL_AURA_DAMAGE_SHIELD:
            case SPELL_AURA_PROC_TRIGGER_DAMAGE:
            case SPELL_AURA_PERIODIC_LEECH:
                return Kind::Damage;

            case SPELL_AURA_PERIODIC_HEAL:
                return Kind::Healing;

            case SPELL_AURA_SCHOOL_ABSORB:
            case SPELL_AURA_MANA_SHIELD: // The damage it takes, not the mana.
            case SPELL_AURA_SCHOOL_HEAL_ABSORB:
                return Kind::Absorb;

            case SPELL_AURA_MOD_INCREASE_HEALTH:
            case SPELL_AURA_MOD_HEALTH_REGEN_IN_COMBAT:
            case SPELL_AURA_230: // More health, too.
                return Kind::Health;

            case SPELL_AURA_MOD_STAT:
                // One of the five, or -1 for all.
                return misc >= -1 && misc <= 4 ? Kind::Stat : Kind::None;

            case SPELL_AURA_MOD_ATTACK_POWER:
            case SPELL_AURA_MOD_RANGED_ATTACK_POWER:
                return Kind::AttackPower;

            case SPELL_AURA_MOD_DAMAGE_DONE:
            case SPELL_AURA_MOD_HEALING_DONE:
                return Kind::SpellPower;

            case SPELL_AURA_MOD_RATING:
                return Kind::Rating;

            case SPELL_AURA_MOD_RESISTANCE:
            case SPELL_AURA_MOD_BASE_RESISTANCE:
            case SPELL_AURA_MOD_TARGET_RESISTANCE:
            case SPELL_AURA_MOD_RESISTANCE_EXCLUSIVE:
                return OfSchools(misc);

            case SPELL_AURA_PERIODIC_ENERGIZE:
            case SPELL_AURA_MOD_INCREASE_ENERGY:
            case SPELL_AURA_MOD_POWER_REGEN:
                return OfPower(misc);

            default:
                return Kind::None;
        }
    }

    Kinds KindsOfEffect(const SpellRec& spell, uint32_t effect) {
        const int32_t misc = spell.m_effectMiscValue[effect];

        switch (spell.m_effect[effect]) {
            case SPELL_EFFECT_SCHOOL_DAMAGE:
            case SPELL_EFFECT_HEALTH_LEECH:
            case SPELL_EFFECT_WEAPON_DAMAGE_NOSCHOOL:
            case SPELL_EFFECT_WEAPON_DAMAGE:
            case SPELL_EFFECT_NORMALIZED_WEAPON_DMG:
                return Kind::Damage;

            case SPELL_EFFECT_HEAL:
            case SPELL_EFFECT_HEAL_MECHANICAL:
                return Kind::Healing;

            case SPELL_EFFECT_POWER_DRAIN:
            case SPELL_EFFECT_ENERGIZE:
            case SPELL_EFFECT_POWER_BURN:
                return OfPower(misc);

            case SPELL_EFFECT_APPLY_AURA:
            case SPELL_EFFECT_PERSISTENT_AREA_AURA:
            case SPELL_EFFECT_APPLY_AREA_AURA_PARTY:
            case SPELL_EFFECT_APPLY_AREA_AURA_RAID:
            case SPELL_EFFECT_APPLY_AREA_AURA_PET:
            case SPELL_EFFECT_APPLY_AREA_AURA_FRIEND:
            case SPELL_EFFECT_APPLY_AREA_AURA_ENEMY:
            case SPELL_EFFECT_APPLY_AREA_AURA_OWNER:
                return OfAura(spell.m_effectAura[effect], misc);

            default:
                return Kind::None;
        }
    }
}
