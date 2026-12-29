#include "engine/casc/PackedFile.h"
#include <algorithm>
#include <libdeflate.h>

namespace Casc {

namespace {

constexpr uint32_t HEAD = 12;
constexpr uint32_t BLOCK_ROW = 24;
constexpr uint8_t BLOCK_TABLE = 0x0F;
constexpr uint8_t PLAIN = 'N';
constexpr uint8_t ZLIB = 'Z';
/// What zlib turns one byte into at most.
constexpr uint64_t MOST_OF_BYTE = 1032;
/// Far above the largest file of a game.
constexpr uint64_t MOST_SIZE = 1 << 30;

/// Read in one go: most files are smaller, and need no second read. A larger one is read this much at a time.
constexpr uint32_t ONE_READ = 1 << 20;
/// What is read of a larger file to have its header: enough for 170 blocks, 42 MB with blocks of 256 KB.
constexpr uint32_t FIRST_READ = 4096;

/** The packed bytes of the read a thread is in. The thread keeps the memory for the next one, but not that of a rare large block. */
class PackedBytes {
    public:
    PackedBytes() = default;
    ~PackedBytes() {
        if (s_bytes.capacity() > 4 * ONE_READ) {
            s_bytes = LargeVector<uint8_t>();
        }
    }
    PackedBytes(const PackedBytes&) = delete;
    PackedBytes& operator=(const PackedBytes&) = delete;

    LargeVector<uint8_t>& Get() const { return s_bytes; }

    private:
    static thread_local LargeVector<uint8_t> s_bytes;
};

thread_local LargeVector<uint8_t> PackedBytes::s_bytes;

/** What unpacks zlib, one for each thread: it holds tables that are made again for each block. */
class Unpacker {
    public:
    Unpacker() : m_tables(libdeflate_alloc_decompressor()) {
        if (!this->m_tables) {
            throw std::bad_alloc();
        }
    }
    ~Unpacker() { libdeflate_free_decompressor(this->m_tables); }
    Unpacker(const Unpacker&) = delete;
    Unpacker& operator=(const Unpacker&) = delete;

    /// False when the stream is not whole or gives another number of bytes than `out` has.
    bool Unpack(Bytes stream, std::span<uint8_t> out) const {
        return libdeflate_zlib_decompress(this->m_tables, stream.data(), stream.size(), out.data(), out.size(), nullptr) == LIBDEFLATE_SUCCESS;
    }

    private:
    libdeflate_decompressor* m_tables;
};

bool Unpack(Bytes packed, std::span<uint8_t> out) {
    const Bytes body = packed.subspan(1);

    if (packed[0] == PLAIN) {
        if (body.size() != out.size()) {
            return false;
        }

        std::ranges::copy(body, out.begin());
        return true;
    }

    if (packed[0] != ZLIB) {
        return false;
    }

    thread_local const Unpacker s_unpacker;
    return s_unpacker.Unpack(body, out);
}

} // namespace

PackedFile::PackedFile(const SourceFile* file, uint64_t at, uint32_t packedSize, uint32_t size, const Key& key) : m_file(file), m_at(at), m_packedSize(packedSize), m_size(size), m_key(key) {
    if (size > LargestSize(packedSize)) {
        this->m_state = ReadResult::Damaged;
    } else {
        this->m_state = file && Fits(file->GetSize(), at, packedSize) ? ReadResult::Read : ReadResult::Missing;
    }
}

PackedFile::PackedFile(std::unique_ptr<SourceFile> file, uint32_t packedSize, uint32_t size, const Key& key) : PackedFile(file.get(), 0, packedSize, size, key) {
    this->m_own = std::move(file);
}

uint64_t PackedFile::LargestSize(uint64_t packedSize) {
    // The first byte of a block says how it is packed.
    constexpr uint64_t LEAST = HEAD + BLOCK_ROW + 1;
    return packedSize <= LEAST ? 0 : std::min((packedSize - LEAST) * MOST_OF_BYTE, MOST_SIZE);
}

ReadResult PackedFile::TakeHeader(LargeVector<uint8_t>& start) {
    const auto read = [&](uint32_t bytes) {
        start.resize(bytes);
        return this->m_file->ReadAt(this->m_at, start);
    };

    if (this->m_packedSize < HEAD + BLOCK_ROW) {
        return ReadResult::Damaged;
    }

    if (!read(this->m_packedSize <= ONE_READ ? this->m_packedSize : FIRST_READ)) {
        return ReadResult::Missing;
    }

    constexpr uint8_t MAGIC[4] = { 'B', 'L', 'T', 'E' };
    const uint32_t header = static_cast<uint32_t>(LoadBig(start, 4, 4));
    const uint32_t count = static_cast<uint32_t>(LoadBig(start, 9, 3));

    if (!std::equal(std::begin(MAGIC), std::end(MAGIC), start.begin()) || start[8] != BLOCK_TABLE || !count || header != HEAD + count * BLOCK_ROW || header > this->m_packedSize) {
        return ReadResult::Damaged;
    }

    if (header > start.size() && !read(header)) {
        return ReadResult::Missing;
    }

    if (Key::Of(Bytes(start).first(header)) != this->m_key) {
        return ReadResult::Damaged;
    }

    LargeVector<Block> blocks(count);
    uint64_t from = header;
    uint64_t to = 0;

    for (uint32_t i = 0; i < count; i++) {
        const uint32_t row = HEAD + i * BLOCK_ROW;
        Block& block = blocks[i];
        block.packedSize = static_cast<uint32_t>(LoadBig(start, row, 4));
        block.size = static_cast<uint32_t>(LoadBig(start, row + 4, 4));
        block.check = Load<Key>(start, row + 8);

        if (!block.packedSize || block.size > (block.packedSize - 1) * MOST_OF_BYTE || !Fits(this->m_packedSize, from, block.packedSize) || !Fits(this->m_size, to, block.size)) {
            return ReadResult::Damaged;
        }

        block.from = static_cast<uint32_t>(from);
        block.to = static_cast<uint32_t>(to);
        from += block.packedSize;
        to += block.size;
    }

    if (from != this->m_packedSize || to != this->m_size) {
        return ReadResult::Damaged;
    }

    this->m_blocks = std::move(blocks);
    return ReadResult::Read;
}

ReadResult PackedFile::Read(uint32_t at, std::span<uint8_t> out) {
    if (this->m_state != ReadResult::Read) {
        return this->m_state;
    }

    if (!Fits(this->m_size, at, out.size())) {
        return ReadResult::Damaged;
    }

    try {
        return this->ReadBlocks(at, out);
    } catch (const std::bad_alloc&) {
        return ReadResult::NoMemory;
    }
}

ReadResult PackedFile::ReadBlocks(uint32_t at, std::span<uint8_t> out) {
    const PackedBytes kept;
    LargeVector<uint8_t>& bytes = kept.Get();
    // The part of the stored file that `bytes` holds.
    uint64_t bytesAt = 0;
    uint64_t bytesEnd = 0;

    if (this->m_blocks.empty()) {
        if (const ReadResult header = this->TakeHeader(bytes); header != ReadResult::Read) {
            return header;
        }

        bytesEnd = bytes.size();
    }

    // The last block that starts at or before `at`; empty ones hold nothing to read.
    size_t index = static_cast<size_t>(std::ranges::upper_bound(this->m_blocks, at, {}, &Block::to) - this->m_blocks.begin()) - 1;
    ReadResult result = ReadResult::Read;

    for (; !out.empty(); index++) {
        const Block& block = this->m_blocks[index];
        const uint32_t skipped = at - block.to;
        const size_t wanted = std::min<size_t>(block.size - skipped, out.size());

        if (!wanted) {
            continue;
        }

        if (index != this->m_keptBlock) {
            if (block.from < bytesAt || block.from + static_cast<uint64_t>(block.packedSize) > bytesEnd) {
                // This block, and with it those the read goes on with.
                uint64_t end = block.from + static_cast<uint64_t>(block.packedSize);

                for (size_t next = index + 1; next < this->m_blocks.size() && this->m_blocks[next].to < at + out.size() && end + this->m_blocks[next].packedSize - block.from <= ONE_READ; next++) {
                    end += this->m_blocks[next].packedSize;
                }

                bytesAt = block.from;
                bytesEnd = end;
                bytes.resize(static_cast<size_t>(end - bytesAt));

                if (!this->m_file->ReadAt(this->m_at + bytesAt, bytes)) {
                    result = ReadResult::Missing;
                    break;
                }
            }

            const Bytes packed = Bytes(bytes).subspan(static_cast<size_t>(block.from - bytesAt), block.packedSize);
            const bool whole = wanted == block.size;

            if (!whole) {
                this->m_keptBlock = SIZE_MAX;
                this->m_kept.resize(block.size);
            }

            // The checksum in a zlib stream does not do instead of the MD5: a copy from another place can change a few bytes and keep it.
            if (Key::Of(packed) != block.check || !Unpack(packed, whole ? out.first(wanted) : std::span(this->m_kept))) {
                result = ReadResult::Damaged;
                break;
            }

            this->m_keptBlock = whole ? this->m_keptBlock : index;
        }

        if (index == this->m_keptBlock) {
            std::ranges::copy(Bytes(this->m_kept).subspan(skipped, wanted), out.begin());
        }

        at += static_cast<uint32_t>(wanted);
        out = out.subspan(wanted);
    }

    return result;
}

} // namespace Casc
