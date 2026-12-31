#pragma once

#include <cstdint>
#include <span>
#include "engine/formats/tables/StockRows.h"
#include <windows.h>
#include "game/spells/SpellEnums.h"

// Array lengths of SpellRec::m_spellVisualID and m_requiredTotemCategoryID.
constexpr int32_t NUM_SPELL_VISUALS = 2;
constexpr int32_t NUM_SPELL_REQUIRED_TOTEM_CATEGORIES = 2;

class SpellCastTimesRec;
class SpellDurationRec;
class SpellRadiusRec;
class SpellRangeRec;
struct SpellValues;

/// One of the things a spell does.
struct SpellEffect {
    int32_t kind; // SPELL_EFFECT_; 0: nothing
    int32_t dieSides;
    float pointsPerLevel;
    int32_t basePoints;
    int32_t mechanic;
    SPELL_IMPLICIT_TARGET targetA;
    SPELL_IMPLICIT_TARGET targetB;
    int32_t radiusIndex; // SpellRadius; 0 in a given spell, whose radius is a value: ask RadiusRow
    int32_t aura; // SPELL_AURA_, of an effect that puts one on
    int32_t auraPeriod;
    float amplitude;
    int32_t chainTargets;
    int32_t item;
    int32_t misc;
    int32_t miscB;
    int32_t triggerSpell;
    float pointsPerCombo;
    int32_t classMask [NUM_SPELL_CLASSES_MASK]; // the spells of the class it changes, against SpellRec::m_spellClassMask
    float chainAmplitude;
    float bonusCoefficient;
};

/// One of the things a caster pays for a spell. A spell of the 3.3.5 file has one.
struct SpellCost {
    int32_t powerType = 0;
    int32_t cost = 0;
    int32_t costPerLevel = 0;
    float costPercent = 0.0f; // of the base power: OfBase
    int32_t perSecond = 0;
    int32_t perSecondPerLevel = 0;
    int32_t requiredAura = 0; // the spell whose aura the caster needs for this cost to count; 0: it always does
    const char* text = "";    // the name of the text of the interface for a power the client has no name for

    /// How much costPercent is of a base power, without the part after the point.
    int32_t OfBase(int32_t base) const;
};

/// One of the visuals a spell chooses from. A spell of the 3.3.5 file has none.
struct SpellVisualChoice {
    static constexpr uint32_t CONDITIONS = 4;

    int32_t visual = 0;                  // a SpellVisualRow
    int32_t priority = 0;
    float weight = 0.0f;                 // beside the others of the same priority
    uint32_t conditions[CONDITIONS] = {}; // by the kinds the extension that answers for them knows, from the first; 0: none
};

class SpellRec {
    public:
    // Separate 3.3.5 DBC words: all data-observed bits, plus native client-only bits.
    // Added reference names follow the user-supplied later-version EnumeratedString labels;
    // they do not establish identical 3.3.5 semantics. Channel DELAY is a guessed TC 3.3.5 name.
    // Existing client-verified names/values and raw signed32 fields remain unchanged.
    // m_procTypeMask; the only bit the client tests.
    enum ProcTypeFlags : int32_t {
        PROC_HEARTBEAT = 0x00000001,
    };

    // Period the tooltip and math parsers show for PROC_HEARTBEAT spells.
    static const int32_t HEARTBEAT_PROC_PERIOD_MS = 5000;

    enum InterruptFlags : int32_t {
        INTERRUPT_ON_MOVEMENT = 0x00000001,
        INTERRUPT_DMG_PUSHBACK_PLAYER = 0x00000002, // Unused by client; later-version label.
        INTERRUPT_STUN = 0x00000004, // Unused by client; later-version label.
        INTERRUPT_ON_COMBAT = 0x00000008,
        INTERRUPT_DMG_CANCELS_PLAYER = 0x00000010, // Unused by client; later-version label.
        INTERRUPT_MELEE_COMBAT = 0x00000020, // Unused by client; later-version label.
    };

    enum AuraInterruptFlags : int32_t {
        AURA_HOSTILE_ACTION_RECEIVED_CANCELS = 0x00000001, // Unused by client; later-version label.
        AURA_DAMAGE_CANCELS = 0x00000002, // Unused by client; later-version label.
        AURA_ACTION_CANCELS = 0x00000004, // Unused by client; later-version label.
        AURA_MOVING_CANCELS = 0x00000008, // Client uses this bit only through AURA_MOVEMENT_GATE_MASK; later-version label.
        AURA_TURNING_CANCELS = 0x00000010, // Client uses this bit only through AURA_MOVEMENT_GATE_MASK; later-version label.
        AURA_ANIM_CANCELS = 0x00000020, // Unused by client; later-version label.
        AURA_REQUIRE_MOUNTED = 0x00000040,
        AURA_REQUIRE_NOT_SWIMMING = 0x00000080,
        AURA_REQUIRE_SWIMMING = 0x00000100,
        AURA_REQUIRE_UNSHEATHED = 0x00000200,
        AURA_INTERACTING_CANCELS = 0x00000400, // Unused by client; later-version label.
        AURA_LOOTING_CANCELS = 0x00000800, // Unused by client; later-version label.
        AURA_ATTACKING_CANCELS = 0x00001000, // Unused by client; later-version label.
        AURA_ITEM_USE_CANCELS = 0x00002000, // Unused by client; later-version label.
        AURA_DAMAGE_CHANNEL_DURATION = 0x00004000, // Unused by client; later-version label.
        AURA_SHAPESHIFTING_CANCELS = 0x00008000, // Unused by client; later-version label.
        AURA_ACTION_CANCELS_LATE = 0x00010000, // Unused by client; later-version label.
        AURA_MOUNT_CANCELS = 0x00020000, // Unused by client; later-version label.
        AURA_STANDING_CANCELS = 0x00040000, // Unused by client; later-version label.
        AURA_LEAVE_WORLD_CANCELS = 0x00080000, // Unused by client; later-version label.
        AURA_STEALTH_OR_INVIS_CANCELS = 0x00100000, // Unused by client; later-version label.
        AURA_INVULNERABILITY_BUFF_CANCELS = 0x00200000, // Unused by client; later-version label.
        AURA_ENTER_WORLD_CANCELS = 0x00400000, // Unused by client; later-version label.
        AURA_PVP_ACTIVE_CANCELS = 0x00800000, // Unused by client; later-version label.
        AURA_NON_PERIODIC_DAMAGE_CANCELS = 0x01000000, // Unused by client; later-version label.
        AURA_LANDING_CANCELS = 0x02000000, // Unused by client; later-version label.
        AURA_RELEASE_CANCELS = 0x04000000, // Unused by client; later-version label.
        AURA_ENTERING_COMBAT_CANCELS = 0x10000000, // Unused by client; later-version label.
        AURA_LOGIN_CANCELS = 0x20000000, // Unused by client; later-version label.
        AURA_SUMMON_CANCELS = 0x40000000, // Unused by client; later-version label.
        AURA_LEAVING_COMBAT_CANCELS = -2147483648, // 0x80000000; unused by client; later-version label.
        AURA_MOVEMENT_GATE_MASK = 0x00000018,
    };

    enum ChannelInterruptFlags : int32_t {
        CHANNEL_HOSTILE_ACTION_RECEIVED_CANCELS = 0x00000001, // Unused by client; later-version label.
        CHANNEL_DAMAGE_CANCELS = 0x00000002, // Unused by client; later-version label.
        CHANNEL_ACTION_CANCELS = 0x00000004, // Unused by client; later-version label.
        CHANNEL_INTERRUPT_ON_MOVEMENT = 0x00000008,
        CHANNEL_INTERRUPT_ON_TURN = 0x00000010,
        CHANNEL_ANIM_CANCELS = 0x00000020, // Unused by client; later-version label.
        CHANNEL_REQUIRE_MOUNTED = 0x00000040,
        CHANNEL_REQUIRE_NOT_SWIMMING = 0x00000080,
        CHANNEL_REQUIRE_SWIMMING = 0x00000100,
        CHANNEL_REQUIRE_UNSHEATHED = 0x00000200,
        CHANNEL_INTERACTING_CANCELS = 0x00000400, // Unused by client; later-version label.
        CHANNEL_LOOTING_CANCELS = 0x00000800, // Unused by client; later-version label.
        CHANNEL_INTERRUPT_ON_COMBAT = 0x00001000,
        CHANNEL_ITEM_USE_CANCELS = 0x00002000, // Unused by client; later-version label.
        CHANNEL_DELAY = 0x00004000, // Unused by client; guessed TC 3.3.5 name.
        CHANNEL_SHAPESHIFTING_CANCELS = 0x00008000, // Unused by client; later-version label.
        CHANNEL_ACTION_CANCELS_LATE = 0x00010000, // Unused by client; later-version label.
        CHANNEL_MOUNT_CANCELS = 0x00020000, // Unused by client; later-version label.
        CHANNEL_STANDING_CANCELS = 0x00040000, // Unused by client; later-version label.
        CHANNEL_LEAVE_WORLD_CANCELS = 0x00080000, // Unused by client; later-version label.
        CHANNEL_STEALTH_OR_INVIS_CANCELS = 0x00100000, // Unused by client; later-version label.
        CHANNEL_INVULNERABILITY_BUFF_CANCELS = 0x00200000, // Unused by client; later-version label.
        CHANNEL_ENTER_WORLD_CANCELS = 0x00400000, // Unused by client; later-version label.
        CHANNEL_NON_PERIODIC_DAMAGE_CANCELS = 0x01000000, // Unused by client; later-version label.
        CHANNEL_ENTERING_COMBAT_CANCELS = 0x10000000, // Unused by client; later-version label.
        CHANNEL_LOGIN_CANCELS = 0x20000000, // Unused by client; later-version label.
        CHANNEL_LEAVING_COMBAT_CANCELS = -2147483648, // 0x80000000; unused by client; later-version label.
        CHANNEL_MOVEMENT_OR_TURN_MASK = 0x00000018,
    };

    int32_t m_ID;
    int32_t m_category;
    int32_t m_dispelType;
    int32_t m_mechanic;
    SPELL_ATTR0 m_attributes;
    SPELL_ATTR1 m_attributesEx;
    SPELL_ATTR2 m_attributesExB;
    SPELL_ATTR3 m_attributesExC;
    SPELL_ATTR4 m_attributesExD;
    SPELL_ATTR5 m_attributesExE;
    SPELL_ATTR6 m_attributesExF;
    SPELL_ATTR7 m_attributesExG;
    int32_t m_shapeshiftMask [NUM_SPELL_SHAPESHIFT_MASK_WORDS];
    int32_t m_shapeshiftExclude [NUM_SPELL_SHAPESHIFT_MASK_WORDS];
    int32_t m_targets; // SPELL_TARGET_TYPE
    int32_t m_targetCreatureType;
    int32_t m_requiresSpellFocus;
    int32_t m_facingCasterFlags;
    int32_t m_casterAuraState;
    int32_t m_targetAuraState;
    int32_t m_excludeCasterAuraState;
    int32_t m_excludeTargetAuraState;
    int32_t m_casterAuraSpell;
    int32_t m_targetAuraSpell;
    int32_t m_excludeCasterAuraSpell;
    int32_t m_excludeTargetAuraSpell;
    int32_t m_castingTimeIndex;
    int32_t m_recoveryTime;
    int32_t m_categoryRecoveryTime;
    int32_t m_interruptFlags;
    int32_t m_auraInterruptFlags;
    int32_t m_channelInterruptFlags;
    int32_t m_procTypeMask; // ProcTypeFlags
    int32_t m_procChance;
    int32_t m_procCharges;
    int32_t m_maxLevel;
    int32_t m_baseLevel;
    int32_t m_spellLevel;
    int32_t m_durationIndex;
    int32_t m_powerType;
    int32_t m_manaCost;
    int32_t m_manaCostPerLevel;
    int32_t m_manaPerSecond;
    int32_t m_manaPerSecondPerLevel;
    int32_t m_rangeIndex;
    float m_speed;
    int32_t m_modalNextSpell;
    int32_t m_cumulativeAura;
    int32_t m_totem [2];
    int32_t m_reagent [NUM_SPELL_REAGENTS];
    int32_t m_reagentCount [NUM_SPELL_REAGENTS];
    int32_t m_equippedItemClass;
    int32_t m_equippedItemSubclass;
    int32_t m_equippedItemInvTypes;
    /// Those of a spell of the 3.3.5 file, which has three, some of them empty. Ask Effects() and Effect(): a given spell has others.
    SpellEffect m_fileEffects [NUM_SPELL_EFFECTS];
    int32_t m_spellVisualID [NUM_SPELL_VISUALS];
    int32_t m_spellIconID;
    int32_t m_activeIconID;
    int32_t m_spellPriority;
    const char* m_name_lang;
    const char* m_nameSubtext_lang;
    const char* m_description_lang;
    const char* m_auraDescription;
    int32_t m_manaCostPct;
    int32_t m_startRecoveryCategory; // SPELL_RECOVERY_CATEGORY / SpellCategory.dbc ID.
    int32_t m_startRecoveryTime;
    int32_t m_maxTargetLevel;
    int32_t m_spellClassSet;
    int32_t m_spellClassMask [NUM_SPELL_CLASSES_MASK];
    int32_t m_maxTargets;
    SPELL_DAMAGE_CLASS m_defenseType;
    int32_t m_preventionType; // SPELL_PREVENTION_TYPE
    int32_t m_stanceBarOrder;
    int32_t m_minFactionID;
    int32_t m_minReputation;
    int32_t m_requiredAuraVision;
    int32_t m_requiredTotemCategoryID [NUM_SPELL_REQUIRED_TOTEM_CATEGORIES];
    int32_t m_requiredAreasID;
    int32_t m_schoolMask;
    int32_t m_runeCostID;
    int32_t m_spellMissileID;
    int32_t m_powerDisplayID;
    int32_t m_descriptionVariablesID;
    int32_t m_difficulty;
    /// What a spell an extension gave says by value; null for a spell of the 3.3.5 file. The functions below look at it, and nobody else.
    const SpellValues* m_given = nullptr;

    /// Its effects by their places, MAX_SPELL_EFFECTS at most. An empty one, of kind 0, does nothing: the places of a spell may have holes.
    std::span<const SpellEffect> Effects() const;
    /// The effect at a place; one that does nothing when the spell has none there. The first says what the spell mainly is.
    const SpellEffect& Effect(uint32_t place) const;

    /// The rows of the small tables this spell names, or the values it was given with. Null: it has none.
    const SpellCastTimesRec* CastTimeRow() const;
    const SpellDurationRec* DurationRow() const;
    const SpellRangeRec* RangeRow() const;
    /// Null too for a place where it has no effect.
    const SpellRadiusRec* RadiusRow(uint32_t effect) const;

    /// What it costs, in the order the costs are looked at; one at least. Which of them count depends on the caster: Spell_C_GetCost.
    uint32_t CostCount() const;
    SpellCost Cost(uint32_t place) const;

    /// The visuals it chooses from, the highest priority first; none: the ones of m_spellVisualID alone. ChosenVisuals.h chooses.
    std::span<const SpellVisualChoice> VisualChoices() const;

    /// The text that defines the $<name> of its other texts; null: it has none.
    const char* DescriptionVariables() const;

    /// The path of its icon, or the number of its file in digits; null: it has none. `isActive`: the one it shows while it is on, when
    /// it has another for that.
    const char* Icon(bool isActive = false) const;
    bool HasActiveIcon() const;

    static bool HasAura(const SpellRec* spell, int32_t aura);
    static int32_t IsHelpfulOrHarmful(const SpellRec* srec);
    static bool WillSummonCritter(const SpellRec* spell);
    static bool IsAffectedBy(const SpellRec* spell, const SpellRec* modifier, int32_t effect);
    static bool UsableInShapeshift(const SpellRec* spell, int32_t form);
    static bool NotUsableInShapeshiftForm(const SpellRec* spell, int32_t form);
    static int32_t GetCastTime(const SpellRec* spell, BOOL isPet, BOOL isUnit, BOOL allowNegative);
    static bool IsMeleeRange(const SpellRec* spell);
    static bool IsMinimumRange(const SpellRec* spell);
    static void GetMinRange(const SpellRec* spell, float* range);
    static bool HasModifier(const SpellRec* spell, SPELL_MOD_OP modifier);

    static constexpr Formats::TableFiles FILES = { .stock = "Spell", .takesGiven = true };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&SpellRec::m_ID),
            &SpellRec::m_category,
            &SpellRec::m_dispelType,
            &SpellRec::m_mechanic,
            &SpellRec::m_attributes,
            &SpellRec::m_attributesEx,
            &SpellRec::m_attributesExB,
            &SpellRec::m_attributesExC,
            &SpellRec::m_attributesExD,
            &SpellRec::m_attributesExE,
            &SpellRec::m_attributesExF,
            &SpellRec::m_attributesExG,
            &SpellRec::m_shapeshiftMask,
            &SpellRec::m_shapeshiftExclude,
            &SpellRec::m_targets,
            &SpellRec::m_targetCreatureType,
            &SpellRec::m_requiresSpellFocus,
            &SpellRec::m_facingCasterFlags,
            &SpellRec::m_casterAuraState,
            &SpellRec::m_targetAuraState,
            &SpellRec::m_excludeCasterAuraState,
            &SpellRec::m_excludeTargetAuraState,
            &SpellRec::m_casterAuraSpell,
            &SpellRec::m_targetAuraSpell,
            &SpellRec::m_excludeCasterAuraSpell,
            &SpellRec::m_excludeTargetAuraSpell,
            &SpellRec::m_castingTimeIndex,
            &SpellRec::m_recoveryTime,
            &SpellRec::m_categoryRecoveryTime,
            &SpellRec::m_interruptFlags,
            &SpellRec::m_auraInterruptFlags,
            &SpellRec::m_channelInterruptFlags,
            &SpellRec::m_procTypeMask,
            &SpellRec::m_procChance,
            &SpellRec::m_procCharges,
            &SpellRec::m_maxLevel,
            &SpellRec::m_baseLevel,
            &SpellRec::m_spellLevel,
            &SpellRec::m_durationIndex,
            &SpellRec::m_powerType,
            &SpellRec::m_manaCost,
            &SpellRec::m_manaCostPerLevel,
            &SpellRec::m_manaPerSecond,
            &SpellRec::m_manaPerSecondPerLevel,
            &SpellRec::m_rangeIndex,
            &SpellRec::m_speed,
            &SpellRec::m_modalNextSpell,
            &SpellRec::m_cumulativeAura,
            &SpellRec::m_totem,
            &SpellRec::m_reagent,
            &SpellRec::m_reagentCount,
            &SpellRec::m_equippedItemClass,
            &SpellRec::m_equippedItemSubclass,
            &SpellRec::m_equippedItemInvTypes,
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::kind),
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::dieSides),
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::pointsPerLevel),
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::basePoints),
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::mechanic),
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::targetA),
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::targetB),
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::radiusIndex),
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::aura),
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::auraPeriod),
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::amplitude),
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::chainTargets),
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::item),
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::misc),
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::miscB),
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::triggerSpell),
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::pointsPerCombo),
            Formats::EachFirstOf<NUM_FILE_CLASS_MASK_WORDS>(&SpellRec::m_fileEffects, &SpellEffect::classMask),
            &SpellRec::m_spellVisualID,
            &SpellRec::m_spellIconID,
            &SpellRec::m_activeIconID,
            &SpellRec::m_spellPriority,
            Formats::Localised(&SpellRec::m_name_lang),
            Formats::Localised(&SpellRec::m_nameSubtext_lang),
            Formats::Localised(&SpellRec::m_description_lang),
            Formats::Localised(&SpellRec::m_auraDescription),
            &SpellRec::m_manaCostPct,
            &SpellRec::m_startRecoveryCategory,
            &SpellRec::m_startRecoveryTime,
            &SpellRec::m_maxTargetLevel,
            &SpellRec::m_spellClassSet,
            Formats::FirstOf<NUM_FILE_CLASS_MASK_WORDS>(&SpellRec::m_spellClassMask),
            &SpellRec::m_maxTargets,
            &SpellRec::m_defenseType,
            &SpellRec::m_preventionType,
            &SpellRec::m_stanceBarOrder,
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::chainAmplitude),
            &SpellRec::m_minFactionID,
            &SpellRec::m_minReputation,
            &SpellRec::m_requiredAuraVision,
            &SpellRec::m_requiredTotemCategoryID,
            &SpellRec::m_requiredAreasID,
            &SpellRec::m_schoolMask,
            &SpellRec::m_runeCostID,
            &SpellRec::m_spellMissileID,
            &SpellRec::m_powerDisplayID,
            Formats::Each(&SpellRec::m_fileEffects, &SpellEffect::bonusCoefficient),
            &SpellRec::m_descriptionVariablesID,
            &SpellRec::m_difficulty);
    }
};
