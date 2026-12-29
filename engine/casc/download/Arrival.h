#pragma once

#include <cstdint>
#include "engine/casc/BlockTable.h"
#include "engine/casc/LargeVector.h"
#include "engine/casc/download/PieceStore.h"

namespace Casc {

enum class ArrivalState : uint8_t {
    More, ///< all is right so far
    Whole, ///< it is in the store
    Wrong, ///< the bytes are not those of the piece
    NoRoom, ///< the store has less room than the rest of the piece takes
    NotWritten, ///< the disk does not take them
    NoMemory,
};

/**
 * Takes the bytes of one piece in their order, and gives the store those that were checked: a stored file block by block, a config or an index
 * as a whole. What it holds in memory is what arrived and was not checked yet, never what a server says is to come.
 */
class Arrival {
    public:
    /// A stored file that is here in part goes on from there. @param size  0 when it is not known: the piece itself tells it, or its end
    Arrival(PieceStore& store, const PieceId& id, uint32_t size);

    /// The first byte that is still to come.
    uint64_t GetNext() const { return this->m_from + this->m_bytes.size(); }
    /// 0 while it is not known.
    uint32_t GetSize() const { return this->m_size; }
    /// What the store has of it.
    uint64_t GetWritten() const { return this->m_from; }
    /// What it has in memory.
    uint64_t GetHeld() const { return this->m_bytes.size(); }
    /// Whether what it goes on with was found damaged on the disk meanwhile.
    bool IsDropped() const { return this->m_piece && this->m_piece->isDropped; }

    /// After anything but More and Whole it stands at the last good block again, or at the start.
    ArrivalState Take(Bytes bytes);
    /// Nothing follows: for a piece that does not know its size.
    ArrivalState End();
    /// Puts the checked blocks of a large piece in the store, for when the rest does not come now.
    void Keep();
    /// From the first byte again, for a server that gives no part of it.
    void Restart();
    /// From the first byte again, in another place of the store.
    void Leave();

    /// The most that may come of a piece whose size is not known.
    static uint64_t MostOf(SourceKind kind);

    private:
    PieceStore& m_store;
    PieceId m_id;
    uint32_t m_size;
    /// Null while nothing of it is written.
    Piece* m_piece = nullptr;
    /// Where m_bytes starts in the piece: all before is written.
    uint64_t m_from = 0;
    LargeVector<uint8_t> m_bytes;
    /// How many of m_bytes are checked.
    size_t m_checked = 0;
    LargeVector<Block> m_blocks;
    /// The first block that is not checked.
    size_t m_next = 0;

    void Forget();
    ArrivalState TakeHeader();
    ArrivalState TakeBlocks();
    ArrivalState Write();
    void GoOn();
};

/// Whether the good bytes of a piece on the disk are still those that were written.
bool IsSound(const Piece& piece);

} // namespace Casc
