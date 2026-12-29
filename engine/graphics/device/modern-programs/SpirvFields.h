#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ModernPrograms {

/// One number of a constant block: the register of the block and the byte of the number in it.
struct FieldPlace {
    uint32_t blockRegister = 0;
    uint32_t byteOffset = 0;

    bool operator==(const FieldPlace&) const = default;
};

/// A field whose value a pipeline may be given, and the numbers of the two constants it is given by.
struct FieldOffer {
    FieldPlace place;
    /// A truth value, false by default: whether the other constant holds.
    uint32_t knownConstant = 0;
    /// The value, 32 bits.
    uint32_t valueConstant = 0;
};

/// The most fields one call offers.
constexpr uint32_t MOST_OFFERS = 32;

/// A field that decides, and how many decisions of the program it has a part in.
struct DecidingField {
    FieldPlace place;
    uint32_t decisions = 0;
};

struct Decisions {
    /// The branches, the switches and the selects of a module.
    uint32_t all = 0;
    /// Those that a comparison of fields and constants alone decides, or has a part in through "and", "or" and "not".
    uint32_t byFields = 0;
    /// By register, then by byte.
    std::vector<DecidingField> fields;
};

/**
 * The fields of constant blocks that decide what a module does.
 *
 * A field decides when it reaches a branch, a switch or the condition of a select through nothing but comparisons, operations on whole
 * numbers and on truth values, conversions between numbers and constants: a pipeline that knows its value then knows the
 * decision, or the part of it that an "and" or an "or" adds. What goes through a sum or a product of floats does not count, nor what is compared with
 * a number of the pixel: no branch would go away.
 *
 * To be asked of what the translator gives, before the records are numbered.
 *
 * @param set, binding  where the record of the program is: a uniform block that starts with the addresses of the blocks
 * @return false with the reason in @p reason, for words that are no whole module
 */
bool FindDecisions(std::span<const uint32_t> module, uint32_t set, uint32_t binding, Decisions& decisions, std::string* reason);

/**
 * Lets a pipeline give the values of some fields: on the way to each decision the read of such a field becomes "known ? value :
 * read", both being specialization constants. The read stays, and so does all that uses it by itself.
 *
 * An operation on whole numbers, a conversion or a select that lies between the read and the decision takes the choice too, and
 * with it all else that uses its result, a colour as well as the decision. So a value that is not the one in the block may change
 * more than the decisions. With nothing given, or with the value of the block, the module does the same operations on the same
 * numbers.
 *
 * Fields that do not decide (FindDecisions) are not touched, and a comparison with one that is not offered is left whole.
 *
 * @param offers  at most MOST_OFFERS, no place twice
 * @param offered  bit i: the module has the constants of offers[i]
 * @return false with the reason in @p reason; the module is then as it was
 */
bool OfferFields(std::vector<uint32_t>& module, uint32_t set, uint32_t binding, std::span<const FieldOffer> offers, uint32_t& offered, std::string* reason);

} // namespace ModernPrograms
