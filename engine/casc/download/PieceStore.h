#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <vector>
#include "engine/casc/DiskHandle.h"
#include "engine/casc/LargeVector.h"
#include "engine/casc/download/PieceTable.h"
#include "engine/casc/download/StoreGuard.h"

namespace Casc {

struct StoreOptions {
    std::filesystem::path folder;
    /// What is left free on the disk for everything else.
    uint64_t keepFree = 512ull << 20;
    /// A data file this large takes no new piece.
    uint64_t fileSize = 1ull << 30;
    /// The free bytes of the disk, for a test; empty: the disk is asked.
    std::function<uint64_t()> freeSpace;
};

/**
 * One line of an index: that the first `good` bytes of a piece are in a data file, or that they are no longer to be used. A client that does not
 * know a kind passes over it.
 *
 * Those of the kind RETIRED say that nothing in the data file is needed any more, as long as other files are whole: one line for each of those,
 * all together. `size` is its number, and `good` how many lines there are, above 16 bits for which one it is.
 */
struct StoreRecord {
    static constexpr uint32_t RETIRED = 16;

    Key key;
    uint64_t at;
    uint32_t size;
    uint32_t good; ///< 0: what is there is damaged
    uint32_t file; ///< the number of the data file
    uint32_t kind;
    uint64_t check; ///< of all that is before

    uint64_t GetCheck() const;
    /// Whether it is as it was written.
    bool IsRight() const { return this->check == this->GetCheck(); }
    bool IsPiece() const { return this->kind <= static_cast<uint32_t>(SourceKind::Index); }
    bool IsDrop() const { return this->IsPiece() && !this->good; }
    /// It holds for the index as it is: one that has grown since, or another one with the number, does not go.
    static std::vector<StoreRecord> RetiredOf(uint32_t file, Bytes index, const std::set<uint32_t>& keepers);
};
static_assert(sizeof(StoreRecord) == 48);

/** A data file and its index. */
class StoreFile {
    public:
    uint32_t number = 0;
    /// Any thread reads it.
    DiskHandle data;

    // What follows is for the one thread that writes.

    /// Open while no other process may write in the two files.
    DiskHandle dataWriter;
    DiskHandle indexWriter;
    uint64_t end = 0; ///< of what its pieces take, with the part of them that is still to come
    uint64_t indexEnd = 0;
    /// Where its index ended when it was read, and when it was held: another process may have written between the two.
    uint64_t indexRead = 0;
    uint64_t heldAt = 0;
    /// Its index says something this client does not know.
    bool hasOthers = false;
    /// Written in the data file, and named in the index once the disk has them.
    std::vector<StoreRecord> unnamed;
};

/**
 * The pieces of all the servers of a player, as they were received, in files that only grow. One goes as a whole: see StoreCleaner.
 *
 * Each data file has an index of its own, and one process at a time writes in the two: a second client in the same folder takes others, and reads
 * these. The index names bytes once they are checked, written and flushed, so whatever stops the computer, what it names is there. Bytes it
 * does not name are cut off at the next start.
 *
 * Any thread finds and reads pieces, without a lock. All that writes is for one thread.
 */
class PieceStore {
    public:
    explicit PieceStore(StoreOptions options);
    ~PieceStore();
    PieceStore(const PieceStore&) = delete;
    PieceStore& operator=(const PieceStore&) = delete;

    /// Deletes the files that were retired, and reads the indexes of the others. A folder that is not there yet is an empty store. False with
    /// the reason.
    bool Open(std::string& error);
    /// The bytes of the files Open deleted.
    uint64_t GetGivenBack() const { return this->m_givenBack; }

    /// Whether a file of its folder has a name of the store's: the folder may hold others, which it leaves alone.
    static bool IsOwnFile(const std::filesystem::path& path);

    /// Null when nothing of the piece is here.
    const Piece* Find(const PieceId& id) const { return this->m_table.Find(id); }
    bool IsWhole(const PieceId& id) const {
        const Piece* const piece = this->Find(id);
        return piece && piece->good.load(std::memory_order_acquire) == piece->size;
    }
    /// A part of its good bytes. False when the disk does not give them.
    static bool Read(const Piece& piece, uint64_t at, std::span<uint8_t> out);
    /// Told by who reads for the game. Any thread.
    void NoteRead() const {
        // Looked at first: many threads read.
        if (!this->m_wasRead.load(std::memory_order_relaxed)) {
            this->m_wasRead.store(true, std::memory_order_relaxed);
        }
    }
    /// Since the last time this was asked.
    bool WasRead() { return this->m_wasRead.exchange(false, std::memory_order_relaxed); }
    /// Nothing is written any more: another client may clean the store, though this one still reads. Any thread.
    void Leave() { this->m_guard.Leave(); }
    /// The free room the store may use.
    uint64_t GetRoom() const;

    /// A piece none of whose bytes is there yet; nobody finds it before Add. Null when there is no room for it, or no file to write in.
    Piece* Reserve(const PieceId& id, uint32_t size);
    /// A piece that is here in part, to go on with it. Null when another process may be writing it, or it is damaged.
    Piece* GoOn(const PieceId& id);
    /// Writes checked bytes after the good ones. False when the disk does not take them: the good ones stay.
    bool Add(Piece& piece, Bytes bytes);
    /// Its bytes are damaged: it is no longer here. Told in the index with the next Settle.
    void Drop(const Piece& piece);

    /// Whether some written bytes are not named yet.
    bool IsSettled() const { return !this->m_unsettledBytes && !this->m_hasDrops; }
    /// When, or after how many bytes, they should be.
    std::chrono::steady_clock::time_point GetSettleTime() const { return this->m_settleTime; }
    /// Has the disk take what was written, and names it. False when it does not: tried again with the next one.
    bool Settle();

    private:
    friend class StoreCleaner;

    StoreOptions m_options;
    StoreGuard m_guard;
    mutable std::atomic<bool> m_wasRead = false;
    uint64_t m_givenBack = 0;
    PieceTable m_table;
    std::deque<Piece> m_pieces;
    std::vector<std::unique_ptr<StoreFile>> m_files;
    /// The one new pieces go to; null until the first one.
    StoreFile* m_current = nullptr;
    uint64_t m_unsettledBytes = 0;
    bool m_hasDrops = false;
    std::chrono::steady_clock::time_point m_settleTime;

    std::filesystem::path PathOfFile(uint32_t number, const char* extension) const;
    /// Whether something is written in the index of this number.
    bool HasIndex(uint32_t number) const;
    /// Those nobody has open. One that stays is a file as any other.
    void DeleteRetired();
    /// Whether a data file is there as far as its index names pieces in it.
    bool IsReached(uint32_t number, Bytes index) const;
    void DeletePair(uint32_t number, const Key& index);
    /// @param data  the data file when it is open for that already
    bool Hold(StoreFile& file, DiskHandle data = {}) const;
    /// Adds what an index says and its data file can hold. False when the disk does not give it.
    bool ReadIndex(StoreFile& file, LargeVector<StoreRecord>& records) const;
    void TakeRecord(const StoreFile& file, const StoreRecord& record);
    StoreFile* FileFor(uint32_t size);
    StoreFile* MakeFile();
    void Name(StoreFile& file, const Piece& piece, uint32_t good);
    StoreFile& OwnerOf(const Piece& piece) const;
    /// Bytes of a piece nobody knows of yet. False when the disk does not take them.
    bool Write(const Piece& piece, uint32_t at, Bytes bytes);
    /// The first `good` bytes of a piece are written: it is found from now on.
    void Publish(Piece& piece, uint32_t good);
};

} // namespace Casc
