#include "engine/casc/download/ServerSource.h"
#include <algorithm>
#include <charconv>
#include <windows.h>
#include <winhttp.h>
#include "engine/casc/Config.h"
#include "engine/casc/Utf8Path.h"

namespace Casc {

namespace {

/// The texts that say which build is the current one.
constexpr size_t MOST_TEXT = 1 << 20;
constexpr size_t MOST_SERVERS = 8;
constexpr uint32_t MOST_CONNECTIONS = 16;
/// How often a small text is asked for: less when a build from before can stand for the current one.
constexpr uint32_t TRIES = 5;
constexpr uint32_t TRIES_WITH_LAST = 2;
constexpr std::chrono::milliseconds PAUSE(250);
/// How often a read goes on after the bytes it waited for were found damaged, or gone.
constexpr uint32_t ROUNDS = 3;

/// All the places a catalogue takes, in indexes. A server that has more of them is not one of a storage.
constexpr uint64_t MOST_INDEXES = 400 << 20;

const char* const STOPPED = "the download was stopped";

bool WriteWhole(const std::filesystem::path& place, const std::string& text) {
    std::filesystem::path made = place;
    made += ".new";
    std::error_code failed;
    std::filesystem::remove(made, failed);
    {
        const DiskHandle file(made, DiskMode::WriteNew);

        if (!file || !file.WriteAt(0, Bytes(LargeVector<uint8_t>(text.begin(), text.end()))) || !file.Flush()) {
            return false;
        }
    }

    return MoveFileExW(made.c_str(), place.c_str(), MOVEFILE_REPLACE_EXISTING);
}

/// One server of a line of cdns: an address, a last slash, and "?maxhosts=4".
bool ParseServer(std::string_view word, ServerAddress& server, uint32_t& connections) {
    constexpr std::string_view MOST = "maxhosts=";
    std::string_view options;
    std::string error;

    if (const size_t at = word.find('?'); at != std::string_view::npos) {
        options = word.substr(at + 1);
        word = word.substr(0, at);
    }

    if (const size_t at = options.find(MOST); at != std::string_view::npos) {
        options.remove_prefix(at + MOST.size());
        uint32_t most = 0;

        if (std::from_chars(options.data(), options.data() + options.size(), most).ec == std::errc()) {
            connections = std::clamp(most, 1u, MOST_CONNECTIONS);
        }
    }

    return ServerAddress::Parse(word, server, error);
}

} // namespace

/** Which build it is, and where its files are. */
struct ServerSource::Build {
    Key build;
    Key cdn;
    ServerPlace place;

    std::string Text() const {
        std::string text = "build = " + this->build.Text() + "\ncdn = " + this->cdn.Text() + "\npath = " + this->place.path + "\nconnections = " + std::to_string(this->place.connections) + "\nservers =";

        for (const ServerAddress& server : this->place.servers) {
            text += " " + server.Text();
        }

        return text + "\n";
    }

    bool Parse(std::string_view text) {
        const Config config(text);
        std::vector<Key> builds;
        std::vector<Key> cdns;
        const std::vector<std::string_view> paths = config.Words("path");
        const std::vector<std::string_view> connections = config.Words("connections");
        const std::vector<std::string_view> servers = config.Words("servers");

        if (!config.Keys("build", builds) || builds.size() != 1 || !config.Keys("cdn", cdns) || cdns.size() != 1 || paths.size() != 1 || !IsPlainPath(paths[0]) || connections.size() != 1 || servers.empty() || servers.size() > MOST_SERVERS) {
            return false;
        }

        this->build = builds[0];
        this->cdn = this->place.config = cdns[0];
        this->place.path = paths[0];
        this->place.servers.resize(servers.size());
        uint32_t ignored = 0;
        uint32_t most = 0;

        if (std::from_chars(connections[0].data(), connections[0].data() + connections[0].size(), most).ec != std::errc()) {
            return false;
        }

        this->place.connections = std::min(most, MOST_CONNECTIONS);
        return std::ranges::all_of(servers, [&, i = size_t(0)](std::string_view one) mutable { return ParseServer(one, this->place.servers[i++], ignored); });
    }
};

/** A piece as the reader of a storage sees it. */
class ServerSource::StoredFile : public SourceFile {
    public:
    StoredFile(const ServerSource& source, const WantedPiece& piece, WhenAbsent absent) : m_source(source), m_piece(piece), m_absent(absent) {}

    /// What it waits for and nobody else wants is not brought any more.
    ~StoredFile() override {
        if (this->m_group && !this->m_group->HasEnded()) {
            this->m_group->Cancel();
        }
    }

    StoredFile(const StoredFile&) = delete;
    StoredFile& operator=(const StoredFile&) = delete;

    uint64_t GetSize() const override { return this->m_piece.size; }

    ReadResult ReadAt(uint64_t at, std::span<uint8_t> out) const override {
        if (!Fits(this->m_piece.size, at, out.size())) {
            return ReadResult::Missing;
        }

        for (uint32_t round = 0; round < ROUNDS; round++) {
            const Piece* const piece = this->m_source.m_store.Find(this->m_piece.id);

            if (piece && piece->good.load(std::memory_order_acquire) >= at + out.size()) {
                this->m_source.m_store.NoteRead();

                if (PieceStore::Read(*piece, at, out)) {
                    return ReadResult::Read;
                }

                // The disk does not give them any more.
                this->m_source.Drop(*piece);
            }

            if (this->m_absent == WhenAbsent::Answer) {
                return ReadResult::NotHere;
            }

            if (!this->WaitFor(at + out.size())) {
                return ReadResult::Missing;
            }
        }

        return ReadResult::Damaged;
    }

    ReadResult Renew() const override {
        const Piece* const piece = this->m_source.m_store.Find(this->m_piece.id);

        // They are what the server has: another copy would be no better.
        if (piece && IsSound(*piece)) {
            return ReadResult::Damaged;
        }

        if (piece) {
            this->m_source.Drop(*piece);
        }

        return this->m_absent == WhenAbsent::Wait ? ReadResult::Read : ReadResult::NotHere;
    }

    private:
    const ServerSource& m_source;
    WantedPiece m_piece;
    WhenAbsent m_absent;
    mutable std::mutex m_lock;
    /// Kept from one read of a large file to the next, so that it goes on coming between them.
    mutable std::shared_ptr<FileGroup> m_group;

    bool WaitFor(uint64_t end) const {
        const auto isHere = [&] {
            const Piece* const piece = this->m_source.m_store.Find(this->m_piece.id);
            return piece && piece->good.load(std::memory_order_acquire) >= end;
        };
        std::shared_ptr<FileGroup> group;
        {
            const std::scoped_lock lock(this->m_lock);

            if (!this->m_group || this->m_group->HasEnded()) {
                this->m_group = this->m_source.Ask(this->m_piece);
            }

            group = this->m_group;
        }

        group->WaitUntil(isHere, this->m_source.m_options.goesOn);
        return isHere();
    }
};

// ---- ServerSource

ServerSource::ServerSource(ServerOptions options) : m_options(std::move(options)), m_store(m_options.store) {
    if (!ServerAddress::Parse(this->m_options.address, this->m_address, this->m_refusal)) {
        return;
    }

    if (!IsPlainPath(this->m_options.product) || this->m_options.product.find('/') != std::string::npos) {
        this->m_refusal = "\"" + this->m_options.product + "\" is not the name of a product";
        return;
    }

    this->m_session = std::make_unique<HttpSession>(this->m_address.IsLocal());
}

ServerSource::~ServerSource() {
    this->Stop();
    this->m_cleaning = {};
    this->m_downloader.reset();
}

std::string ServerSource::Describe() const {
    return this->m_address.Text() + " (" + this->m_options.product + ")";
}

std::filesystem::path ServerSource::GetFolder() const {
    // The name of a folder never comes from outside.
    const std::string name = this->m_address.Text() + "/" + this->m_options.product;
    return this->m_options.store.folder / "servers" / Key::Of(Bytes(std::vector<uint8_t>(name.begin(), name.end()))).Text();
}

std::string ServerSource::GetCataloguePath() const {
    return this->m_refusal.empty() ? TextOf(this->GetFolder() / "catalogue") : std::string();
}

bool ServerSource::OpenStore(std::string& error) {
    if (!this->m_refusal.empty()) {
        error = this->m_refusal;
        return false;
    }

    this->m_isStoreOpen = this->m_isStoreOpen || this->m_store.Open(error);
    return this->m_isStoreOpen;
}

bool ServerSource::IsStopped() const {
    const std::scoped_lock lock(this->m_lock);
    return this->m_isStopped;
}

void ServerSource::Stop() {
    Downloader* downloader = nullptr;
    {
        const std::scoped_lock lock(this->m_lock);
        this->m_isStopped = true;
        this->m_cleaning.request_stop();
        downloader = this->m_downloader.get();

        if (this->m_mailbox) {
            this->m_mailbox->Wake();
        }
    }

    // One that is made after this is stopped where it is made.
    if (downloader) {
        downloader->Stop();
        this->m_store.Leave();
    }
}

bool ServerSource::FetchOnce(const std::string& path, bool hasLast, std::string& text, bool& isFinal, std::string& error) {
    const auto mailbox = std::make_shared<Mailbox>();
    const auto refuse = [&](const std::string& reason, bool stays) {
        error = this->m_address.Text() + ": " + reason;
        isFinal = stays;
        return false;
    };
    {
        const std::scoped_lock lock(this->m_lock);

        // From here on a Stop wakes the new one.
        if (this->m_isStopped) {
            return refuse(STOPPED, true);
        }

        this->m_mailbox = mailbox;
    }
    const std::unique_ptr<HttpExchange> exchange = this->m_session->Start(this->m_address, path, std::nullopt, mailbox);
    const Clock::time_point end = Clock::now() + this->m_options.download.quiet;
    std::vector<HttpEvent> events;
    text.clear();

    if (!exchange) {
        return refuse("the system refuses the connection", false);
    }

    while (true) {
        mailbox->Take(end, events);

        if (this->IsStopped()) {
            return refuse(STOPPED, true);
        }

        if (events.empty() && Clock::now() >= end) {
            return refuse("the server does not answer", false);
        }

        for (const HttpEvent& event : events) {
            bool goesOn = true;

            if (event.what == HttpEvent::What::Failed) {
                // The system has tried for two seconds before it says so: enough when a build from before is there.
                return refuse(HttpSession::Describe(event.count), hasLast && event.count == ERROR_WINHTTP_CANNOT_CONNECT);
            }

            if (event.what == HttpEvent::What::Sent) {
                goesOn = exchange->Receive();
            } else if (event.what == HttpEvent::What::Ready) {
                goesOn = exchange->Take(event.count);
            } else {
                if (event.what == HttpEvent::What::Answered) {
                    if (const uint32_t status = exchange->GetAnswer().status; status != 200) {
                        const bool isRefusal = status >= 300 && status < 500;
                        return refuse("the server answers " + std::to_string(status) + " for " + path + (status == 404 ? ": it has no such product" : status < 400 ? ": another address, which is not followed" : ""), isRefusal);
                    }
                } else if (!event.count) {
                    return true;
                } else {
                    const Bytes bytes = exchange->GetBytes(event.count);
                    text.append(bytes.begin(), bytes.end());
                }

                if (text.size() > MOST_TEXT) {
                    return refuse(path + " is too large", true);
                }

                goesOn = exchange->Read(16 << 10);
            }

            if (!goesOn) {
                return refuse("the system refuses the connection", false);
            }
        }
    }
}

bool ServerSource::Fetch(const std::string& path, bool hasLast, std::string& text, std::string& error) {
    const Clock::time_point end = Clock::now() + this->m_options.download.patience;

    for (uint32_t i = 0;; i++) {
        bool isFinal = false;

        if (this->FetchOnce(path, hasLast, text, isFinal, error)) {
            return true;
        }

        const std::chrono::milliseconds pause = PAUSE * (1u << i);

        if (isFinal || i + 1 >= (hasLast ? TRIES_WITH_LAST : TRIES) || Clock::now() + pause >= end) {
            return false;
        }

        std::shared_ptr<Mailbox> mailbox;
        {
            const std::scoped_lock lock(this->m_lock);
            mailbox = this->m_mailbox;
        }

        for (const Clock::time_point next = Clock::now() + pause; Clock::now() < next && !this->IsStopped();) {
            std::vector<HttpEvent> events;
            mailbox->Take(next, events);
        }
    }
}

bool ServerSource::TakeServers(std::string_view cdns, Build& build, std::string& error) const {
    const std::string_view path = FirstRowValue(cdns, "Path");

    if (!IsPlainPath(path)) {
        error = this->Describe() + ": the file \"cdns\" gives no path";
        return false;
    }

    build.place.path = path;

    // With the options first: they are of the same servers.
    for (const char* const column : { "Servers", "Hosts" }) {
        for (std::string_view left = FirstRowValue(cdns, column); !left.empty() && build.place.servers.size() < MOST_SERVERS;) {
            const size_t space = std::min(left.find(' '), left.size());
            const std::string word = (this->m_address.isPlain && column[0] == 'H' ? "http://" : "") + std::string(left.substr(0, space));
            left.remove_prefix(std::min(space + 1, left.size()));
            uint32_t connections = build.place.connections;
            ServerAddress server;

            // A server elsewhere has nothing to say about this computer.
            if (word.empty() || !ParseServer(word, server, connections) || (server.IsLocal() && !this->m_address.IsLocal()) || std::ranges::find(build.place.servers, server) != build.place.servers.end()) {
                continue;
            }

            if (build.place.servers.empty()) {
                build.place.connections = connections;
            }

            build.place.servers.push_back(std::move(server));
        }

        if (!build.place.servers.empty()) {
            return true;
        }
    }

    build.place.servers.push_back(this->m_address);
    return true;
}

bool ServerSource::ReadCurrent(Key& build, Key& cdn, std::string& error) {
    if (!this->OpenStore(error)) {
        return false;
    }

    std::error_code failed;
    const bool hasLast = std::filesystem::exists(this->GetFolder() / "last", failed);
    const std::string folder = "/v2/products/" + this->m_options.product + "/";
    std::string versions;
    std::string cdns;
    auto current = std::make_unique<Build>();

    if (!this->Fetch(folder + "versions", hasLast, versions, error) || !this->Fetch(folder + "cdns", hasLast, cdns, error)) {
        return false;
    }

    if (!Key::Parse(FirstRowValue(versions, "BuildConfig"), current->build) || !Key::Parse(FirstRowValue(versions, "CDNConfig"), current->cdn)) {
        error = this->Describe() + ": the file \"versions\" names no build";
        return false;
    }

    if (!this->TakeServers(cdns, *current, error)) {
        return false;
    }

    current->place.config = current->cdn;
    this->StartDownloader(current->place);
    build = current->build;
    cdn = current->cdn;
    this->m_build = std::move(current);
    this->m_isLast = false;
    return true;
}

void ServerSource::KeepCurrent() {
    std::error_code failed;
    std::filesystem::create_directories(this->GetFolder(), failed);
    WriteWhole(this->GetFolder() / "last", this->m_build->Text());
}

bool ServerSource::ReadLast(Key& build, Key& cdn) {
    if (std::string error; !this->OpenStore(error)) {
        return false;
    }

    const DiskHandle file(this->GetFolder() / "last", DiskMode::Read);
    uint64_t size = 0;

    if (!file || !file.GetSize(size) || size > MOST_TEXT) {
        return false;
    }

    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    auto last = std::make_unique<Build>();

    if (!file.ReadAt(0, bytes) || !last->Parse(std::string(bytes.begin(), bytes.end()))) {
        return false;
    }

    ServerPlace place = last->place;

    // The servers of the current build, when they were told, should have this one too. What they say of its path stands for that one alone.
    if (this->m_build) {
        place.servers = this->m_build->place.servers;

        for (const ServerAddress& server : last->place.servers) {
            if (place.servers.size() < MOST_SERVERS && std::ranges::find(place.servers, server) == place.servers.end()) {
                place.servers.push_back(server);
            }
        }
    }

    this->StartDownloader(place);
    build = last->build;
    cdn = last->cdn;
    this->m_build = std::move(last);
    this->m_isLast = true;
    return true;
}

void ServerSource::StartDownloader(const ServerPlace& place) {
    const std::scoped_lock lock(this->m_lock);

    if (!this->m_downloader || this->m_downloader->GetPlace() != place) {
        // Only one writes in the store.
        if (this->m_downloader) {
            this->m_downloader->Stop();
            this->m_former.push_back(std::move(this->m_downloader));
        }

        this->m_downloader = std::make_unique<Downloader>(*this->m_session, this->m_store, place, this->m_options.download);
        this->m_downloader->SetLimit(this->m_limit);
    }

    if (this->m_isStopped) {
        this->m_downloader->Stop();
        this->m_store.Leave();
    }
}

void ServerSource::Drop(const Piece& piece) const {
    // Once, whoever finds it.
    if (!piece.isDropped.exchange(true)) {
        this->m_downloader->GetInbox()->Drop(piece);
    }
}

std::shared_ptr<FileGroup> ServerSource::Ask(const WantedPiece& piece) const {
    const auto group = std::make_shared<FileGroup>(std::vector<WantedPiece>{ piece }, this->m_store, this->m_downloader->GetInbox());
    group->m_isAwaited = true;
    group->m_priority = Priority::Now;
    this->m_downloader->GetInbox()->Start(group);
    return group;
}

std::unique_ptr<SourceFile> ServerSource::Open(SourceKind kind, const Key& key) const {
    WantedPiece piece = { { kind, key }, 0, key, 0 };

    // Who reads a config or an index takes it whole or not at all, and does not ask for another: it is checked here. A stored file is
    // checked as it is read.
    if (const Piece* const known = this->m_store.Find(piece.id); known && kind != SourceKind::Data && !IsSound(*known)) {
        this->Drop(*known);
    }

    if (!this->m_store.IsWhole(piece.id)) {
        this->Ask(piece)->Wait();
    }

    const Piece* const here = this->m_store.Find(piece.id);

    if (!here || here->good != here->size) {
        return nullptr;
    }

    piece.size = here->size;
    return std::make_unique<StoredFile>(*this, piece, WhenAbsent::Wait);
}

void ServerSource::Expect(SourceKind kind, std::span<const Key> keys) const {
    std::vector<WantedPiece> pieces;

    for (const Key& key : keys) {
        pieces.push_back({ { kind, key }, 0, key, 0 });
    }

    const auto group = std::make_shared<FileGroup>(std::move(pieces), this->m_store, this->m_downloader->GetInbox());
    group->m_isAwaited = true;
    group->m_priority = Priority::Now;
    group->m_mostReceived = MOST_INDEXES;
    this->m_downloader->GetInbox()->Start(group);
    group->Wait();
}

std::unique_ptr<SourceFile> ServerSource::OpenStored(const StoredPlace& place, WhenAbsent absent) const {
    return std::make_unique<StoredFile>(*this, WantedPiece{ { SourceKind::Data, place.key }, place.packedSize, place.archive, place.offset }, absent);
}

bool ServerSource::IsHere(const StoredPlace& place) const {
    return this->m_store.IsWhole({ SourceKind::Data, place.key });
}

std::shared_ptr<FileGroup> ServerSource::Plan(const FileList& files) const {
    return std::make_shared<FileGroup>(files.Get(), this->m_store, this->m_downloader->GetInbox());
}

void ServerSource::Start(const std::shared_ptr<FileGroup>& group, Priority priority, GroupEnd end) const {
    group->m_priority = priority;

    if (end) {
        group->SetEnd(std::move(end));
    }

    this->m_downloader->GetInbox()->Start(group);
}

void ServerSource::SetLimit(uint64_t bytesPerSecond) {
    const std::scoped_lock lock(this->m_lock);
    this->m_limit = bytesPerSecond;

    if (this->m_downloader) {
        this->m_downloader->SetLimit(bytesPerSecond);
    }
}

void ServerSource::StartCleaning(const CleaningOptions& options, CleaningEnd end) {
    const std::scoped_lock lock(this->m_lock);

    if (this->m_isStopped || this->m_isLast || !this->m_build || this->m_cleaning.joinable()) {
        return;
    }

    auto living = std::make_shared<LivingPieces>();
    living->servers = this->GetFolder().parent_path();
    living->options = options;
    living->end = std::move(end);
    this->m_cleaning = std::jthread([this, living, own = TextOf(this->GetFolder().filename()), build = this->m_build->Text()](const std::stop_token& stop) {
        std::mutex mutex;
        std::unique_lock wait(mutex);
        std::condition_variable_any().wait_for(wait, stop, living->options.after, [] { return false; });
        // For the processor and for the disk.
        SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
        std::string reason;

        try {
            if (FindLiving(this->m_store, *living, [&] { return !stop.stop_requested(); }, reason) && living->builds[own] != build) {
                reason = "the build of this server was not kept";
            }
        } catch (const std::bad_alloc&) {
            reason = "there is too little memory";
        }

        // Others wait for the locks that follow.
        SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);

        if (stop.stop_requested()) {
            return;
        }

        if (reason.empty()) {
            this->m_downloader->GetInbox()->Clean(living);
        } else if (living->end) {
            living->end(0, reason);
        }
    });
}

DownloadStatus ServerSource::GetStatus() const {
    const std::scoped_lock lock(this->m_lock);
    DownloadStatus status = this->m_downloader ? this->m_downloader->GetStatus() : DownloadStatus{ this->m_isStopped ? DownloadState::Stopped : DownloadState::Unreachable, 0, 0 };

    for (const std::unique_ptr<Downloader>& former : this->m_former) {
        status.bytesReceived += former->GetStatus().bytesReceived;
    }

    return status;
}

std::string ServerSource::GetTrouble() const {
    const std::scoped_lock lock(this->m_lock);
    const std::string trouble = this->m_downloader ? this->m_downloader->GetTrouble() : std::string();
    return trouble.empty() && !this->m_former.empty() ? this->m_former.back()->GetTrouble() : trouble;
}

} // namespace Casc
