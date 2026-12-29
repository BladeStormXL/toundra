#include "engine/casc/PackedFile.h"
#include <algorithm>
#include <libdeflate.h>

namespace Casc {

namespace {

constexpr uint8_t PLAIN = 'N';
constexpr uint8_t ZLIB = 'Z';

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

ReadResult PackedFile::TakeHeader(LargeVector<uint8_t>& start) {
    const auto read = [&](uint32_t bytes) {
        start.resize(bytes);
        return this->m_file->ReadAt(this->m_at, start);
    };

    if (this->m_packedSize < LEAST_HEADER) {
        return ReadResult::Damaged;
    }

    if (const ReadResult first = read(this->m_packedSize <= ONE_READ ? this->m_packedSize : FIRST_READ); first != ReadResult::Read) {
        return first;
    }

    const uint32_t header = HeaderSize(start);

    if (!header || header > this->m_packedSize) {
        return ReadResult::Damaged;
    }

    if (header > start.size()) {
        if (const ReadResult whole = read(header); whole != ReadResult::Read) {
            return whole;
        }
    }

    LargeVector<Block> blocks;

    if (!ReadBlockTable(Bytes(start).first(header), this->m_key, blocks)) {
        return ReadResult::Damaged;
    }

    // What the header says of the whole is what the lists say.
    if (const Block& last = blocks.back(); last.from + static_cast<uint64_t>(last.packedSize) != this->m_packedSize || last.to + static_cast<uint64_t>(last.size) != this->m_size) {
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
        const ReadResult result = this->ReadBlocks(at, out);

        if (result != ReadResult::Damaged) {
            return result;
        }

        if (const ReadResult renewed = this->m_file->Renew(); renewed != ReadResult::Read) {
            return renewed;
        }

        this->m_blocks.clear();
        this->m_keptBlock = SIZE_MAX;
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

                result = this->m_file->ReadAt(this->m_at + bytesAt, bytes);

                if (result != ReadResult::Read) {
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
