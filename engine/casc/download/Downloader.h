#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "engine/casc/download/Arrival.h"
#include "engine/casc/download/FileGroup.h"
#include "engine/casc/download/Http.h"
#include "engine/casc/download/PieceStore.h"

namespace Casc {

/** Where the files of a storage are. */
struct ServerPlace {
    std::vector<ServerAddress> servers;
    std::string path; ///< below each of them
    uint32_t connections = 4; ///< the most at once
    Key config; ///< one that every server has: asked for to know whether they answer

    bool operator==(const ServerPlace&) const = default;
};

enum class DownloadState : uint8_t {
    Online,
    Unreachable, ///< the servers are silent: it goes on by itself when one answers
    DiskFull, ///< it goes on by itself when there is room; what is small enough for the room there is may still come
    Stopped,
};

/** How it goes, for the player. */
struct DownloadStatus {
    DownloadState state;
    uint64_t bytesReceived; ///< since the start
    uint64_t bytesPerSecond; ///< over the last seconds
};

struct DownloadOptions {
    /// A server that sends less than 16 KB in this time is taken for silent, and its question is asked again.
    std::chrono::milliseconds quiet = std::chrono::seconds(15);
    /// After this time without anything from any server nobody waits any more, until one answers.
    std::chrono::milliseconds patience = std::chrono::seconds(20);
    /// Bytes in memory that wait for the rest of their block or their list. Above it one connection at a time goes on.
    uint64_t mostHeld = 256ull << 20;
};

/** What other threads ask of the one that downloads. */
class DownloadInbox {
    public:
    explicit DownloadInbox(std::shared_ptr<Mailbox> mailbox) : m_mailbox(std::move(mailbox)) {}

    void Start(const std::shared_ptr<FileGroup>& group);
    void Cancel(const std::shared_ptr<FileGroup>& group);
    void Drop(const Piece& piece);
    void Wake() { this->m_mailbox->Wake(); }

    private:
    friend class Downloader;

    struct Message {
        std::shared_ptr<FileGroup> started;
        std::shared_ptr<FileGroup> cancelled;
        const Piece* dropped = nullptr;
    };

    std::shared_ptr<Mailbox> m_mailbox;
    std::mutex m_lock;
    std::vector<Message> m_messages;
    /// Nobody reads it any more.
    bool m_isClosed = false;

    void Post(Message message);
};

/**
 * Brings pieces from the servers into the store. One thread of its own does all of it: it chooses what comes next, takes what the servers send,
 * checks and writes it. It never waits for a server; the others wait for it, in a FileGroup.
 *
 * Neighbours in an archive come with one question. A piece several groups want comes once. What is cut goes on where it was; what is wrong is
 * asked for again a few times, then fails.
 */
class Downloader {
    public:
    /// Pieces are told by their groups; the store is written by nobody else from here on.
    Downloader(HttpSession& session, PieceStore& store, ServerPlace place, DownloadOptions options);
    /// Ends every group at once, and what is on its way.
    ~Downloader();
    Downloader(const Downloader&) = delete;
    Downloader& operator=(const Downloader&) = delete;

    const std::shared_ptr<DownloadInbox>& GetInbox() const { return this->m_inbox; }
    const ServerPlace& GetPlace() const { return this->m_place; }
    void Stop();

    /// Bytes for each second, 0 for no limit. Counts from now on, for what is on its way too.
    void SetLimit(uint64_t bytesPerSecond);
    DownloadStatus GetStatus() const;
    /// The last thing that went wrong, for people; empty when nothing did.
    std::string GetTrouble() const;

    private:
    /** A piece on its way, or waiting for its turn after a cut. */
    struct Want;
    /** An exchange, and the pieces its bytes are of. */
    struct Transfer;
    enum class Trouble : uint8_t { Server, NotThere, Wrong };

    HttpSession& m_session;
    PieceStore& m_store;
    const ServerPlace m_place;
    const DownloadOptions m_options;
    std::shared_ptr<Mailbox> m_mailbox;
    std::shared_ptr<DownloadInbox> m_inbox;
    std::atomic<uint64_t> m_limit = 0;
    std::atomic<DownloadState> m_state = DownloadState::Online;
    /// Some pieces wait for more room than there is.
    std::atomic<bool> m_isShort = false;
    std::atomic<uint64_t> m_received = 0;
    std::atomic<uint64_t> m_speed = 0;
    mutable std::mutex m_troubleLock;
    std::string m_trouble;

    // All that follows is of the thread.

    std::vector<std::shared_ptr<FileGroup>> m_groups;
    std::map<PieceId, std::unique_ptr<Want>> m_wants;
    std::vector<std::unique_ptr<Transfer>> m_transfers;
    /// What came last at the right time: of the server, and of the disk.
    Clock::time_point m_lastProgress;
    /// One more each time something came.
    uint64_t m_progress = 0;
    size_t m_server = 0;
    uint32_t m_failures = 0;
    Clock::time_point m_nextStart;
    uint32_t m_fullTimes = 0;
    /// The room of the store, and when it was looked at.
    uint64_t m_room = 0;
    Clock::time_point m_roomTime = {};
    /// What the limit still allows, and since when it was counted.
    double m_allowance = 0;
    Clock::time_point m_allowanceTime;
    Clock::time_point m_speedTime;
    uint64_t m_speedReceived = 0;
    /// Of one connection, in bytes for each second; 0 until it is known.
    double m_rate = 0;

    /// It starts when all else is there.
    std::jthread m_thread;
    std::once_flag m_stopped;

    void Run(const std::stop_token& stop);
    void Close();
    void TakeMessages();
    void TakeEvent(const HttpEvent& event);
    Clock::time_point GetNextTime(Clock::time_point now) const;

    // The queue.
    bool StartNext(Clock::time_point now);
    bool IsReady(const Want& want, Clock::time_point now) const;
    /// For what is not written of it. True when nobody knows its size.
    bool HasRoom(const Want& want) const;
    void LookAtRoom(Clock::time_point now);
    static Priority PriorityOf(const Want& want);
    static Priority PriorityOf(const Transfer& transfer);
    /// The one to ask for a piece: another than the one that failed last, when there is one.
    size_t ServerFor(const Want& want) const;
    /// Puts the next pieces of a group in a transfer that has none, as many as one question may bring.
    void Gather(Transfer& transfer, const std::shared_ptr<FileGroup>& group);
    /// The same with a piece that was cut, and its neighbours that were too.
    void GatherAgain(Transfer& transfer, Want& first, Clock::time_point now);
    /// False when it does not go with those that are in it.
    bool AddTo(Transfer& transfer, Want& want) const;
    void Begin(std::unique_ptr<Transfer> transfer, Clock::time_point now);
    void StartProbe(Clock::time_point now);
    uint64_t GetBatch() const;
    /// Tells the groups of a piece how much of it came.
    static void Credit(Want& want, uint64_t bytes);
    static void Detach(Want& want);
    void EndWant(Want& want, bool isHere);
    /// It comes once the store has room for it. A thread does not wait for that: its group fails, and a piece no other group wants is gone.
    void Park(Want& want);
    /// What of it is on the disk is damaged.
    void StartAgain(Want& want);
    void EndPieceOf(const std::shared_ptr<FileGroup>& group, bool isHere);
    void EndGroup(const std::shared_ptr<FileGroup>& group, GroupState state);
    void LeaveGroup(const std::shared_ptr<FileGroup>& group);
    void FailGroup(const std::shared_ptr<FileGroup>& group);
    void FailAwaited();

    // A transfer.
    std::string PathOf(const Transfer& transfer) const;
    void ReadOn(Clock::time_point now);
    /// The only one that may go on while too much is held in memory; null when all may.
    const Transfer* FindOnly() const;
    /// Ends the groups that got more than they may.
    void CountReceived(const Want& want, uint32_t count);
    void TakeAnswer(Transfer& transfer);
    void TakeBytes(Transfer& transfer, uint32_t count);
    void Deliver(Transfer& transfer, Bytes bytes);
    void TakeState(Transfer& transfer, Want& want, ArrivalState state);
    /// Closes its connection when it is not at its end. It is gone from the list with the next turn of the thread.
    void EndTransfer(Transfer& transfer);
    void Fail(Transfer& transfer, Trouble trouble, const std::string& reason);
    /// The server is at fault, not one piece: all wait a moment.
    void Pause(Clock::time_point now);
    /// It failed for longer than one is patient. Not left to the next try, which may be half a minute away.
    void LookIfUnreachable(Clock::time_point now);
    void FailWant(Want& want, Trouble trouble, size_t server, Clock::time_point now);
    void WatchQuiet(Clock::time_point now);
    /// The thread itself was held up: that is no silence of the servers.
    void Excuse(Clock::duration time);
    void MakeProgress();
    void TakeDiskFull();
    void SetTrouble(const std::string& reason);
    void CountSpeed(Clock::time_point now);
};

} // namespace Casc
