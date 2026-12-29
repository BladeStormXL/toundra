#include "game/extensions/GivenSpells.h"
#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <memory>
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
#include "game/spells/SpellValues.h"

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

/// An element of an array whose elements are `step` bytes apart, as those of a longer struct are.
template <class Element>
Element ElementAt(const Element* first, size_t step, size_t place) {
    Element element;
    memcpy(&element, std::as_bytes(std::span(first, 1)).data() + place * step, sizeof(element));
    return element;
}

/// The effects of a spell, each at its place, all zero where it has none.
using Effects = std::array<ext_spell_effect, NUM_SPELL_EFFECTS>;

bool AreNumbers(std::initializer_list<float> values) {
    return std::ranges::all_of(values, [](float value) { return std::isfinite(value); });
}

/// Why the effects cannot be taken; empty when they are in `effects`.
std::string ReadEffects(const ext_spell& spell, Effects& effects) {
    if (spell.effect_count > NUM_SPELL_EFFECTS) {
        return "it has " + std::to_string(spell.effect_count) + " effects, this client takes " + std::to_string(NUM_SPELL_EFFECTS);
    }

    if (spell.effect_count && !spell.effects) {
        return "its effects are null";
    }

    std::bitset<NUM_SPELL_EFFECTS> found;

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

        if (effect.index >= NUM_SPELL_EFFECTS) {
            return name + " is above the last one this client takes, " + std::to_string(NUM_SPELL_EFFECTS - 1);
        }

        if (found[effect.index]) {
            return name + " is there twice";
        }

        found.set(effect.index);

        if (effect.class_mask[NUM_SPELL_CLASSES_MASK]) {
            return name + " has a fourth word in its class_mask, this client takes three";
        }

        if (!AreNumbers({ effect.points_per_level, effect.points_per_combo, effect.bonus_coefficient, effect.chain_amplitude, effect.amplitude })) {
            return name + " has a value that is no number";
        }

        if ((effect.has & EXT_SPELL_EFFECT_RADIUS) && !AreNumbers({ effect.radius, effect.radius_per_level, effect.radius_most })) {
            return name + " has a radius that is no number";
        }

        effects[effect.index] = effect;
    }

    return {};
}

/// Of a cost in percent, which becomes a whole number.
constexpr float MOST_PERCENT = 1000000.0f;

/// Why the spell cannot be taken; empty when it can, its effects then being in `effects`.
std::string WhyRefused(const ext_spell& spell, Effects& effects) {
    if (spell.id < 1 || spell.id > static_cast<int32_t>(EXT_SPELL_ID_MOST)) {
        return "its number is out of 1 to " + std::to_string(EXT_SPELL_ID_MOST);
    }

    if (s_takenIds.contains(spell.id)) {
        return "it was given already";
    }

    if (spell.power_type != POWER_TYPE_HEALTH && (spell.power_type < 0 || spell.power_type >= NUM_POWER_TYPES)) {
        return "its power_type is " + std::to_string(spell.power_type);
    }

    // Also for one that is no number.
    if (!(std::fabs(spell.power_cost_percent) <= MOST_PERCENT)) {
        return "its power_cost_percent is no percentage";
    }

    if (spell.class_mask[NUM_SPELL_CLASSES_MASK]) {
        return "it has a fourth word in its class_mask, this client takes three";
    }

    if (!std::isfinite(spell.speed)) {
        return "its speed is no number";
    }

    if ((spell.has & EXT_SPELL_RANGE) && !AreNumbers({ spell.range_least, spell.range_most, spell.range_least_friend, spell.range_most_friend })) {
        return "its range is no number";
    }

    if (std::string reason = ReadEffects(spell, effects); !reason.empty()) {
        return reason;
    }

    // The two lists of the spell book that the first effect names a place of.
    const ext_spell_effect& first = effects[0];

    if (first.effect == SPELL_EFFECT_LANGUAGE && (first.misc_value < 0 || first.misc_value > g_table<LanguagesRec>.MaxId())) {
        return "it teaches the language " + std::to_string(first.misc_value) + ", which there is not";
    }

    if (first.effect == SPELL_EFFECT_SKINNING && (first.misc_value < 0 || first.misc_value >= NUM_SKINNING_TYPES)) {
        return "it skins the kind " + std::to_string(first.misc_value) + ", which there is not";
    }

    return {};
}

SpellValues ValuesOf(const ext_spell& spell, const Effects& effects) {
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

    for (size_t i = 0; i < effects.size(); i++) {
        const ext_spell_effect& effect = effects[i];

        if (effect.has & EXT_SPELL_EFFECT_RADIUS) {
            values.radii[i] = { .m_ID = 0, .m_radius = effect.radius, .m_radiusPerLevel = effect.radius_per_level, .m_radiusMax = effect.radius_most };
        }
    }

    // As scripts write the number of a file.
    values.icon = spell.icon_file ? std::to_string(spell.icon_file) : "";
    values.activeIcon = spell.active_icon_file ? std::to_string(spell.active_icon_file) : "";
    return values;
}

/// Flags of the header into the words of the record, which may have fewer: the others are 0.
template <size_t COUNT, size_t GIVEN>
void Copy(int32_t (&to)[COUNT], const uint32_t (&from)[GIVEN]) {
    static_assert(COUNT <= GIVEN);
    std::ranges::transform(std::span(from).template first<COUNT>(), to, [](uint32_t word) { return static_cast<int32_t>(word); });
}

template <size_t COUNT>
void Copy(int32_t (&to)[COUNT], const int32_t (&from)[COUNT]) {
    std::ranges::copy(from, to);
}

void PutEffect(const ext_spell_effect& effect, size_t place, SpellRec& row) {
    row.m_effect[place] = effect.effect;
    row.m_effectAura[place] = effect.aura;
    row.m_effectBasePoints[place] = effect.base_points;
    row.m_effectDieSides[place] = effect.die_sides;
    row.m_effectRealPointsPerLevel[place] = effect.points_per_level;
    row.m_effectPointsPerCombo[place] = effect.points_per_combo;
    row.m_effectBonusCoefficient[place] = effect.bonus_coefficient;
    row.m_implicitTargetA[place] = static_cast<SPELL_IMPLICIT_TARGET>(effect.target_a);
    row.m_implicitTargetB[place] = static_cast<SPELL_IMPLICIT_TARGET>(effect.target_b);
    row.m_effectChainTargets[place] = effect.chain_targets;
    row.m_effectChainAmplitude[place] = effect.chain_amplitude;
    row.m_effectAuraPeriod[place] = effect.aura_period;
    row.m_effectAmplitude[place] = effect.amplitude;
    row.m_effectMechanic[place] = effect.mechanic;
    row.m_effectMiscValue[place] = effect.misc_value;
    row.m_effectMiscValueB[place] = effect.misc_value_b;
    row.m_effectItemType[place] = effect.item;
    row.m_effectTriggerSpell[place] = effect.trigger_spell;

    // One array for each effect, which holds the words of its mask.
    int32_t(*const masks[])[NUM_SPELL_CLASSES_MASK] = { &row.m_effectSpellClassMaskA, &row.m_effectSpellClassMaskB, &row.m_effectSpellClassMaskC };
    Copy(*masks[place], effect.class_mask);
}

SpellRec RowOf(const ext_spell& spell, const Effects& effects) {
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

    row.m_powerType = spell.power_type;
    row.m_manaCost = spell.power_cost;
    row.m_manaCostPerLevel = spell.power_cost_per_level;
    row.m_manaCostPct = static_cast<int32_t>(std::round(spell.power_cost_percent));
    row.m_manaPerSecond = spell.power_per_second;
    row.m_manaPerSecondPerLevel = spell.power_per_second_per_level;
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

    for (size_t i = 0; i < effects.size(); i++) {
        PutEffect(effects[i], i, row);
    }

    row.m_given = &s_values.emplace_back(ValuesOf(spell, effects));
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

static_assert(EXT_SPELL_ID_MOST < Formats::GIVEN_IDS, "each number a spell may have is found at once");

} // namespace

uint32_t GivenSpells::Take(const ext_spell* spells, uint32_t count) {
    const uint32_t step = spells->struct_size;

    if (step < sizeof(ext_spell)) {
        Refuse("the " + std::to_string(count) + " spells of a call are", "their struct_size is " + std::to_string(step) + ", at least " + std::to_string(sizeof(ext_spell)) + " is needed", count);
        return 0;
    }

    uint32_t taken = 0;

    for (uint32_t i = 0; i < count; i++) {
        const ext_spell spell = ElementAt(spells, step, i);
        Effects effects = {};
        const std::string reason = spell.struct_size == step ? WhyRefused(spell, effects) : "its struct_size is not that of the first of the array";

        if (!reason.empty()) {
            Refuse("spell " + std::to_string(spell.id) + " is", reason, 1);
            continue;
        }

        s_taken.push_back(RowOf(spell, effects));
        s_takenIds.insert(spell.id);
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
