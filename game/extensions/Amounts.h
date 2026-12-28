#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include "engine/storm/storm.h"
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

    /** The kinds of all that one shown number is made of. */
    class Kinds {
        uint32_t m_bits = 0;

        public:
        Kinds() = default;
        Kinds(Kind kind) : m_bits(1u << static_cast<uint32_t>(kind)) {}

        void Add(Kinds others) {
            this->m_bits |= others.m_bits;
        }

        bool Has(Kind kind) const {
            return this->m_bits & 1u << static_cast<uint32_t>(kind);
        }
    };

    // Whether a kind has another factor than 1.
    extern bool g_multiplied;
    double Multiply(Kind kind, double value);

    /** The number to show for `value`, not rounded: `value` itself as long as no extension asked for another. */
    inline double Shown(Kind kind, double value) {
        return g_multiplied ? Multiply(kind, value) : value;
    }

    /** The same before it is made whole by one side: 1.3 has no float, and a thousand of them are 1300, not a hair less. */
    double ShownToCut(Kind kind, float value);

    /** The kind of an amount of this POWER_TYPE: only mana has one. */
    Kind OfPower(int32_t powerType);
    /** The kind such a number is multiplied as: None when it has no kind, or kinds whose factors differ. */
    Kind Together(Kinds kinds);
    bool HasFactor(Kind kind);

    /** The number to show, whole, as text: the nearest one, half away from zero. */
    std::string Print(Kind kind, double value);
    /** The same for the texts over the heads, which an extension may want short. */
    std::string PrintOverHead(Kind kind, double value);
    /** The same from the number as it is written, "12" or "12.50": one decimal at most, and none when it had none. */
    std::string Reprint(Kind kind, const char* number);

    /** A number the client works out before it writes it: what it writes, and what is written once the kind has a factor. */
    template <typename Written>
    struct Both {
        Written real;
        double shown; // already multiplied
    };

    /** A number that is cut to a whole one: once multiplied and not before. */
    Both<int32_t> Cut(Kind kind, float value);
    /** A number written with one decimal, multiplied with all those it has. */
    Both<double> Exact(Kind kind, double value);

    /** The format with a "%s" for each of its arguments: it takes what the functions above print. */
    std::string AsTexts(std::string_view format);

    std::string AsText(Kind kind, int32_t value);
    /** A number the client writes with one decimal. */
    std::string AsText(Kind kind, double value);
    std::string AsText(Kind kind, const char* text);
    /** A sign. */
    std::string AsText(Kind kind, char letter);
    /** One decimal at most, and none when it is 0. */
    std::string PrintMultiplied(double shown);

    template <typename Written>
    std::string AsText(Kind, Both<Written> number) {
        return PrintMultiplied(number.shown);
    }

    template <typename Argument>
    Argument Real(Argument argument) {
        return argument;
    }

    template <typename Written>
    Written Real(Both<Written> number) {
        return number.real;
    }

    /** SStrPrintf with the numbers of the arguments shown as this kind. */
    template <typename... Arguments>
    void Write(char* out, size_t size, Kind kind, const char* format, Arguments... arguments) {
        if (!g_multiplied || !HasFactor(kind)) {
            SStrPrintf(out, size, format, Real(arguments)...);
        } else {
            SStrPrintf(out, size, AsTexts(format).c_str(), AsText(kind, arguments).c_str()...);
        }
    }
}
