#include "game/extensions/GivenSpells.h"
#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstring>
#include <deque>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>
#include "game/data/Tables.h"
#include "game/data/records/LanguagesRec.h"
#include "game/data/records/SpellRec.h"
#include "game/ecs/Ecs.h"
#include "game/entities/objects/Types.h"
#include "game/entities/units/UnitInteraction.h"
#include "game/extensions/Elements.h"
#include "game/spells/SpellValues.h"

using ExtensionTables::ElementAt;

namespace {

/// Texts that stay where they are until the program ends, one after another in large blocks.
class KeptTexts {
    public:
    const char* Keep(const char* text) {
        if (!text || !*text) {
            return "";
        }

        const size_t size = strlen(text) + 1;

        if (this->m_free.size() < size) {
            const size_t room = std::max(size, BLOCK);
            this->m_free = { this->m_blocks.emplace_back(std::make_unique<char[]>(room)).get(), room };
        }

        char* const kept = this->m_free.data();
        memcpy(kept, text, size);
        this->m_free = this->m_free.subspan(size);
        return kept;
    }

    private:
    static constexpr size_t BLOCK = 256 * 1024;

    std::vector<std::unique_ptr<char[]>> m_blocks;
    std::span<char> m_free;
};

/// What the rows of the table of the spells point to. A deque never moves what it holds.
KeptTexts s_texts;
std::deque<SpellValues> s_values;

/// Taken, and not in the table yet.
std::vector<SpellRec> s_taken;
std::unordered_set<int32_t> s_takenIds;

/// What a spell comes with: its effects, each at its place and all zero where it has none, its costs in their order, its visuals.
struct Parts {
    std::vector<ext_spell_effect> effects;
    std::vector<ext_spell_cost> costs;
    std::vector<ext_spell_visual> visuals;
};

bool AreNumbers(std::initializer_list<float> values) {
    return std::ranges::all_of(values, [](float value) { return std::isfinite(value); });
}

/// Why the effects cannot be taken; empty when they are in `effects`.
std::string ReadEffects(const ext_spell& spell, std::vector<ext_spell_effect>& effects) {
    if (spell.effect_count > MAX_SPELL_EFFECTS) {
        return "it has " + std::to_string(spell.effect_count) + " effects, this client takes " + std::to_string(MAX_SPELL_EFFECTS);
    }

    if (spell.effect_count && !spell.effects) {
        return "its effects are null";
    }

    std::bitset<MAX_SPELL_EFFECTS> found;

    for (uint32_t i = 0; i < spell.effect_count; i++) {
        const uint32_t step = spell.effects->struct_size;

        if (step < sizeof(ext_spell_effect)) {
            return "the struct_size of its effects is " + std::to_string(step) + ", at least " + std::to_string(sizeof(ext_spell_effect)) + " is needed";
        }

        const ext_spell_effect effect = ElementAt(spell.effects, step, i);

        if (effect.struct_size != step) {
            return "its effects do not have the same struct_size";
        }

        const std::string name = "effect " + std::to_string(effect.index);

        if (effect.index >= MAX_SPELL_EFFECTS) {
            return name + " is above the last one this client takes, " + std::to_string(MAX_SPELL_EFFECTS - 1);
        }

        if (found[effect.index]) {
            return name + " is there twice";
        }

        found.set(effect.index);

        if (!AreNumbers({ effect.points_per_level, effect.points_per_combo, effect.bonus_coefficient, effect.chain_amplitude, effect.amplitude })) {
            return name + " has a value that is no number";
        }

        if ((effect.has & EXT_SPELL_EFFECT_RADIUS) && !AreNumbers({ effect.radius, effect.radius_per_level, effect.radius_most })) {
            return name + " has a radius that is no number";
        }

        effects.resize(std::max<size_t>(effects.size(), effect.index + 1));
        effects[effect.index] = effect;
    }

    return {};
}

/// Of a cost in percent.
constexpr float MOST_PERCENT = 1000000.0f;

/// The kinds of power are told apart up to this one, also those the client has no bar for.
constexpr int32_t MOST_POWER_TYPE = 127;

/// Why a cost cannot be taken; empty when it can.
std::string WhyRefused(const ext_spell_cost& cost) {
    if (cost.power_type != POWER_TYPE_HEALTH && (cost.power_type < 0 || cost.power_type > MOST_POWER_TYPE)) {
        return "its power_type is " + std::to_string(cost.power_type);
    }

    // Also for one that is no number.
    if (!(std::fabs(cost.cost_percent) <= MOST_PERCENT)) {
        return "its power_cost_percent is no percentage";
    }

    return {};
}

/// Why the costs cannot be taken; empty when they are in `costs`, the one in the struct of the spell when it names no others.
std::string ReadCosts(const ext_spell& spell, std::vector<ext_spell_cost>& costs) {
    if (!spell.cost_count) {
        costs = { {
            .struct_size = sizeof(ext_spell_cost),
            .power_type = spell.power_type,
            .cost = spell.power_cost,
            .cost_per_level = spell.power_cost_per_level,
            .cost_percent = spell.power_cost_percent,
            .per_second = spell.power_per_second,
            .per_second_per_level = spell.power_per_second_per_level,
            .required_aura = 0,
            .text = nullptr,
        } };
        return WhyRefused(costs.front());
    }

    if (spell.cost_count > EXT_SPELL_COSTS_MOST) {
        return "it has " + std::to_string(spell.cost_count) + " costs, this client takes " + std::to_string(EXT_SPELL_COSTS_MOST);
    }

    if (!spell.costs) {
        return "its costs are null";
    }

    const uint32_t step = spell.costs->struct_size;

    if (step < sizeof(ext_spell_cost)) {
        return "the struct_size of its costs is " + std::to_string(step) + ", at least " + std::to_string(sizeof(ext_spell_cost)) + " is needed";
    }

    for (uint32_t i = 0; i < spell.cost_count; i++) {
        costs.push_back(ElementAt(spell.costs, step, i));

        if (costs.back().struct_size != step) {
            return "its costs do not have the same struct_size";
        }

        if (const std::string reason = WhyRefused(costs.back()); !reason.empty()) {
            return "of cost " + std::to_string(i) + ", " + reason;
        }
    }

    return {};
}

/// Why the visuals cannot be taken; empty when they are in `visuals`.
std::string ReadVisuals(const ext_spell& spell, std::vector<ext_spell_visual>& visuals) {
    if (!spell.visual_count) {
        return {};
    }

    if (spell.visual_count > EXT_SPELL_VISUALS_MOST) {
        return "it has " + std::to_string(spell.visual_count) + " visuals, this client takes " + std::to_string(EXT_SPELL_VISUALS_MOST);
    }

    if (!spell.visuals) {
        return "its visuals are null";
    }

    const uint32_t step = spell.visuals->struct_size;

    if (step < sizeof(ext_spell_visual)) {
        return "the struct_size of its visuals is " + std::to_string(step) + ", at least " + std::to_string(sizeof(ext_spell_visual)) + " is needed";
    }

    for (uint32_t i = 0; i < spell.visual_count; i++) {
        visuals.push_back(ElementAt(spell.visuals, step, i));

        if (visuals.back().struct_size != step) {
            return "its visuals do not have the same struct_size";
        }

        // Also for one that is no number.
        if (!(visuals.back().probability >= 0.0f) || !std::isfinite(visuals.back().probability)) {
            return "the probability of visual " + std::to_string(i) + " is none";
        }
    }

    return {};
}

/// Why the spell cannot be taken; empty when it can, what it comes with then being in `parts`.
std::string WhyRefused(const ext_spell& spell, Parts& parts) {
    if (spell.id < 1 || spell.id > static_cast<int32_t>(EXT_SPELL_ID_MOST)) {
        return "its number is out of 1 to " + std::to_string(EXT_SPELL_ID_MOST);
    }

    if (s_takenIds.contains(spell.id)) {
        return "it was given already";
    }

    if (std::string reason = ReadCosts(spell, parts.costs); !reason.empty()) {
        return reason;
    }

    if (!std::isfinite(spell.speed)) {
        return "its speed is no number";
    }

    if ((spell.has & EXT_SPELL_RANGE) && !AreNumbers({ spell.range_least, spell.range_most, spell.range_least_friend, spell.range_most_friend })) {
        return "its range is no number";
    }

    if (std::string reason = ReadEffects(spell, parts.effects); !reason.empty()) {
        return reason;
    }

    if (std::string reason = ReadVisuals(spell, parts.visuals); !reason.empty()) {
        return reason;
    }

    if (spell.variables_text && strnlen(spell.variables_text, EXT_SPELL_VARIABLES_MOST + 1) > EXT_SPELL_VARIABLES_MOST) {
        return "its variables_text is longer than " + std::to_string(EXT_SPELL_VARIABLES_MOST) + " bytes";
    }

    if (parts.effects.empty()) {
        return {};
    }

    // The two lists of the spell book that the first effect names a place of.
    const ext_spell_effect& first = parts.effects.front();

    if (first.effect == SPELL_EFFECT_LANGUAGE && (first.misc_value < 0 || first.misc_value > g_table<LanguagesRec>.MaxId())) {
        return "it teaches the language " + std::to_string(first.misc_value) + ", which there is not";
    }

    if (first.effect == SPELL_EFFECT_SKINNING && (first.misc_value < 0 || first.misc_value >= NUM_SKINNING_TYPES)) {
        return "it skins the kind " + std::to_string(first.misc_value) + ", which there is not";
    }

    return {};
}

/// Flags of the header into the words of the record.
template <size_t COUNT>
void Copy(int32_t (&to)[COUNT], const uint32_t (&from)[COUNT]) {
    std::ranges::transform(from, to, [](uint32_t word) { return static_cast<int32_t>(word); });
}

template <size_t COUNT>
void Copy(int32_t (&to)[COUNT], const int32_t (&from)[COUNT]) {
    std::ranges::copy(from, to);
}

SpellEffect EffectOf(const ext_spell_effect& given) {
    SpellEffect effect = {
        .kind = given.effect,
        .dieSides = given.die_sides,
        .pointsPerLevel = given.points_per_level,
        .basePoints = given.base_points,
        .mechanic = given.mechanic,
        .targetA = static_cast<SPELL_IMPLICIT_TARGET>(given.target_a),
        .targetB = static_cast<SPELL_IMPLICIT_TARGET>(given.target_b),
        .radiusIndex = 0,
        .aura = given.aura,
        .auraPeriod = given.aura_period,
        .amplitude = given.amplitude,
        .chainTargets = given.chain_targets,
        .item = given.item,
        .misc = given.misc_value,
        .miscB = given.misc_value_b,
        .triggerSpell = given.trigger_spell,
        .pointsPerCombo = given.points_per_combo,
        .classMask = {},
        .chainAmplitude = given.chain_amplitude,
        .bonusCoefficient = given.bonus_coefficient,
    };
    Copy(effect.classMask, given.class_mask);
    return effect;
}

std::optional<SpellRadiusRec> RadiusOf(const ext_spell_effect& given) {
    if (!(given.has & EXT_SPELL_EFFECT_RADIUS)) {
        return std::nullopt;
    }

    return SpellRadiusRec{ .m_ID = 0, .m_radius = given.radius, .m_radiusPerLevel = given.radius_per_level, .m_radiusMax = given.radius_most };
}

SpellCost CostOf(const ext_spell_cost& given) {
    return {
        .powerType = given.power_type,
        .cost = given.cost,
        .costPerLevel = given.cost_per_level,
        .costPercent = given.cost_percent,
        .perSecond = given.per_second,
        .perSecondPerLevel = given.per_second_per_level,
        .requiredAura = given.required_aura,
        .text = s_texts.Keep(given.text),
    };
}

SpellVisualChoice ChoiceOf(const ext_spell_visual& given) {
    return {
        .visual = given.visual,
        .priority = given.priority,
        .weight = given.probability,
        .conditions = { given.caster_player_condition, given.caster_unit_condition, given.viewer_player_condition, given.viewer_unit_condition },
    };
}

SpellValues ValuesOf(const ext_spell& spell, const Parts& parts) {
    SpellValues values;

    if (spell.has & EXT_SPELL_CAST_TIME) {
        values.castTime = { .m_ID = 0, .m_base = spell.cast_time, .m_perLevel = spell.cast_time_per_level, .m_minimum = spell.cast_time_least };
    }

    if (spell.has & EXT_SPELL_DURATION) {
        values.duration = { .m_ID = 0, .m_duration = spell.duration, .m_durationPerLevel = spell.duration_per_level, .m_maxDuration = spell.duration_most };
    }

    if (spell.has & EXT_SPELL_RANGE) {
        values.range = {
            .m_ID = 0,
            .m_rangeMin = { spell.range_least, spell.range_least_friend },
            .m_rangeMax = { spell.range_most, spell.range_most_friend },
            .m_flags = static_cast<int32_t>(spell.range_flags),
            .m_displayName_lang = "",
            .m_displayNameShort_lang = "",
        };
    }

    values.effects.reserve(parts.effects.size());
    values.radii.reserve(parts.effects.size());
    values.costs.reserve(parts.costs.size());
    values.visuals.reserve(parts.visuals.size());
    std::ranges::transform(parts.effects, std::back_inserter(values.effects), EffectOf);
    std::ranges::transform(parts.effects, std::back_inserter(values.radii), RadiusOf);
    std::ranges::transform(parts.costs, std::back_inserter(values.costs), CostOf);
    std::ranges::transform(parts.visuals, std::back_inserter(values.visuals), ChoiceOf);
    std::ranges::stable_sort(values.visuals, std::greater(), &SpellVisualChoice::priority);

    values.descriptionVariables = s_texts.Keep(spell.variables_text);

    // As scripts write the number of a file.
    values.icon = spell.icon_file ? std::to_string(spell.icon_file) : "";
    values.activeIcon = spell.active_icon_file ? std::to_string(spell.active_icon_file) : "";
    return values;
}

SpellRec RowOf(const ext_spell& spell, const Parts& parts) {
    SpellRec row = {};
    row.m_ID = spell.id;
    row.m_name_lang = s_texts.Keep(spell.name);
    row.m_nameSubtext_lang = s_texts.Keep(spell.subtext);
    row.m_description_lang = s_texts.Keep(spell.description);
    row.m_auraDescription = s_texts.Keep(spell.aura_description);

    row.m_schoolMask = static_cast<int32_t>(spell.school_mask);
    row.m_category = spell.category;
    row.m_dispelType = spell.dispel_type;
    row.m_mechanic = spell.mechanic;
    row.m_defenseType = static_cast<SPELL_DAMAGE_CLASS>(spell.defense_type);
    row.m_preventionType = spell.prevention_type;
    row.m_attributes = static_cast<SPELL_ATTR0>(spell.attributes[0]);
    row.m_attributesEx = static_cast<SPELL_ATTR1>(spell.attributes[1]);
    row.m_attributesExB = static_cast<SPELL_ATTR2>(spell.attributes[2]);
    row.m_attributesExC = static_cast<SPELL_ATTR3>(spell.attributes[3]);
    row.m_attributesExD = static_cast<SPELL_ATTR4>(spell.attributes[4]);
    row.m_attributesExE = static_cast<SPELL_ATTR5>(spell.attributes[5]);
    row.m_attributesExF = static_cast<SPELL_ATTR6>(spell.attributes[6]);
    row.m_attributesExG = static_cast<SPELL_ATTR7>(spell.attributes[7]);
    row.m_spellClassSet = spell.class_set;
    Copy(row.m_spellClassMask, spell.class_mask);
    row.m_difficulty = spell.difficulty;

    row.m_recoveryTime = spell.recovery_time;
    row.m_categoryRecoveryTime = spell.category_recovery_time;
    row.m_startRecoveryCategory = spell.start_recovery_category;
    row.m_startRecoveryTime = spell.start_recovery_time;
    row.m_speed = spell.speed;
    row.m_spellMissileID = spell.missile;

    row.m_runeCostID = spell.rune_cost;
    row.m_powerDisplayID = spell.power_display;

    row.m_baseLevel = spell.base_level;
    row.m_spellLevel = spell.spell_level;
    row.m_maxLevel = spell.max_level;
    row.m_maxTargetLevel = spell.max_target_level;

    row.m_interruptFlags = static_cast<int32_t>(spell.interrupt_flags);
    row.m_auraInterruptFlags = static_cast<int32_t>(spell.aura_interrupt_flags);
    row.m_channelInterruptFlags = static_cast<int32_t>(spell.channel_interrupt_flags);
    row.m_procTypeMask = static_cast<int32_t>(spell.proc_flags);
    row.m_procChance = spell.proc_chance;
    row.m_procCharges = spell.proc_charges;
    row.m_cumulativeAura = spell.stacks;

    Copy(row.m_shapeshiftMask, spell.shapeshift_mask);
    Copy(row.m_shapeshiftExclude, spell.shapeshift_exclude);
    row.m_casterAuraState = spell.caster_aura_state;
    row.m_excludeCasterAuraState = spell.caster_aura_state_exclude;
    row.m_casterAuraSpell = spell.caster_aura_spell;
    row.m_excludeCasterAuraSpell = spell.caster_aura_spell_exclude;
    row.m_facingCasterFlags = static_cast<int32_t>(spell.facing_flags);
    row.m_requiresSpellFocus = spell.spell_focus;
    row.m_requiredAreasID = spell.areas;
    row.m_minFactionID = spell.min_faction;
    row.m_minReputation = spell.min_reputation;
    row.m_requiredAuraVision = spell.required_aura_vision;

    row.m_targets = static_cast<int32_t>(spell.target_flags);
    row.m_targetCreatureType = static_cast<int32_t>(spell.target_creature_types);
    row.m_targetAuraState = spell.target_aura_state;
    row.m_excludeTargetAuraState = spell.target_aura_state_exclude;
    row.m_targetAuraSpell = spell.target_aura_spell;
    row.m_excludeTargetAuraSpell = spell.target_aura_spell_exclude;
    row.m_maxTargets = spell.max_targets;

    Copy(row.m_totem, spell.totem);
    Copy(row.m_requiredTotemCategoryID, spell.totem_category);
    Copy(row.m_reagent, spell.reagent);
    Copy(row.m_reagentCount, spell.reagent_count);
    row.m_equippedItemClass = spell.equipped_item_class;
    row.m_equippedItemSubclass = spell.equipped_item_subclasses;
    row.m_equippedItemInvTypes = spell.equipped_item_slots;

    Copy(row.m_spellVisualID, spell.visual);
    row.m_spellIconID = spell.icon;
    row.m_activeIconID = spell.active_icon;
    row.m_spellPriority = spell.priority;
    row.m_stanceBarOrder = spell.stance_bar_order;
    row.m_modalNextSpell = spell.modal_next_spell;
    row.m_descriptionVariablesID = spell.description_variables;

    row.m_given = &s_values.emplace_back(ValuesOf(spell, parts));
    const SpellCost& cost = row.m_given->costs.front();
    row.m_powerType = cost.powerType;
    row.m_manaCost = cost.cost;
    row.m_manaCostPerLevel = cost.costPerLevel;
    // Only for who reads the column of the table: the cost is worked out with the exact one.
    row.m_manaCostPct = static_cast<int32_t>(std::round(cost.costPercent));
    row.m_manaPerSecond = cost.perSecond;
    row.m_manaPerSecondPerLevel = cost.perSecondPerLevel;
    return row;
}

/// The refusals that have a line each; the spells after them are counted.
constexpr uint32_t MOST_LINES = 50;
uint32_t s_lines;
uint32_t s_unnamed;

void Refuse(const std::string& what, const std::string& reason, uint32_t spells) {
    if (s_lines == MOST_LINES) {
        s_unnamed += spells;
        return;
    }

    s_lines++;
    Ecs::ExtensionHostLog(EXT_LOG_ERROR, ("rows: " + what + " refused: " + reason).c_str());
}

/// The first struct of a spell ended with description_variables. What was added since counts as 0 in it.
constexpr size_t FIRST_SIZE = offsetof(ext_spell, costs);

/// Why the spells of a call cannot be read at all; empty when they can.
std::string WhyUnread(const ext_spell& first) {
    if (first.struct_size >= FIRST_SIZE) {
        return {};
    }

    return "struct_size is " + std::to_string(first.struct_size) + ", at least " + std::to_string(FIRST_SIZE) + " is needed";
}

/// Why a spell that was copied is not taken; empty when it is in `row`.
std::string Read(const ext_spell& spell, SpellRec& row) {
    Parts parts;
    std::string reason = WhyRefused(spell, parts);

    if (reason.empty()) {
        row = RowOf(spell, parts);
    }

    return reason;
}

/// Puts a spell that was copied in the list. Why not; empty when it was.
std::string PutInList(const ext_spell& spell) {
    SpellRec row = {};
    std::string reason = Read(spell, row);

    if (reason.empty()) {
        s_taken.push_back(row);
        s_takenIds.insert(spell.id);
    }

    return reason;
}

static_assert(EXT_SPELL_ID_MOST < Formats::GIVEN_IDS, "each number a spell may have is found at once");

} // namespace

std::string GivenSpells::Read(const ext_spell& spell, SpellRec& row) {
    std::string reason = WhyUnread(spell);
    return reason.empty() ? ::Read(ElementAt(&spell, spell.struct_size, 0), row) : "its " + reason;
}

std::string GivenSpells::TakeOne(const ext_spell& spell) {
    std::string reason = WhyUnread(spell);
    return reason.empty() ? PutInList(ElementAt(&spell, spell.struct_size, 0)) : "its " + reason;
}

uint32_t GivenSpells::Take(const ext_spell* spells, uint32_t count) {
    if (const std::string reason = WhyUnread(*spells); !reason.empty()) {
        Refuse("the " + std::to_string(count) + " spells of a call are", "their " + reason, count);
        return 0;
    }

    const uint32_t step = spells->struct_size;
    uint32_t taken = 0;

    for (uint32_t i = 0; i < count; i++) {
        const ext_spell spell = ElementAt(spells, step, i);
        const std::string reason = spell.struct_size == step ? PutInList(spell) : "its struct_size is not that of the first of the array";

        if (!reason.empty()) {
            Refuse("spell " + std::to_string(spell.id) + " is", reason, 1);
            continue;
        }

        taken++;
    }

    return taken;
}

void GivenSpells::Place() {
    if (s_unnamed) {
        Ecs::ExtensionHostLog(EXT_LOG_ERROR, ("rows: " + std::to_string(s_unnamed) + " more spells are refused").c_str());
    }

    s_lines = 0;
    s_unnamed = 0;

    if (s_taken.empty()) {
        return;
    }

    Ecs::ExtensionHostLog(EXT_LOG_INFO, ("rows: " + std::to_string(s_taken.size()) + " spells are given by the extension").c_str());
    g_table<SpellRec>.TakeGiven(std::exchange(s_taken, {}));
    s_takenIds.clear();
}
