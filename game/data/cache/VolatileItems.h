#pragma once

#include <cstdint>

/**
 * The items whose numbers the server gives and takes back while the client runs: one range of numbers, none at the start.
 * Their records are neither written to the cache file nor taken from it, and a refusal takes a loaded one away, where it
 * leaves that of any other item.
 *
 * A pointer to a record is good until the end of the frame that asked for it. So a record never goes at once: it is noted,
 * and goes between two frames, when no function holds it, once the client knows no item object of its number. An answer that
 * comes before keeps it.
 */
namespace VolatileItems {
    /**
     * The range, both ends in it, in place of the one before; 0, 0 for none. What came from the cache file in it goes, and
     * what is loaded in it stays off the disk until the client closes, whatever range comes after.
     */
    void SetRange(uint32_t first, uint32_t last);
    bool Holds(int32_t itemId);

    /** The server refused this item. */
    void Refused(int32_t itemId);
    /** The server described it: the record stays. */
    void Answered(int32_t itemId);
    /** Between two frames, no function of the client below on the stack: the records that wait to go. */
    void TakeAway();
}
