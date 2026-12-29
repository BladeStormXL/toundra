#pragma once

// The fields of the constant blocks whose values a pipeline may be given when it is made, so that it leaves out what they switch
// off. Each is asked for by two specialization constants, "known" and the value: a program reads "known ? value : read" in front of
// what the field decides, and "known" is false for whoever gives nothing.
//
// The way of a caller: the program is translated with TranslateOptions::offersFields, and Translation::fields says what it offers.
// A draw takes its values (TakeFieldValues) and compares them with those its pipeline was made for. With any other value, the pipeline
// without values is the right one, always. GiveFieldValues makes what a pipeline is given.

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/graphics/device/modern-programs/Layout.h"

namespace ModernPrograms {

/// How a block holds a field. The constant of the value has the same 32 bits.
enum class FieldType : uint8_t {
    Float,
    Whole,
};

struct KnownField {
    /// The register of its block, in the pixel stage.
    uint32_t blockRegister = 0;
    /// The byte in the block.
    uint32_t byteOffset = 0;
    FieldType type = FieldType::Float;
    /// The numbers of its two specialization constants: a truth value of 32 bits, then the value.
    uint32_t knownConstant = 0;
    uint32_t valueConstant = 0;
};

/// The specialization constants of the fields are numbered from here on, past those of all other programs of the client.
constexpr uint32_t FIRST_FIELD_CONSTANT = 64;
/// How many there are, and so the most a program offers.
constexpr uint32_t KNOWN_FIELDS = 12;
/// Raise it with each change to the list of the fields: what was kept of the programs that offer them is made again, and nothing else.
constexpr uint32_t KNOWN_FIELDS_REVISION = 1;

/// All of them, always in the same order.
std::span<const KnownField, KNOWN_FIELDS> KnownFields();

/// The fields a program offers.
struct OfferedFields {
    /// Bit i: that of KnownFields()[i].
    uint32_t bits = 0;

    uint32_t Count() const { return static_cast<uint32_t>(std::popcount(this->bits)); }

    bool operator==(const OfferedFields&) const = default;
};

/// Read from the declarations of a module that Translate gave: the same as Translation::fields, for a caller that kept the words alone.
OfferedFields OfferedFieldsOf(std::span<const uint32_t> module);

/// The blocks of a draw in the pixel stage, by register, as they were filled; empty where the caller has none at hand. They are read, so
/// not the memory of the card.
using FilledBlocks = std::array<std::span<const std::byte>, RECORD_BLOCK_ADDRESSES>;

/// The values of the fields a program offers, by their bits: two zeros of different signs are two values. What a draw compares.
struct FieldValues {
    /// By number of KnownFields; 0 for a field that is not offered.
    std::array<uint32_t, KNOWN_FIELDS> words = {};

    bool operator==(const FieldValues&) const = default;
};

/**
 * The values a draw has. Nothing is allocated.
 *
 * @return false when a block that holds one is missing or ends before it: nothing is known of the draw, and the pipeline without
 *         values is the right one
 */
bool TakeFieldValues(OfferedFields offered, const FilledBlocks& blocks, FieldValues& values);

/// One specialization constant of a pipeline.
struct GivenConstant {
    uint32_t number = 0;
    /// Where its bytes start in GivenFields::data.
    uint32_t byteOffset = 0;
    uint32_t bytes = 0;
};

/// What a pipeline is given with a program.
struct GivenFields {
    /// The truth value of every field, then the values.
    std::array<uint32_t, 1 + KNOWN_FIELDS> data = {};
    std::array<GivenConstant, 2 * size_t{ KNOWN_FIELDS }> constants;
    /// How many constants there are.
    uint32_t count = 0;
};

/// Nothing is allocated.
GivenFields GiveFieldValues(OfferedFields offered, const FieldValues& values);

} // namespace ModernPrograms
