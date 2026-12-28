#pragma once

#include <cstdint>

/**
 * The items whose numbers the server gives and takes back while the client runs: one range of numbers, none at the start.
 * Their records, and those of their names alone, are neither written to the cache files nor taken from them, and a refusal
 * takes a loaded one away, where it leaves that of any other item.
 *
 * A record goes between two frames, when no function holds it, once the client knows no item object of its number; an answer
 * that comes before keeps it. Its texts are freed sooner, by the next answer about the item. So neither a pointer to a record
 * nor one to its texts is kept from one message or one frame to the next: what lasts is the number, or a copy of the text.
 */
namespace VolatileItems {
    /**
     * The range, both ends in it, in place of the one before; 0, 0 for none. What came from the cache files in it goes, and
     * what is loaded in it stays off the disk until the client closes, whatever range comes after.
     */
    void SetRange(uint32_t first, uint32_t last);
    bool Holds(int32_t itemId);

    /** The server refused this item. */
    void Refused(int32_t itemId);
    /** The server described it: the record stays. */
    void Answered(int32_t itemId);
    /** The same for the record of its name alone. */
    void NameRefused(int32_t itemId);
    void NameAnswered(int32_t itemId);
    /** The record of an item, in the range or not, goes as after a refusal. */
    void Leave(int32_t itemId);
    /** Between two frames, no function of the client below on the stack: the records that wait to go. */
    void TakeAway();
}
