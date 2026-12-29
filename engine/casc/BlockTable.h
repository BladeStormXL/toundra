#pragma once

#include <cstdint>
#include "engine/casc/Bytes.h"
#include "engine/casc/LargeVector.h"

namespace Casc {

/** One block of a stored file (BLTE), as its header tells. */
struct Block {
    uint32_t from; ///< in the stored file
    uint32_t packedSize;
    uint32_t to; ///< in the content
    uint32_t size;
    Key check;
};

/// The bytes HeaderSize needs, and those of the shortest header.
constexpr uint32_t HEADER_START = 12;
constexpr uint32_t LEAST_HEADER = 36;
/// Of a content: far above the largest file of a game. Then of a stored file, which plain bytes make a little larger.
constexpr uint64_t MOST_SIZE = 1 << 30;
constexpr uint64_t MOST_STORED = MOST_SIZE + (MOST_SIZE >> 6);

/// The size of the header a stored file starts with; 0 when it starts with none. Of the first HEADER_START bytes.
uint32_t HeaderSize(Bytes start);

/**
 * Takes the blocks out of a whole header. False when it is not the one `key` names, or a block of it cannot be true. The blocks follow each
 * other without a hole from the end of the header on: what the last one ends at is for the caller to hold against what it knows.
 */
bool ReadBlockTable(Bytes header, const Key& key, LargeVector<Block>& blocks);

/// The largest size a file stored in `packedSize` bytes can have, MOST_SIZE at most: what says more is damaged.
uint64_t LargestSize(uint64_t packedSize);

} // namespace Casc
