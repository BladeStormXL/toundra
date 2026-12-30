#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "engine/casc/Source.h"
#include "engine/casc/download/Downloader.h"

namespace Casc {

struct ServerOptions {
    /// As typed: "files.example.org". See ServerAddress::Parse.
    std::string address;
    std::string product;
    /// The one of all servers.
    StoreOptions store;
    DownloadOptions download;
    /// Asked again and again by each thread that waits for a stored file; when it says no, the thread goes on without the file. It may stop the
    /// source. Empty: they wait.
    std::function<bool()> goesOn;
};

/**
 * A storage on a web server, with what came of it kept on this computer.
 *
 * What is here is read as from a folder, without a lock and without the network. What is not comes when a thread reads it, and the thread
 * waits; or with a group of files, for who does not want to wait (Plan, Start). Without network the last build is used, with what is here.
 *
 * It is given to a Storage, which owns it: keep a reference to it, for all that a Storage does not know of.
 */
class ServerSource : public Source {
    public:
    explicit ServerSource(ServerOptions options);
    /// No thread may still read.
    ~ServerSource() override;

    // Of Source.
    bool ReadCurrent(Key& build, Key& cdn, std::string& error) override;
    std::unique_ptr<SourceFile> Open(SourceKind kind, const Key& key) const override;
    std::string Describe() const override;
    void Expect(SourceKind kind, std::span<const Key> keys) const override;
    std::unique_ptr<SourceFile> OpenStored(const StoredPlace& place, WhenAbsent absent) const override;
    bool IsHere(const StoredPlace& place) const override;
    void KeepCurrent() override;
    bool ReadLast(Key& build, Key& cdn) override;

    /// Where the catalogue of this server goes, in the folder of the store: for Storage::Open. Empty when the address is refused.
    std::string GetCataloguePath() const;
    /// Whether the server could not be asked which build is the current one, or it could not be had: the last one stands for it.
    bool IsLastBuild() const { return this->m_isLast; }

    // Once the storage is open.

    /// What of a list is not here, with its size. Nothing is asked for yet.
    std::shared_ptr<FileGroup> Plan(const FileList& files) const;
    /// @param end  told when the group has ended, at once when it was cancelled before; may be empty
    void Start(const std::shared_ptr<FileGroup>& group, Priority priority, GroupEnd end = {}) const;
    /// The bytes the store may still take, with room left for the player.
    uint64_t GetRoom() const { return this->m_store.GetRoom(); }
    /// Bytes for each second, 0 for no limit; at any time.
    void SetLimit(uint64_t bytesPerSecond);
    DownloadStatus GetStatus() const;
    std::string GetTrouble() const;

    /// Once: has the store give back the room of what no server names any more, later and slowly. Nothing is done when the present build of a
    /// server is not known for sure, nor when another client uses the store.
    void StartCleaning(const CleaningOptions& options, CleaningEnd end);
    /// The bytes that left the disk when the store was opened.
    uint64_t GetGivenBack() const { return this->m_store.GetGivenBack(); }

    /// Ends all that waits or is on its way, at once, for the end of the program or another address. Any thread. What is here is still read.
    void Stop();

    private:
    class StoredFile;
    struct Build;

    ServerOptions m_options;
    ServerAddress m_address;
    /// Why the address or the product is refused; empty when they are not.
    std::string m_refusal;
    std::unique_ptr<HttpSession> m_session;
    PieceStore m_store;
    bool m_isStoreOpen = false;
    std::unique_ptr<Build> m_build;
    bool m_isLast = false;
    std::atomic<uint64_t> m_limit = 0;

    /// Of the two that follow: Stop comes from any thread.
    mutable std::mutex m_lock;
    bool m_isStopped = false;
    /// What the thread in ReadCurrent sleeps on.
    std::shared_ptr<Mailbox> m_mailbox;
    /// There from the first build on.
    std::unique_ptr<Downloader> m_downloader;
    /// Those of builds that could not be had, stopped: somebody may still speak to them.
    std::vector<std::unique_ptr<Downloader>> m_former;
    /// Finds what lives in the store.
    std::jthread m_cleaning;

    std::filesystem::path GetFolder() const;
    bool OpenStore(std::string& error);
    bool IsStopped() const;
    /// A small text, on the calling thread.
    bool Fetch(const std::string& path, bool hasLast, std::string& text, std::string& error);
    /// @param isFinal  another try would end the same way
    bool FetchOnce(const std::string& path, bool hasLast, std::string& text, bool& isFinal, std::string& error);
    bool TakeServers(std::string_view cdns, Build& build, std::string& error) const;
    void StartDownloader(const ServerPlace& place);
    void Drop(const Piece& piece) const;
    /// For a thread that waits.
    std::shared_ptr<FileGroup> Ask(const WantedPiece& piece) const;
};

} // namespace Casc
