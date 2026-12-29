#include "engine/casc/BlockTable.h"
#include <algorithm>

namespace Casc {

namespace {

constexpr uint32_t BLOCK_ROW = LEAST_HEADER - HEADER_START;
constexpr uint8_t BLOCK_TABLE = 0x0F;
constexpr uint8_t MAGIC[4] = { 'B', 'L', 'T', 'E' };
/// What zlib turns one byte into at most.
constexpr uint64_t MOST_OF_BYTE = 1032;

} // namespace

uint32_t HeaderSize(Bytes start) {
    const uint32_t size = static_cast<uint32_t>(LoadBig(start, 4, 4));
    const uint32_t count = static_cast<uint32_t>(LoadBig(start, 9, 3));
    return std::equal(std::begin(MAGIC), std::end(MAGIC), start.begin()) && start[8] == BLOCK_TABLE && count && size == HEADER_START + count * BLOCK_ROW ? size : 0;
}

bool ReadBlockTable(Bytes header, const Key& key, LargeVector<Block>& blocks) {
    if (Key::Of(header) != key) {
        return false;
    }

    blocks.resize((header.size() - HEADER_START) / BLOCK_ROW);
    uint64_t from = header.size();
    uint64_t to = 0;

    for (size_t i = 0; i < blocks.size(); i++) {
        const size_t row = HEADER_START + i * BLOCK_ROW;
        Block& block = blocks[i];
        block.packedSize = static_cast<uint32_t>(LoadBig(header, row, 4));
        block.size = static_cast<uint32_t>(LoadBig(header, row + 4, 4));
        block.check = Load<Key>(header, row + 8);

        if (!block.packedSize || block.size > (block.packedSize - 1) * MOST_OF_BYTE || !Fits(UINT32_MAX, from, block.packedSize) || !Fits(MOST_SIZE, to, block.size)) {
            return false;
        }

        block.from = static_cast<uint32_t>(from);
        block.to = static_cast<uint32_t>(to);
        from += block.packedSize;
        to += block.size;
    }

    return true;
}

uint64_t LargestSize(uint64_t packedSize) {
    // The first byte of a block says how it is packed.
    constexpr uint64_t LEAST = LEAST_HEADER + 1;
    return packedSize <= LEAST ? 0 : std::min((packedSize - LEAST) * MOST_OF_BYTE, MOST_SIZE);
}

} // namespace Casc
