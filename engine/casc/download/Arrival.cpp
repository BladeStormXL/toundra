#include "engine/casc/download/Arrival.h"
#include <algorithm>
#include "engine/casc/Lists.h"

namespace Casc {

namespace {

/// The checked bytes of a large piece are written this many at a time, a smaller one all at once.
constexpr size_t ONE_WRITE = 1 << 20;
/// The sizes a config, an index and a list of a build stay below, as where they are read (Catalogue.cpp).
constexpr uint64_t MOST_CONFIG = 16 << 20;
constexpr uint64_t MOST_INDEX = 256 << 20;
constexpr uint64_t MOST_LIST = 384 << 20;
/// Of a stored file of 1 GB in blocks of 1 KB.
constexpr uint32_t MOST_HEADER = 32 << 20;

bool IsWhole(const PieceId& id, Bytes bytes) {
    if (id.kind == SourceKind::Config) {
        return Key::Of(bytes) == id.key;
    }

    LargeVector<IndexEntry> entries;
    bool isAlone = false;
    std::string error;
    return ReadIndex(bytes, id.key, entries, isAlone, error);
}

/// The blocks of a piece that is in the store, from its own header.
bool ReadHeader(const Piece& piece, LargeVector<Block>& blocks, uint32_t& size) {
    LargeVector<uint8_t> header(HEADER_START);

    if (!PieceStore::Read(piece, 0, header)) {
        return false;
    }

    size = HeaderSize(header);

    if (!size || size > MOST_HEADER || size > piece.good) {
        return false;
    }

    header.resize(size);

    if (!PieceStore::Read(piece, 0, header) || !ReadBlockTable(header, piece.id.key, blocks)) {
        return false;
    }

    return blocks.back().from + static_cast<uint64_t>(blocks.back().packedSize) == piece.size;
}

} // namespace

uint64_t Arrival::MostOf(SourceKind kind) {
    return kind == SourceKind::Config ? MOST_CONFIG : kind == SourceKind::Index ? MOST_INDEX : MOST_LIST;
}

Arrival::Arrival(PieceStore& store, const PieceId& id, uint32_t size) : m_store(store), m_id(id), m_size(size) {
    if (id.kind == SourceKind::Data) {
        try {
            this->GoOn();
        } catch (const std::bad_alloc&) {
            // It starts at its beginning.
        }
    }
}

void Arrival::GoOn() {
    Piece* const piece = this->m_store.GoOn(this->m_id);
    uint32_t header = 0;

    if (!piece || (this->m_size && piece->size != this->m_size)) {
        return;
    }

    LargeVector<Block> blocks;

    if (!ReadHeader(*piece, blocks, header)) {
        return;
    }

    const auto next = std::ranges::find(blocks, piece->good.load(), &Block::from);

    // The good bytes end where a block does. Anything else is not of this store: the piece comes again, elsewhere.
    if (next == blocks.end()) {
        return;
    }

    this->m_next = static_cast<size_t>(next - blocks.begin());
    this->m_blocks = std::move(blocks);
    this->m_piece = piece;
    this->m_size = piece->size;
    this->m_from = piece->good;
}

void Arrival::Forget() {
    this->m_bytes.clear();
    this->m_checked = 0;

    if (!this->m_from) {
        this->m_blocks.clear();
        this->m_next = 0;
        return;
    }

    while (this->m_next && this->m_blocks[this->m_next - 1].from >= this->m_from) {
        this->m_next--;
    }
}

void Arrival::Restart() {
    if (!this->m_from) {
        this->Forget();
    }
}

void Arrival::Leave() {
    this->m_piece = nullptr;
    this->m_from = 0;
    this->Forget();
}

ArrivalState Arrival::Take(Bytes bytes) {
    ArrivalState state = ArrivalState::More;

    try {
        if (!Fits(this->m_size ? this->m_size : MostOf(this->m_id.kind), this->GetNext(), bytes.size())) {
            state = ArrivalState::Wrong;
        } else {
            this->m_bytes.insert(this->m_bytes.end(), bytes.begin(), bytes.end());
            state = this->m_id.kind == SourceKind::Data ? this->TakeBlocks() : ArrivalState::More;

            // All of it is here, and it asks for more: it is shorter than any stored file.
            if (state == ArrivalState::More && this->m_size && this->GetNext() == this->m_size) {
                state = ArrivalState::Wrong;
            }
        }
    } catch (const std::bad_alloc&) {
        state = ArrivalState::NoMemory;
    }

    if (state != ArrivalState::More && state != ArrivalState::Whole) {
        this->Forget();
    }

    return state;
}

ArrivalState Arrival::End() {
    ArrivalState state = ArrivalState::Wrong;

    try {
        if (this->m_id.kind != SourceKind::Data && !this->m_bytes.empty() && IsWhole(this->m_id, this->m_bytes)) {
            this->m_size = static_cast<uint32_t>(this->m_bytes.size());
            this->m_checked = this->m_bytes.size();
            state = this->Write();
        }
    } catch (const std::bad_alloc&) {
        state = ArrivalState::NoMemory;
    }

    if (state != ArrivalState::Whole) {
        this->m_size = this->m_id.kind == SourceKind::Data ? this->m_size : 0;
        this->Forget();
    }

    return state;
}

void Arrival::Keep() {
    if (this->m_size > ONE_WRITE && this->m_checked) {
        this->Write();
    }
}

ArrivalState Arrival::TakeHeader() {
    if (this->m_bytes.size() < HEADER_START) {
        return ArrivalState::More;
    }

    const uint32_t header = HeaderSize(this->m_bytes);

    if (!header || header > MOST_HEADER || (this->m_size && header > this->m_size)) {
        return ArrivalState::Wrong;
    }

    if (this->m_bytes.size() < header) {
        return ArrivalState::More;
    }

    if (!ReadBlockTable(Bytes(this->m_bytes).first(header), this->m_id.key, this->m_blocks)) {
        return ArrivalState::Wrong;
    }

    const uint64_t size = this->m_blocks.back().from + static_cast<uint64_t>(this->m_blocks.back().packedSize);

    // Bytes after the last block are of no piece.
    if (size > MOST_STORED || (this->m_size ? size != this->m_size : size > MOST_LIST || this->m_bytes.size() > size)) {
        return ArrivalState::Wrong;
    }

    this->m_size = static_cast<uint32_t>(size);
    this->m_checked = header;
    return ArrivalState::More;
}

ArrivalState Arrival::TakeBlocks() {
    if (this->m_blocks.empty()) {
        if (const ArrivalState header = this->TakeHeader(); header != ArrivalState::More || this->m_blocks.empty()) {
            return header;
        }
    }

    for (; this->m_next < this->m_blocks.size(); this->m_next++) {
        const Block& block = this->m_blocks[this->m_next];

        if (this->m_bytes.size() - this->m_checked < block.packedSize) {
            break;
        }

        if (Key::Of(Bytes(this->m_bytes).subspan(this->m_checked, block.packedSize)) != block.check) {
            return ArrivalState::Wrong;
        }

        this->m_checked += block.packedSize;
    }

    return this->m_checked >= ONE_WRITE || this->m_next == this->m_blocks.size() ? this->Write() : ArrivalState::More;
}

ArrivalState Arrival::Write() {
    if (!this->m_piece) {
        this->m_piece = this->m_store.Reserve(this->m_id, this->m_size);
    }

    if (!this->m_piece || !this->m_store.Add(*this->m_piece, Bytes(this->m_bytes).first(this->m_checked))) {
        return this->m_store.GetRoom() < this->m_size - this->m_from ? ArrivalState::NoRoom : ArrivalState::NotWritten;
    }

    this->m_from += this->m_checked;
    this->m_bytes.erase(this->m_bytes.begin(), this->m_bytes.begin() + static_cast<ptrdiff_t>(this->m_checked));
    this->m_checked = 0;
    return this->m_from == this->m_size ? ArrivalState::Whole : ArrivalState::More;
}

bool IsSound(const Piece& piece) {
    const uint32_t good = piece.good;

    try {
        LargeVector<uint8_t> bytes;

        if (piece.id.kind != SourceKind::Data) {
            bytes.resize(good);
            return PieceStore::Read(piece, 0, bytes) && IsWhole(piece.id, bytes);
        }

        LargeVector<Block> blocks;
        uint32_t header = 0;

        if (!ReadHeader(piece, blocks, header)) {
            return false;
        }

        for (const Block& block : blocks) {
            if (!Fits(good, block.from, block.packedSize)) {
                break;
            }

            bytes.resize(block.packedSize);

            if (!PieceStore::Read(piece, block.from, bytes) || Key::Of(bytes) != block.check) {
                return false;
            }
        }

        return true;
    } catch (const std::bad_alloc&) {
        // Not known: it is not dropped for that.
        return true;
    }
}

} // namespace Casc
