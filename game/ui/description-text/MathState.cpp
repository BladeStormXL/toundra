#include "engine/platform/TimeManager.h"
#include "game/ui/description-text/MathState.h"
#include "engine/storm/storm.h"
#include "game/data/cache/DBCacheInstances.h"
#include "game/data/records/SpellRadiusRec.h"
#include "game/data/records/SpellRec.h"
#include "game/spells/Spell_C.h"
#include "game/data/cache/ItemStats.h"
#include <cstdint>
#include "engine/base/Types.h"
#include "game/entities/items/VisibleItem_C.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/ui/character/PaperDollInfoFrame.h"
#include "game/ui/action-bars/PetInfo.h"
#include "game/ui/description-text/QuestTextParser.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <string_view>

static const MathFunction s_mathFunctions[12] = {
    { "abs", 1 },
    { "ceil", 1 },
    { "floor", 1 },
    { "min", 2 },
    { "max", 2 },
    { "gt", 2 },
    { "lt", 2 },
    { "gte", 2 },
    { "lte", 2 },
    { "eq", 2 },
    { "cond", 3 },
    { "clamp", 3 },
};

static const char* s_mathVariables[] = {
    "STR", "AGI", "STA", "INT", "SPI", "str", "agi", "sta", "int", "spi",
    "d", "D", "c", "C", "p", "P", "h", "H", "n", "N", "u", "U", "v", "V", "i", "I", "ap", "AP", "rap", "RAP",
    "mwb", "MWB", "owb", "OWB", "rwb", "RWB", "mw", "MW", "ow", "OW", "rw", "RW",
    "ar", "AR", "mws", "MWS", "ows", "OWS", "rws", "RWS", "pl", "PL", "hnd", "HND",
    "sp", "SP", "sph", "spfi", "spn", "spfr", "sps", "spa", "SPH", "SPFI", "SPN", "SPFR", "SPS", "SPA",
    "bh", "BH", "ph", "pfi", "pn", "pfr", "ps", "pa", "PH", "PFI", "PN", "PFR", "PS", "PA",
    "pbh", "pBH", "pbhd", "pBHD",
};

static_assert(MATHOP_STAT_STRENGTH + std::size(s_mathVariables) == MATHOP_MIN_POINTS, "a name for each operation up to those of an effect");

/** A value of an effect: its name is this one, then the number of the effect from 1. */
struct EffectVariable {
    std::string_view name;
    MATHOP op;
};

static const EffectVariable s_effectVariables[] = {
    { "s", MATHOP_MIN_POINTS }, // no text of the 3.3.5 client has it in a formula
    { "S", MATHOP_MAX_POINTS },
    { "m", MATHOP_MIN_POINTS },
    { "M", MATHOP_MAX_POINTS },
    { "a", MATHOP_RADIUS },
    { "A", MATHOP_RADIUS },
    { "x", MATHOP_CHAIN_TARGETS },
    { "X", MATHOP_CHAIN_TARGETS },
    { "t", MATHOP_AURA_PERIOD },
    { "T", MATHOP_AURA_PERIOD },
    { "b", MATHOP_POINTS_PER_COMBO },
    { "B", MATHOP_POINTS_PER_COMBO },
    { "e", MATHOP_AMPLITUDE },
    { "E", MATHOP_AMPLITUDE },
    { "f", MATHOP_CHAIN_AMPLITUDE },
    { "F", MATHOP_CHAIN_AMPLITUDE },
    { "q", MATHOP_MISC_VALUE },
    { "Q", MATHOP_MISC_VALUE },
    { "bc", MATHOP_BONUS_COEFFICIENT },
    { "BC", MATHOP_BONUS_COEFFICIENT },
};

static const char* s_mathDelimiters = "()[]^*/%+-#,> ";

static MATHOP LookupMathFunction(const char* name, int32_t* argCount) {
    for (uint32_t i = 0; i < 12; i++) {
        if (!SStrCmpI(name, s_mathFunctions[i].m_name, STORM_MAX_STR)) {
            *argCount = s_mathFunctions[i].m_argCount;
            return static_cast<MATHOP>(i + MATHOP_ABS);
        }
    }

    *argCount = 0;
    return MATHOP_CONSTANT;
}

static MATHOP LookupMathVariable(const char* name) {
    if (!name || !*name) {
        return MATHOP_CONSTANT;
    }

    for (uint32_t i = 0; i < std::size(s_mathVariables); i++) {
        if (!SStrCmp(name, s_mathVariables[i], STORM_MAX_STR)) {
            return static_cast<MATHOP>(i + MATHOP_STAT_STRENGTH);
        }
    }

    return MATHOP_CONSTANT;
}

/** The operation of a value of an effect, "m12", whose place in the spell is then in `effect`; else MATHOP_CONSTANT. */
static MATHOP LookupEffectVariable(std::string_view name, uint8_t& effect) {
    const size_t letters = std::min(name.find_first_of("123456789"), name.size());
    uint32_t number = 0;
    const char* const end = name.data() + name.size();

    if (std::from_chars(name.data() + letters, end, number).ptr != end || number < 1 || number > MAX_SPELL_EFFECTS) {
        return MATHOP_CONSTANT;
    }

    for (const EffectVariable& variable : s_effectVariables) {
        if (variable.name == name.substr(0, letters)) {
            effect = static_cast<uint8_t>(number - 1);
            return variable.op;
        }
    }

    return MATHOP_CONSTANT;
}

// A formula that does not fit is one the client cannot read.
void CFormula::AddOp(MATHOP op, uint8_t effect) {
    if (this->m_numOps == std::size(this->m_ops)) {
        this->m_status = STATUS_ERROR;
        return;
    }

    this->m_ops[this->m_numOps] = op;
    this->m_opEffects[this->m_numOps] = effect;
    this->m_numOps++;
}

void CFormula::AddIntArg(int32_t value) {
    if (this->m_otherSpellIDCount == std::size(this->m_otherSpellIDs)) {
        this->m_status = STATUS_ERROR;
        return;
    }

    this->m_otherSpellIDs[this->m_otherSpellIDCount] = value;
    this->m_otherSpellIDCount++;
}

int32_t CFormula::NextToken(char (&token)[32], int32_t* pos, int32_t* length) {
    *length = 0;
    const char* text = this->m_text + *pos;

    while (*text == ' ') {
        (*length)++;
        text++;
    }

    if (!*text) {
        *pos += *length;
        return 0;
    }

    const char* delimiter = SStrChr(s_mathDelimiters, *text);

    if (delimiter) {
        token[0] = *delimiter;
        token[1] = '\0';
        (*length)++;
        *pos += *length;
        return 1;
    }

    char* out = token;

    while (*text && !SStrChr(s_mathDelimiters, *text)) {
        if (out < token + sizeof(token) - 1) {
            *out++ = *text;
        } else {
            this->m_status = STATUS_ERROR;
        }

        text++;
        (*length)++;
    }

    *out = '\0';
    *pos += *length;
    return 1;
}

int32_t CFormula::Expect(const char* expected, int32_t* pos) {
    char token[32];
    int32_t length;

    if (!this->NextToken(token, pos, &length) || SStrCmpI(token, expected, STORM_MAX_STR)) {
        this->m_status = STATUS_ERROR;
        return 0;
    }

    return 1;
}

static const SpellVariables* FindSpellVariable(const char* name) {
    if (!name || !*name) {
        return nullptr;
    }

    for (uint32_t i = 0; i < s_spellVariables.m_count; i++) {
        if (!SStrCmp(s_spellVariables.m_data[i].m_name, name, STORM_MAX_STR)) {
            return &s_spellVariables.m_data[i];
        }
    }

    return nullptr;
}

int32_t CFormula::CompilePrimary(int32_t pos) {
    char token[32];
    char separator[32];
    char digits[sizeof(token)];
    int32_t length;

    if (!this->NextToken(token, &pos, &length)) {
        return pos;
    }

    char first = token[0];

    if (!token[1]) {
        if (first == '(') {
            pos = this->CompileSum(pos);
            this->Expect(")", &pos);
            return pos;
        }

        if (first == '-') {
            int32_t result = this->CompilePrimary(pos);
            this->AddOp(MATHOP_NEGATE);
            return result;
        }
    }

    if (first == '$') {
        const char* name = &token[1];

        if (token[1] == '<') {
            const SpellVariables* read = FindSpellVariable(&token[2]);

            if (this->m_spellVariablesCount == std::size(this->m_variables)) {
                this->m_status = STATUS_ERROR;
                return pos;
            }

            this->m_variables[this->m_spellVariablesCount] = read ? read->m_value : 0.0f;
            this->m_kinds.Add(read ? read->m_kinds : Amounts::Kinds());
            this->m_effects.Add(read ? read->m_effects : EffectsRead());
            this->m_spellVariablesCount++;
            this->AddOp(MATHOP_SPELL_VARIABLE);
            this->Expect(">", &pos);
            return pos;
        }

        int32_t argCount;
        MATHOP function = LookupMathFunction(name, &argCount);

        if (function) {
            this->Expect("(", &pos);
            pos = this->CompileSum(pos);

            for (int32_t i = argCount - 1; i; i--) {
                if (!this->NextToken(separator, &pos, &length) || SStrCmpI(separator, ",", STORM_MAX_STR)) {
                    this->m_status = STATUS_ERROR;
                }

                pos = this->CompileSum(pos);
            }

            this->AddOp(function);
            this->Expect(")", &pos);
            return pos;
        }

        if (isdigit(token[1]) && token[1]) {
            int32_t count = 0;

            while (token[1 + count] >= '0' && token[1 + count] <= '9') {
                digits[count] = token[1 + count];
                count++;
            }

            if (count) {
                digits[count] = '\0';
                this->AddIntArg(SStrToInt(digits));
                this->AddOp(MATHOP_SPELL);
                name = &token[1 + count];
            }
        }

        MATHOP variable = LookupMathVariable(name);

        if (variable) {
            this->AddOp(variable);
            return pos;
        }

        uint8_t effect = 0;

        if (const MATHOP value = LookupEffectVariable(name, effect)) {
            this->AddOp(value, effect);
            return pos;
        }
    }

    if (!isdigit(first) && first != '.') {
        this->m_status = STATUS_ERROR;
        return pos;
    }

    if (this->m_constantsCount == std::size(this->m_constants)) {
        this->m_status = STATUS_ERROR;
        return pos;
    }

    this->m_constants[this->m_constantsCount] = static_cast<float>(atof(token));
    this->m_constantsCount++;
    this->AddOp(MATHOP_CONSTANT);
    return pos;
}

int32_t CFormula::CompilePower(int32_t pos) {
    pos = this->CompilePrimary(pos);

    while (this->m_text[pos] == '^') {
        pos = this->CompilePrimary(pos + 1);
        this->AddOp(MATHOP_POW);
    }

    return pos;
}

int32_t CFormula::CompileProduct(int32_t pos) {
    pos = this->CompilePower(pos);

    while (true) {
        char op = this->m_text[pos];

        if (op != '*' && op != '/' && op != '%') {
            break;
        }

        pos = this->CompilePrimary(pos + 1);

        while (this->m_text[pos] == '^') {
            pos = this->CompilePrimary(pos + 1);
            this->AddOp(MATHOP_POW);
        }

        if (op == '%') {
            this->AddOp(MATHOP_MOD);
        } else if (op == '*') {
            this->AddOp(MATHOP_MUL);
        } else {
            this->AddOp(MATHOP_DIV);
        }
    }

    return pos;
}

int32_t CFormula::CompileSum(int32_t pos) {
    pos = this->CompileProduct(pos);

    while (true) {
        char op = this->m_text[pos];

        if (op != '+' && op != '-') {
            break;
        }

        pos = this->CompileProduct(pos + 1);
        this->AddOp(op == '+' ? MATHOP_ADD : MATHOP_SUB);
    }

    return pos;
}

void CFormula::ExecuteFunction(uint32_t op, CFloatStack* stack) {
    float args[3];

    for (int32_t i = s_mathFunctions[op - MATHOP_ABS].m_argCount; i;) {
        args[--i] = stack->Pop();
    }

    float result;

    switch (op) {
        case MATHOP_ABS:
            result = fabsf(args[0]);
            break;

        case MATHOP_CEIL:
            result = ceilf(args[0]);
            break;

        case MATHOP_FLOOR:
            result = static_cast<float>(floor(args[0]));
            break;

        case MATHOP_MIN:
            result = args[0] < args[1] ? args[0] : args[1];
            break;

        case MATHOP_MAX:
            result = args[0] > args[1] ? args[0] : args[1];
            break;

        case MATHOP_GT:
            result = args[1] >= args[0] ? 0.0f : 1.0f;
            break;

        case MATHOP_LT:
            result = args[1] <= args[0] ? 0.0f : 1.0f;
            break;

        case MATHOP_GTE:
            result = args[1] > args[0] ? 0.0f : 1.0f;
            break;

        case MATHOP_LTE:
            result = args[1] < args[0] ? 0.0f : 1.0f;
            break;

        case MATHOP_EQ:
            result = fabsf(args[0] - args[1]) >= 0.0001f ? 0.0f : 1.0f;
            break;

        case MATHOP_COND:
            result = args[0] == 0.0f ? args[2] : args[1];
            break;

        case MATHOP_CLAMP: {
            float upper = args[1] <= args[0] ? args[0] : args[1];
            result = args[0];

            if (args[2] <= upper) {
                result = args[2];
            } else if (args[1] > result) {
                result = args[1];
            }

            break;
        }

        default:
            this->m_status = STATUS_ERROR;
            result = 0.0f;
            break;
    }

    stack->Push(result);
}

void CFormula::ExecuteOperator(uint32_t op, CFloatStack* stack) {
    float result;

    switch (op) {
        case MATHOP_POW: {
            float exponent = stack->Pop();
            float base = stack->Pop();
            result = static_cast<float>(pow(base, exponent));
            break;
        }

        case MATHOP_NEGATE:
            result = -stack->Pop();
            break;

        case MATHOP_MUL: {
            float right = stack->Pop();
            float left = stack->Pop();
            result = right * left;
            break;
        }

        case MATHOP_DIV: {
            float right = stack->Pop();
            float left = stack->Pop();
            result = left / right;
            break;
        }

        case MATHOP_MOD: {
            float right = stack->Pop();
            float left = stack->Pop();
            double quotient = left / right;
            float fraction = static_cast<float>(quotient);
            result = static_cast<float>(left - (fraction - floor(quotient)) * right);
            break;
        }

        case MATHOP_ADD: {
            float right = stack->Pop();
            float left = stack->Pop();
            result = right + left;
            break;
        }

        case MATHOP_SUB: {
            float right = stack->Pop();
            float left = stack->Pop();
            result = left - right;
            break;
        }

        default:
            result = 0.0f;
            this->m_status = STATUS_ERROR;
            break;
    }

    stack->Push(result);
}
