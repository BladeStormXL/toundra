#include <algorithm>
#include <charconv>
#include <iterator>
#include <memory>
#include <unordered_map>
#include <vector>
#include "game/data/records/SpellRec.h"
#include "game/extensions/GivenSpells.h"
#include "game/spells/SpellValues.h"

namespace {

/// A spell in the words of the header, with what it points to.
struct Description {
    ext_spell spell = {};
    std::vector<ext_spell_effect> effects;
    std::vector<ext_spell_cost> costs;
    std::vector<ext_spell_visual> visuals;
};

/// By number. They never move: the extension holds their addresses.
std::unordered_map<int32_t, std::unique_ptr<const Description>> s_descriptions;

template <size_t COUNT>
void Copy(uint32_t (&to)[COUNT], const int32_t (&from)[COUNT]) {
    std::ranges::transform(from, to, [](int32_t word) { return static_cast<uint32_t>(word); });
}

template <size_t COUNT>
void Copy(int32_t (&to)[COUNT], const int32_t (&from)[COUNT]) {
    std::ranges::copy(from, to);
}

/// The number of a file in digits, 0 for an empty text.
uint32_t FileOf(const std::string& digits) {
    uint32_t file = 0;
    std::from_chars(digits.data(), digits.data() + digits.size(), file);
    return file;
}

ext_spell_effect EffectOf(const SpellRec& row, uint32_t place) {
    const SpellEffect& effect = row.Effect(place);
    const SpellRadiusRec* const radius = row.RadiusRow(place);
    ext_spell_effect out = {
        .struct_size = sizeof(ext_spell_effect),
        .index = place,
        .has = radius ? EXT_SPELL_EFFECT_RADIUS : 0,
        .effect = effect.kind,
        .aura = effect.aura,
        .base_points = effect.basePoints,
        .die_sides = effect.dieSides,
        .points_per_level = effect.pointsPerLevel,
        .points_per_combo = effect.pointsPerCombo,
        .bonus_coefficient = effect.bonusCoefficient,
        .target_a = effect.targetA,
        .target_b = effect.targetB,
        .radius = radius ? radius->m_radius : 0.0f,
        .radius_per_level = radius ? radius->m_radiusPerLevel : 0.0f,
        .radius_most = radius ? radius->m_radiusMax : 0.0f,
        .chain_targets = effect.chainTargets,
        .chain_amplitude = effect.chainAmplitude,
        .aura_period = effect.auraPeriod,
        .amplitude = effect.amplitude,
        .mechanic = effect.mechanic,
        .misc_value = effect.misc,
        .misc_value_b = effect.miscB,
        .item = effect.item,
        .trigger_spell = effect.triggerSpell,
        .class_mask = {},
    };
    Copy(out.class_mask, effect.classMask);
    return out;
}

ext_spell_cost CostOf(const SpellCost& cost) {
    return {
        .struct_size = sizeof(ext_spell_cost),
        .power_type = cost.powerType,
        .cost = cost.cost,
        .cost_per_level = cost.costPerLevel,
        .cost_percent = cost.costPercent,
        .per_second = cost.perSecond,
        .per_second_per_level = cost.perSecondPerLevel,
        .required_aura = cost.requiredAura,
        .text = *cost.text ? cost.text : nullptr,
    };
}

ext_spell_visual VisualOf(const SpellVisualChoice& choice) {
    return {
        .struct_size = sizeof(ext_spell_visual),
        .visual = choice.visual,
        .priority = choice.priority,
        .probability = choice.weight,
        .caster_player_condition = choice.conditions[EXT_CONDITION_CASTER_PLAYER - 1],
        .caster_unit_condition = choice.conditions[EXT_CONDITION_CASTER_UNIT - 1],
        .viewer_player_condition = choice.conditions[EXT_CONDITION_VIEWER_PLAYER - 1],
        .viewer_unit_condition = choice.conditions[EXT_CONDITION_VIEWER_UNIT - 1],
    };
}

/// The rows of the small tables, by value.
void PutRows(const SpellRec& row, ext_spell& out) {
    if (const SpellCastTimesRec* const time = row.CastTimeRow()) {
        out.has |= EXT_SPELL_CAST_TIME;
        out.cast_time = time->m_base;
        out.cast_time_per_level = time->m_perLevel;
        out.cast_time_least = time->m_minimum;
    }

    if (const SpellDurationRec* const duration = row.DurationRow()) {
        out.has |= EXT_SPELL_DURATION;
        out.duration = duration->m_duration;
        out.duration_per_level = duration->m_durationPerLevel;
        out.duration_most = duration->m_maxDuration;
    }

    if (const SpellRangeRec* const range = row.RangeRow()) {
        out.has |= EXT_SPELL_RANGE;
        out.range_least = range->m_rangeMin[0];
        out.range_least_friend = range->m_rangeMin[1];
        out.range_most = range->m_rangeMax[0];
        out.range_most_friend = range->m_rangeMax[1];
        out.range_flags = static_cast<uint32_t>(range->m_flags);
    }
}

std::unique_ptr<const Description> DescriptionOf(const SpellRec& row) {
    auto made = std::make_unique<Description>();

    for (uint32_t place = 0; place < row.Effects().size(); place++) {
        if (row.Effect(place).kind) {
            made->effects.push_back(EffectOf(row, place));
        }
    }

    for (uint32_t place = 0; place < row.CostCount(); place++) {
        made->costs.push_back(CostOf(row.Cost(place)));
    }

    std::ranges::transform(row.VisualChoices(), std::back_inserter(made->visuals), VisualOf);
    const ext_spell_cost& cost = made->costs.front();
    ext_spell& out = made->spell;
    out = {
        .struct_size = sizeof(ext_spell),
        .id = row.m_ID,
        .name = row.m_name_lang,
        .subtext = row.m_nameSubtext_lang,
        .description = row.m_description_lang,
        .aura_description = row.m_auraDescription,
        .effects = made->effects.empty() ? nullptr : made->effects.data(),
        .effect_count = static_cast<uint32_t>(made->effects.size()),
        .school_mask = static_cast<uint32_t>(row.m_schoolMask),
        .category = row.m_category,
        .dispel_type = row.m_dispelType,
        .mechanic = row.m_mechanic,
        .defense_type = row.m_defenseType,
        .prevention_type = row.m_preventionType,
        .attributes = {
            static_cast<uint32_t>(row.m_attributes),
            static_cast<uint32_t>(row.m_attributesEx),
            static_cast<uint32_t>(row.m_attributesExB),
            static_cast<uint32_t>(row.m_attributesExC),
            static_cast<uint32_t>(row.m_attributesExD),
            static_cast<uint32_t>(row.m_attributesExE),
            static_cast<uint32_t>(row.m_attributesExF),
            static_cast<uint32_t>(row.m_attributesExG),
        },
        .class_set = row.m_spellClassSet,
        .difficulty = row.m_difficulty,
        .recovery_time = row.m_recoveryTime,
        .category_recovery_time = row.m_categoryRecoveryTime,
        .start_recovery_category = row.m_startRecoveryCategory,
        .start_recovery_time = row.m_startRecoveryTime,
        .speed = row.m_speed,
        .missile = row.m_spellMissileID,
        .power_type = cost.power_type,
        .power_cost = cost.cost,
        .power_cost_per_level = cost.cost_per_level,
        .power_cost_percent = cost.cost_percent,
        .power_per_second = cost.per_second,
        .power_per_second_per_level = cost.per_second_per_level,
        .rune_cost = row.m_runeCostID,
        .power_display = row.m_powerDisplayID,
        .base_level = row.m_baseLevel,
        .spell_level = row.m_spellLevel,
        .max_level = row.m_maxLevel,
        .max_target_level = row.m_maxTargetLevel,
        .interrupt_flags = static_cast<uint32_t>(row.m_interruptFlags),
        .aura_interrupt_flags = static_cast<uint32_t>(row.m_auraInterruptFlags),
        .channel_interrupt_flags = static_cast<uint32_t>(row.m_channelInterruptFlags),
        .proc_flags = static_cast<uint32_t>(row.m_procTypeMask),
        .proc_chance = row.m_procChance,
        .proc_charges = row.m_procCharges,
        .stacks = row.m_cumulativeAura,
        .caster_aura_state = row.m_casterAuraState,
        .caster_aura_state_exclude = row.m_excludeCasterAuraState,
        .caster_aura_spell = row.m_casterAuraSpell,
        .caster_aura_spell_exclude = row.m_excludeCasterAuraSpell,
        .facing_flags = static_cast<uint32_t>(row.m_facingCasterFlags),
        .spell_focus = row.m_requiresSpellFocus,
        .areas = row.m_requiredAreasID,
        .min_faction = row.m_minFactionID,
        .min_reputation = row.m_minReputation,
        .required_aura_vision = row.m_requiredAuraVision,
        .target_flags = static_cast<uint32_t>(row.m_targets),
        .target_creature_types = static_cast<uint32_t>(row.m_targetCreatureType),
        .target_aura_state = row.m_targetAuraState,
        .target_aura_state_exclude = row.m_excludeTargetAuraState,
        .target_aura_spell = row.m_targetAuraSpell,
        .target_aura_spell_exclude = row.m_excludeTargetAuraSpell,
        .max_targets = row.m_maxTargets,
        .equipped_item_class = row.m_equippedItemClass,
        .equipped_item_subclasses = row.m_equippedItemSubclass,
        .equipped_item_slots = row.m_equippedItemInvTypes,
        .icon = row.m_spellIconID,
        .icon_file = row.m_given ? FileOf(row.m_given->icon) : 0,
        .active_icon = row.m_activeIconID,
        .active_icon_file = row.m_given ? FileOf(row.m_given->activeIcon) : 0,
        .priority = row.m_spellPriority,
        .stance_bar_order = row.m_stanceBarOrder,
        .modal_next_spell = row.m_modalNextSpell,
        .description_variables = row.m_descriptionVariablesID,
        .costs = made->costs.data(),
        .cost_count = static_cast<uint32_t>(made->costs.size()),
        .visuals = made->visuals.empty() ? nullptr : made->visuals.data(),
        .visual_count = static_cast<uint32_t>(made->visuals.size()),
        .variables_text = row.m_given && *row.m_given->descriptionVariables ? row.m_given->descriptionVariables : nullptr,
    };
    PutRows(row, out);
    Copy(out.class_mask, row.m_spellClassMask);
    Copy(out.shapeshift_mask, row.m_shapeshiftMask);
    Copy(out.shapeshift_exclude, row.m_shapeshiftExclude);
    Copy(out.totem, row.m_totem);
    Copy(out.totem_category, row.m_requiredTotemCategoryID);
    Copy(out.reagent, row.m_reagent);
    Copy(out.reagent_count, row.m_reagentCount);
    Copy(out.visual, row.m_spellVisualID);
    return made;
}

} // namespace

const ext_spell* GivenSpells::Describe(const SpellRec& spell) {
    auto& description = s_descriptions[spell.m_ID];

    if (!description) {
        description = DescriptionOf(spell);
    }

    return &description->spell;
}
