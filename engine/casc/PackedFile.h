#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include "engine/casc/Bytes.h"
#include "engine/casc/LargeVector.h"
#include "engine/casc/Source.h"

namespace Casc {

/**
 * A file of the storage as it is stored (BLTE): a header with the size and the MD5 of each block, then the blocks, plain or
 * packed with zlib. A block is checked before it is unpacked, and only the blocks a read touches are read.
 *
 * Making one reads nothing, but what the lists say of it is held against the size of its source: Check tells before any memory is
 * taken for it. One thread at a time reads one of these; two of the same file have nothing in common.
 */
class PackedFile {
    public:
    /// @param file        what holds it; it stays there as long as this
    /// @param at          where it starts in it
    /// @param packedSize  as the lists say, like the two next
    PackedFile(const SourceFile* file, uint64_t at, uint32_t packedSize, uint32_t size, const Key& key);
    /// The same for one that has a file of the source for itself; null when that one is missing: each read then says so.
    PackedFile(std::unique_ptr<SourceFile> file, uint32_t packedSize, uint32_t size, const Key& key);

    /// Read when its bytes are there and can hold its size; each read gives any other answer again.
    ReadResult Check() const { return this->m_state; }

    uint32_t GetSize() const { return this->m_size; }
    /// Fills `out` from the byte `at`: the whole of it lies in the file.
    ReadResult Read(uint32_t at, std::span<uint8_t> out);

    /// The largest size a file stored in `packedSize` bytes can have, 1 GB at most: what says more is damaged.
    static uint64_t LargestSize(uint64_t packedSize);

    private:
    struct Block {
        uint32_t from; ///< in the stored file
        uint32_t packedSize;
        uint32_t to; ///< in the content
        uint32_t size;
        Key check;
    };

    std::unique_ptr<SourceFile> m_own;
    const SourceFile* m_file;
    uint64_t m_at;
    uint32_t m_packedSize;
    uint32_t m_size;
    Key m_key;
    ReadResult m_state;
    LargeVector<Block> m_blocks;
    /// The block the last read ended inside of, unpacked: small reads one after the other unpack it once.
    LargeVector<uint8_t> m_kept;
    size_t m_keptBlock = SIZE_MAX;

    /// Reads and checks the header. `start` is the start of the stored file, as many bytes as were read.
    ReadResult TakeHeader(LargeVector<uint8_t>& start);
    ReadResult ReadBlocks(uint32_t at, std::span<uint8_t> out);
};

} // namespace Casc
