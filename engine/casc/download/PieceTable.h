#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>
#include "engine/casc/Source.h"

namespace Casc {

class StoreFile;

/** A file of a server by its key. An archive and its index have the same one. */
struct PieceId {
    SourceKind kind;
    Key key;

    auto operator<=>(const PieceId&) const = default;
};

struct PieceIdHash {
    using is_avalanching = void;
    uint64_t operator()(const PieceId& id) const noexcept { return KeyHash()(id.key) ^ static_cast<uint64_t>(id.kind); }
};

/** A piece on the disk. It is there as long as the store: what changes in it is safe to read at any time. */
struct Piece {
    PieceId id;
    uint32_t size; ///< of the whole
    uint64_t at; ///< in the data file
    const StoreFile* file;
    /// How many of its first bytes are written, all of them checked before.
    std::atomic<uint32_t> good = 0;
    /// Its bytes on the disk were found damaged.
    mutable std::atomic<bool> isDropped = false;
};

/** Finds the pieces that are here. One thread puts them in, any thread asks, without a lock and without waiting for the other. */
class PieceTable {
    public:
    PieceTable();
    /// Null when nothing of the piece is here.
    const Piece* Find(const PieceId& id) const;
    /// In the place of another with the same name. The piece outlives the table.
    void Put(const Piece& piece);

    private:
    struct Slots {
        size_t mask;
        std::vector<std::atomic<const Piece*>> pieces;

        explicit Slots(size_t count) : mask(count - 1), pieces(count) {}
    };

    /// The one in use, the last of `m_all`.
    std::atomic<const Slots*> m_slots;
    /// A smaller one stays, since a thread may be in it: all of them together are smaller than the last.
    std::vector<std::unique_ptr<Slots>> m_all;
    size_t m_count = 0;

    static void PutIn(Slots& slots, const Piece& piece, size_t& count);
    void Grow();
};

} // namespace Casc
