#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include "engine/casc/LargeVector.h"
#include "engine/casc/download/PieceStore.h"

namespace Casc {

struct CleaningOptions {
    /// The first moments of a game read the most.
    std::chrono::milliseconds after = std::chrono::minutes(10);
    /// How long nothing was read from the store before a part is copied.
    std::chrono::milliseconds quiet = std::chrono::seconds(2);
    /// Between two parts, of 1 MB each.
    std::chrono::milliseconds pause = std::chrono::milliseconds(200);
    /// What there has to be to win, in all.
    uint64_t least = 16 << 20;
};

/// @param emptied  the bytes that leave the disk at the next start
/// @param reason   why it stopped before its end; empty when it did not
using CleaningEnd = std::function<void(uint64_t emptied, const std::string& reason)>;

/// What the folder of each server says of its present build, by the name of the folder.
using ServerBuilds = std::map<std::string, std::string>;

/// False when one of them does not say it.
bool ReadBuilds(const std::filesystem::path& servers, ServerBuilds& builds);

/** The pieces that the present builds of all the servers of a store name: their files, for every language, and their lists. */
struct LivingPieces {
    LargeVector<PieceId> pieces; ///< sorted
    std::filesystem::path servers;
    ServerBuilds builds;
    CleaningOptions options;
    CleaningEnd end;

    bool Has(const PieceId& id) const;
};

/**
 * Fills the pieces and the builds from the lists that are in the store; nothing is asked for. False with the reason when not all of them are there
 * and right. std::bad_alloc when memory lacks.
 *
 * @param goesOn  asked from time to time
 */
bool FindLiving(const PieceStore& store, LivingPieces& living, const std::function<bool()>& goesOn, std::string& reason);

/**
 * Gives back the room of pieces that no server names any more.
 *
 * Data files only grow, so one is emptied: its living pieces are copied to a file with a higher number, and once the disk has them and an index
 * names them, a last record says that the old file is to go, and which files have to be whole for that. The next start of the store deletes it,
 * before it reads anything (see PieceStore::Open): until then all that was found in it is read from it. A stop at any moment leaves each living
 * piece in one place at least.
 *
 * It is for the thread that writes in the store, a small part at a time, while that thread has nothing else to do.
 */
class StoreCleaner {
    public:
    explicit StoreCleaner(PieceStore& store) : m_store(store) {}

    void Start(std::shared_ptr<const LivingPieces> living) { this->m_living = std::move(living); }
    /// Copies a part when it is time for one and nothing was read of late.
    void GoOn(std::chrono::steady_clock::time_point now);
    std::chrono::steady_clock::time_point GetNextTime() const { return this->m_living ? this->m_next : std::chrono::steady_clock::time_point::max(); }

    private:
    PieceStore& m_store;
    /// Null while there is nothing to do.
    std::shared_ptr<const LivingPieces> m_living;
    std::chrono::steady_clock::time_point m_next;
    bool m_isCounted = false;
    /// The files worth it, the emptiest first, and the bytes that live in each.
    std::deque<std::pair<StoreFile*, uint64_t>> m_waiting;
    std::set<const StoreFile*> m_chosen;
    /// Of the living pieces of all files that were begun: they take room twice until the next start.
    uint64_t m_copied = 0;
    uint64_t m_emptied = 0;

    /// The file that is being emptied; null between two.
    StoreFile* m_from = nullptr;
    /// The piece of the store that is looked at.
    size_t m_at = 0;
    /// Its copy, which nobody finds before it is whole; null when it is not begun.
    Piece* m_copy = nullptr;
    uint32_t m_good = 0;
    uint32_t m_done = 0;

    void End(const std::string& reason);
    void Step();
    bool Lives(const Piece& piece) const;
    /// False when there is not enough to win.
    bool Count();
    /// False when there is none left.
    bool TakeNext();
    /// Has new pieces go to a file with a higher number than this one. False when there is none.
    bool TakeTarget(const StoreFile& from);
    /// False when all that lives in the file is copied.
    bool CopyPart();
    void Retire();
};

} // namespace Casc
