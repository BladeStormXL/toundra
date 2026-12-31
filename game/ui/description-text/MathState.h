#pragma once

#include "engine/storm/storm.h"
#include <cstddef>
#include <cstdint>
#include "game/extensions/Amounts.h"
#include "game/ui/description-text/EffectsRead.h"

class SpellRec;

enum MATHOP : uint8_t {
    MATHOP_CONSTANT = 0,
    MATHOP_SPELL = 1,
    MATHOP_SPELL_VARIABLE = 2,
    MATHOP_POW = 3,
    MATHOP_NEGATE = 4,
    MATHOP_MUL = 5,
    MATHOP_DIV = 6,
    MATHOP_MOD = 7,
    MATHOP_ADD = 8,
    MATHOP_SUB = 9,
    MATHOP_ABS = 10,
    MATHOP_CEIL = 11,
    MATHOP_FLOOR = 12,
    MATHOP_MIN = 13,
    MATHOP_MAX = 14,
    MATHOP_GT = 15,
    MATHOP_LT = 16,
    MATHOP_GTE = 17,
    MATHOP_LTE = 18,
    MATHOP_EQ = 19,
    MATHOP_COND = 20,
    MATHOP_CLAMP = 21,
    MATHOP_STAT_STRENGTH = 22,
    MATHOP_STAT_AGILITY = 23,
    MATHOP_STAT_STAMINA = 24,
    MATHOP_STAT_INTELLECT = 25,
    MATHOP_STAT_SPIRIT = 26,
    MATHOP_BASE_STAT_STRENGTH = 27,
    MATHOP_BASE_STAT_AGILITY = 28,
    MATHOP_BASE_STAT_STAMINA = 29,
    MATHOP_BASE_STAT_INTELLECT = 30,
    MATHOP_BASE_STAT_SPIRIT = 31,
    MATHOP_DURATION = 32,
    MATHOP_DURATION_UPPER = 33,
    MATHOP_POWER_COST = 34,
    MATHOP_POWER_COST_UPPER = 35,
    MATHOP_POWER_COST_PER_SECOND = 36,
    MATHOP_POWER_COST_PER_SECOND_UPPER = 37,
    MATHOP_PROC_CHANCE = 38,
    MATHOP_PROC_CHANCE_UPPER = 39,
    MATHOP_PROC_CHARGES = 40,
    MATHOP_PROC_CHARGES_UPPER = 41,
    MATHOP_CUMULATIVE_AURA = 42,
    MATHOP_CUMULATIVE_AURA_UPPER = 43,
    MATHOP_MAX_TARGET_LEVEL = 44,
    MATHOP_MAX_TARGET_LEVEL_UPPER = 45,
    MATHOP_MAX_TARGETS = 46,
    MATHOP_MAX_TARGETS_UPPER = 47,
    MATHOP_ATTACK_POWER = 48,
    MATHOP_ATTACK_POWER_EFFECTIVE = 49,
    MATHOP_RANGED_ATTACK_POWER = 50,
    MATHOP_RANGED_ATTACK_POWER_EFFECTIVE = 51,
    MATHOP_MAIN_HAND_WEAPON_MIN = 52,
    MATHOP_MAIN_HAND_WEAPON_MAX = 53,
    MATHOP_OFF_HAND_WEAPON_MIN = 54,
    MATHOP_OFF_HAND_WEAPON_MAX = 55,
    MATHOP_RANGED_WEAPON_MIN = 56,
    MATHOP_RANGED_WEAPON_MAX = 57,
    MATHOP_MAIN_HAND_DAMAGE_MIN = 58,
    MATHOP_MAIN_HAND_DAMAGE_MAX = 59,
    MATHOP_OFF_HAND_DAMAGE_MIN = 60,
    MATHOP_OFF_HAND_DAMAGE_MAX = 61,
    MATHOP_RANGED_DAMAGE_MIN = 62,
    MATHOP_RANGED_DAMAGE_MAX = 63,
    MATHOP_BASE_ARMOR = 64,
    MATHOP_ARMOR = 65,
    MATHOP_MAIN_HAND_SPEED = 66,
    MATHOP_MAIN_HAND_SPEED_UPPER = 67,
    MATHOP_OFF_HAND_SPEED = 68,
    MATHOP_OFF_HAND_SPEED_UPPER = 69,
    MATHOP_RANGED_SPEED = 70,
    MATHOP_RANGED_SPEED_UPPER = 71,
    MATHOP_LEVEL = 72,
    MATHOP_LEVEL_UPPER = 73,
    MATHOP_HANDS = 74,
    MATHOP_HANDS_UPPER = 75,
    MATHOP_SPELL_POWER = 76,
    MATHOP_SPELL_POWER_UPPER = 77,
    MATHOP_SPELL_POWER_HOLY = 78,
    MATHOP_SPELL_POWER_FIRE = 79,
    MATHOP_SPELL_POWER_NATURE = 80,
    MATHOP_SPELL_POWER_FROST = 81,
    MATHOP_SPELL_POWER_SHADOW = 82,
    MATHOP_SPELL_POWER_ARCANE = 83,
    MATHOP_SPELL_POWER_HOLY_UPPER = 84,
    MATHOP_SPELL_POWER_FIRE_UPPER = 85,
    MATHOP_SPELL_POWER_NATURE_UPPER = 86,
    MATHOP_SPELL_POWER_FROST_UPPER = 87,
    MATHOP_SPELL_POWER_SHADOW_UPPER = 88,
    MATHOP_SPELL_POWER_ARCANE_UPPER = 89,
    MATHOP_HEALING_POWER = 90,
    MATHOP_HEALING_POWER_UPPER = 91,
    MATHOP_DAMAGE_PCT_HOLY = 92,
    MATHOP_DAMAGE_PCT_FIRE = 93,
    MATHOP_DAMAGE_PCT_NATURE = 94,
    MATHOP_DAMAGE_PCT_FROST = 95,
    MATHOP_DAMAGE_PCT_SHADOW = 96,
    MATHOP_DAMAGE_PCT_ARCANE = 97,
    MATHOP_DAMAGE_PCT_HOLY_UPPER = 98,
    MATHOP_DAMAGE_PCT_FIRE_UPPER = 99,
    MATHOP_DAMAGE_PCT_NATURE_UPPER = 100,
    MATHOP_DAMAGE_PCT_FROST_UPPER = 101,
    MATHOP_DAMAGE_PCT_SHADOW_UPPER = 102,
    MATHOP_DAMAGE_PCT_ARCANE_UPPER = 103,
    MATHOP_HEALING_PCT = 104,
    MATHOP_HEALING_PCT_UPPER = 105,
    MATHOP_HEALING_DONE_PCT = 106,
    MATHOP_HEALING_DONE_PCT_UPPER = 107,

    // Of an effect of the spell, whose place is kept with the operation.
    MATHOP_MIN_POINTS = 108,
    MATHOP_MAX_POINTS = 109,
    MATHOP_RADIUS = 110,
    MATHOP_CHAIN_TARGETS = 111,
    MATHOP_AURA_PERIOD = 112,
    MATHOP_POINTS_PER_COMBO = 113,
    MATHOP_AMPLITUDE = 114,
    MATHOP_CHAIN_AMPLITUDE = 115,
    MATHOP_MISC_VALUE = 116,
    MATHOP_BONUS_COEFFICIENT = 117,
};

struct CFloatStack {
    private:
    float m_values[32];
    int32_t m_top = 32; // Grows downward: 32 is empty, 0 is full.
    bool m_isOverflown = false;

    public:
    bool IsEmpty() const {
        return this->m_top == 32;
    }

    bool IsFull() const {
        return this->m_top == 0;
    }

    /// A value was dropped: what is worked out from the others means nothing.
    bool IsOverflown() const {
        return this->m_isOverflown;
    }

    /// 0 for a value the text leaves out, as in "1+".
    float Pop() {
        return this->IsEmpty() ? 0.0f : this->m_values[this->m_top++];
    }

    void Push(float value) {
        if (this->IsFull()) {
            this->m_isOverflown = true;
            return;
        }

        this->m_values[--this->m_top] = value;
    }
};

class CFormula {
    private:
    // m_status: compiling, failed (compile or evaluate), or ready to evaluate, as QuestTextParser drives it.
    enum STATUS : uint32_t {
        STATUS_COMPILING = 0, // (inferred)
        STATUS_ERROR = 1, // (inferred)
        STATUS_OK = 2,
    };

    STATUS m_status;
    uint32_t m_numOps;
    MATHOP m_ops[128]; // Packed opcodes; integer operands are stored separately.
    uint8_t m_opEffects[128]; // Of the operations that read an effect, its place in the spell.
    uint32_t m_constantsCount;
    float m_constants[64];
    uint32_t m_otherSpellIDCount;
    int32_t m_otherSpellIDs[64]; // (inferred)
    uint32_t m_spellVariablesCount;
    float m_variables[32];
    const char* m_name;
    const char* m_text;
    // Of the effects and the costs it reads, by itself or through a variable.
    Amounts::Kinds m_kinds;
    EffectsRead m_effects;

    int32_t NextToken(char (&token)[32], int32_t* pos, int32_t* length);
    int32_t Expect(const char* token, int32_t* pos);
    void AddOp(MATHOP op, uint8_t effect = 0);
    void AddIntArg(int32_t value);
    int32_t CompilePrimary(int32_t pos);
    int32_t CompilePower(int32_t pos);
    int32_t CompileProduct(int32_t pos);
    int32_t CompileSum(int32_t pos);
    void ExecuteFunction(uint32_t op, CFloatStack* stack);
    void ExecuteOperator(uint32_t op, CFloatStack* stack);
    void GetVariableValue(uint32_t op, uint32_t effect, CFloatStack* stack, const SpellRec* spell, int32_t spellLevel, int32_t scale, int32_t parseUnit, int32_t parsePet, int32_t noModifiers);
    public:
    bool Compile(const char* name, const char* text) { // (inferred)
        this->m_text = text;
        this->m_numOps = 0;
        this->m_constantsCount = 0;
        this->m_otherSpellIDCount = 0;
        this->m_spellVariablesCount = 0;
        this->m_name = name;
        this->m_kinds = {};
        this->m_effects = {};
        this->m_status = STATUS_COMPILING;
        this->CompileSum(0);

        if (this->m_status == STATUS_ERROR) {
            return false;
        }

        this->m_status = STATUS_OK;
        return true;
    }

    bool IsValid() const { return this->m_status == STATUS_OK; } // (inferred)
    Amounts::Kinds GetKinds() const { return this->m_kinds; }
    const EffectsRead& GetEffects() const { return this->m_effects; }
    float Evaluate(const SpellRec* spell, int32_t spellLevel, int32_t scale, int32_t parseUnit, int32_t parsePet, int32_t noModifiers);
};
