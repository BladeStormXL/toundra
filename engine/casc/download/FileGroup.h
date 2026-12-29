#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string_view>
#include <vector>
#include "engine/casc/Storage.h"
#include "engine/casc/download/PieceStore.h"

namespace Casc {

class Downloader;
class DownloadInbox;
class FileGroup;
class PieceQueue;

/** Which files come first. What is around the player comes in the order one needs it: the ground, the buildings on it, then the models. */
enum class Priority : uint8_t {
    Now, ///< wanted at once, as the interface; of these, what a thread waits for goes first and finds a free connection
    NearGround,
    NearBuildings,
    NearModels,
    Soon, ///< what has no place in the world, or was just asked for
    GroundSoon,
    BuildingsSoon,
    ModelsSoon,
    Ahead, ///< likely to be wanted, but not yet
    Rest,
};

/** A piece and where a server has it. */
struct WantedPiece {
    PieceId id;
    uint32_t size; ///< 0 when only the piece tells it
    Key archive; ///< the file that holds it: itself for one that stands alone
    uint32_t offset;
};

/** Files of a storage to ask for together, by name or by number. */
class FileList {
    public:
    /// @param language  of the files; the storage outlives the list
    FileList(const Storage& storage, uint32_t language) : m_storage(storage), m_language(language) {}

    // False when the storage does not know it.
    bool AddName(std::string_view name);
    bool AddNumber(uint32_t number);
    void Add(const CatalogueEntry& entry);

    const std::vector<WantedPiece>& Get() const { return this->m_pieces; }

    private:
    const Storage& m_storage;
    uint32_t m_language;
    std::vector<WantedPiece> m_pieces;
};

enum class GroupState : uint8_t {
    Planned, ///< its size is known, nothing was asked for
    Coming,
    Here, ///< all of it
    Failed, ///< some of it could not be had
    Cancelled,
};

/// Called once, when a group has ended: by the thread that downloads, which holds the others up as long as it runs, or by the one that starts
/// a group when it had ended before or the source is stopped. It waits for no file and no group, and does not end the source.
using GroupEnd = std::function<void(const FileGroup& group)>;

/**
 * Files asked for together. Any thread asks how far it is, without a lock on anything else. It lives as long as somebody holds it, and goes
 * on without: only Cancel ends it before its time.
 */
class FileGroup : public std::enable_shared_from_this<FileGroup> {
    public:
    /// Leaves out what the store has.
    FileGroup(std::vector<WantedPiece> pieces, const PieceStore& store, std::shared_ptr<DownloadInbox> inbox);

    /// What was not here when it was planned, each piece once: the most it brings.
    uint64_t GetBytes() const { return this->m_bytes; }
    uint32_t GetPieces() const { return static_cast<uint32_t>(this->m_missing.size()); }
    uint64_t GetBytesDone() const { return std::min(this->m_bytesDone.load(std::memory_order_relaxed), this->m_bytes); }
    /// Those that could not be had.
    uint32_t GetFailed() const { return this->m_failed.load(std::memory_order_relaxed); }
    /// Those of them no server has: to ask again changes nothing.
    uint32_t GetAbsent() const { return this->m_absent.load(std::memory_order_relaxed); }
    GroupState GetState() const { return this->m_state.load(std::memory_order_acquire); }
    bool HasEnded() const { return this->GetState() >= GroupState::Here; }

    /// Changes at any time.
    void SetPriority(Priority priority);
    /// What came stays. What is on its way for nobody else is cut at once.
    void Cancel();
    /// Until it has ended, and its GroupEnd has returned. While no server answers it goes on waiting for one: Cancel, or the end of the
    /// source, ends it then.
    void Wait();

    private:
    friend class Downloader;
    friend class DownloadInbox;
    friend class PieceQueue;
    friend class ServerSource;

    /// In the order of the archives and of the places in them.
    std::vector<WantedPiece> m_missing;
    uint64_t m_bytes = 0;
    std::shared_ptr<DownloadInbox> m_inbox;
    std::atomic<Priority> m_priority = Priority::Rest;
    /// A thread waits in it: it fails when the server is silent too long, or the disk is full.
    bool m_isAwaited = false;
    std::atomic<GroupState> m_state = GroupState::Planned;
    std::atomic<uint64_t> m_bytesDone = 0;
    std::atomic<uint32_t> m_failed = 0;
    std::atomic<uint32_t> m_absent = 0;

    /// Of what follows.
    std::mutex m_lock;
    std::condition_variable m_changed;
    GroupEnd m_end;
    /// m_end was taken to be called: another one comes too late for it.
    bool m_isEnding = false;
    /// m_end has returned, and is gone.
    bool m_isTold = false;

    // Of the thread that downloads.

    /// How many pieces have not ended.
    size_t m_left;
    /// Of the PieceQueue: the first piece that waits in it, the first that is not in it yet, how many wait, and its place among the groups.
    size_t m_first = 0;
    size_t m_next = 0;
    uint32_t m_waiting = 0;
    Priority m_rank = Priority::Rest;
    uint64_t m_order = 0;
    /// Its next piece takes more than a small question.
    bool m_isLarge = false;
    /// Of files whose sizes nobody told: what came of them, right or wrong, and how much of it is too much.
    uint64_t m_received = 0;
    uint64_t m_mostReceived = UINT64_MAX;

    /// Until `isEnough` says so or it has ended, or until `goesOn`, which may be empty and is asked again and again, says no.
    void WaitUntil(const std::function<bool()>& isEnough, const std::function<bool()>& goesOn = {});
    void Tell();
    /// Calls it at once when the group has ended before.
    void SetEnd(GroupEnd end);
    void EndWith(GroupState state);
};

} // namespace Casc
