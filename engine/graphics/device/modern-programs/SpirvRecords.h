#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ModernPrograms {

/**
 * How a translated program finds its record among those of a pass.
 */
enum class RecordForm : uint8_t {
    /// One record, bound as a uniform block: the program as the translator gives it. For a pass with one draw.
    Single,
    /// An array of records in a storage buffer; the number of the record is a push constant. For any stage.
    Numbered,
    /// The same array; the number is the push constant plus the index of the draw in an indirect call, so that one call
    /// draws with many records. The vertex stage computes it and hands it to the pixel stage. For these two stages.
    NumberedByDraw,
};

enum class CallRecords : uint8_t {
    /// An indirect call with several draws, each with a record of its own, or a call nothing is known of.
    Many,
    /// One record serves the whole call: a direct call, of one copy or of many.
    One,
};

/// Where a translated module has the number of its record from, and what it does with it.
enum class RecordNumber : uint8_t {
    /// It has none: it reads no record, or the one of RecordForm::Single.
    None,
    /// The push constant.
    Pushed,
    /// The push constant plus the index of the draw, and it hands the sum on: a vertex program of RecordForm::NumberedByDraw.
    HandedOn,
    /// What the vertex stage hands on: a pixel program of RecordForm::NumberedByDraw.
    FromVertex,
};

struct RecordsPlace {
    uint32_t set = 0;
    uint32_t binding = 0;
    /// The byte of the record number in the push constants.
    uint32_t pushOffset = 0;
    /// The vertex output and the pixel input that carry the record number, for NumberedByDraw.
    uint32_t location = 0;
};

struct RecordsResult {
    /// False when the program reads no record and has none to hand on: it is left as it is.
    bool changed = false;
    /// The bytes from a record to the next; 0 for a program that reads none.
    uint32_t recordBytes = 0;
};

/**
 * Turns the uniform block at a place into an array of such blocks in a storage buffer, and every read of the block
 * into a read of one record of the array.
 *
 * With NumberedByDraw, what is reached through an array of images or of samplers is marked as not uniform, since two
 * draws of one call may read different slots; what the module marks itself is not marked again. A vertex program
 * hands the number on even when it reads no record.
 *
 * With Numbered, a pixel program that takes from such an array by an index that is no constant declares the capability for it: the
 * index is the same for the whole draw, which is less than what the marks ask of a device, but not nothing.
 *
 * @param module  a module with one entry point, as the translator writes them
 * @return false with the reason in @p reason; the module is then as it was
 */
bool NumberRecords(std::vector<uint32_t>& module, RecordForm form, const RecordsPlace& place, RecordsResult& result, std::string* reason);

/**
 * Whether a module reads the block or the array of records at a place, in any of the forms. A program that reads
 * none may still declare it.
 */
bool ReadsRecords(std::span<const uint32_t> module, const RecordsPlace& place);

/// Read from the declarations of a module that Translate gave, in any form. None for words that are no module, for no words at all too.
RecordNumber RecordNumberOf(std::span<const uint32_t> module);

/**
 * Whether both programs of a draw read the record of that draw, in every call of this kind. To ask before a pipeline is made: no
 * layer that checks a pipeline sees a number that is the same for draws that have records of their own.
 *
 * In a direct call the index of the draw is 0, so what is pushed and what the vertex stage hands on are the same number.
 *
 * Not to be asked with Many for a program of RecordForm::Single, nor for one without words: both have no number (RecordNumber::None), as a
 * program that reads no record, but the first reads one and the same record for every draw.
 */
constexpr bool MayPair(RecordNumber vertex, RecordNumber pixel, CallRecords records) {
    // No vertex program takes the number from another stage, and no pixel program hands it on.
    if (vertex == RecordNumber::FromVertex || pixel == RecordNumber::HandedOn) {
        return false;
    }

    // Each draw after the first would read the record of the first.
    if (records == CallRecords::Many && (vertex == RecordNumber::Pushed || pixel == RecordNumber::Pushed)) {
        return false;
    }

    // An input that no output gives has no value.
    return pixel != RecordNumber::FromVertex || vertex == RecordNumber::HandedOn;
}

} // namespace ModernPrograms
