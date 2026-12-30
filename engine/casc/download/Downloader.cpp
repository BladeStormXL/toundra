#include "engine/casc/download/Downloader.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <iterator>
#include <span>
#include <tuple>
#include <utility>

namespace Casc {

namespace {

using std::chrono::milliseconds;

/// What one read of an answer takes at most.
constexpr uint32_t ONE_READ = 128 << 10;
/// One large question asks for its part of what the line brings in about a second, so that what becomes urgent does not wait long, within these.
constexpr uint64_t LEAST_BATCH = 256 << 10;
constexpr uint64_t FIRST_BATCH = 1 << 20;
constexpr uint64_t MOST_BATCH = 8 << 20;
constexpr size_t MOST_PIECES = 512;
/// The small ones together ask for what the line brings in this time, and not less than the least: longer than most servers take to answer, so
/// that the line is full, and short enough for what becomes urgent behind them.
constexpr double BOUND_SECONDS = 0.25;
constexpr uint64_t LEAST_BOUND = 64 << 10;

/// Large questions at once, of a server that does not say how many connections it takes.
constexpr size_t MOST_LARGE = 4;
/// All questions at once with HTTP/1.1, each on a connection of its own, of such a server.
constexpr size_t MOST_CONNECTIONS = 8;
/// The same with HTTP/2, on one connection: a server should take 100 there (RFC 9113, 6.5.2). Fewer, since some count each as a connection
/// and refuse more than 64 of one address.
constexpr size_t MOST_SHARED = 32;
/// One of so many stays free for what a thread waits for, and one at least.
constexpr size_t FREE_SHARE = 8;
/// A piece that is refused while others come is asked for so many times, each after a longer pause, up to this one.
constexpr uint32_t MOST_BUSY = 8;
constexpr milliseconds LONGEST_BUSY(2000);
/// Of the questions at once no more than one of so many may be refused again: then it is not their number.
constexpr size_t AGAIN_SHARE = 4;
/// After a refusal one more question at once is tried each time this has gone by.
constexpr milliseconds GROW_STEP(2000);
/// Bytes nobody asked for between two pieces, taken along: less than another question costs. As many that are less urgent, and as many before
/// the piece a question is for.
constexpr uint64_t MOST_GAP = 32 << 10;
/// Less than this in the quiet time is silence, and this much is a sign of life.
constexpr uint64_t LEAST_BYTES = 16 << 10;
constexpr uint64_t SIGN_OF_LIFE = 64 << 10;
/// So many quiet times a question may share a slow line with others.
constexpr uint32_t MOST_EXCUSED = 4;

constexpr milliseconds FIRST_PAUSE(250);
constexpr milliseconds LONGEST_PAUSE(30000);
constexpr uint32_t MOST_WRONG = 3;
constexpr uint32_t MOST_REFUSED = 5;
/// With so many pieces that wait for room nothing new is looked at, but what a thread waits for.
constexpr size_t MOST_PARKED = 64;

/// How often the thread looks at its transfers when nothing comes, and how often while a limit holds them.
constexpr milliseconds LOOK(100);
constexpr milliseconds LIMITED_LOOK(20);
constexpr milliseconds SPEED_STEP(250);
/// The speed is that of about the last two seconds.
constexpr double SPEED_SECONDS = 2.0;
/// What is left of the best speed of the line in each step without a better one: half of it after six seconds.
constexpr double LINE_KEEPS = 0.97;

milliseconds PauseOf(uint32_t failures) {
    return std::min(LONGEST_PAUSE, FIRST_PAUSE * (1u << std::min(failures ? failures - 1 : 0, 16u)));
}

double SecondsOf(Clock::duration time) {
    return std::chrono::duration<double>(time).count();
}

} // namespace

struct Downloader::Want {
    WantedPiece piece;
    Arrival arrival;
    std::vector<std::shared_ptr<FileGroup>> groups;
    /// Null while it waits for its turn.
    Transfer* transfer = nullptr;
    uint32_t tries = 0;
    /// How often a server was too busy for it, while others came.
    uint32_t refused = 0;
    /// The server that failed last for it, and a bit for each that has it not.
    size_t failedAt = SIZE_MAX;
    uint32_t absentAt = 0;
    /// The progress of the downloader when it failed last, and how much of the piece was there.
    uint64_t progress = 0;
    uint64_t reached = 0;
    Clock::time_point notBefore = {};
    /// Where it started, and what the groups were told since.
    uint64_t base = 0;
    uint64_t credited = 0;

    bool IsLarge() const { return !this->piece.size || this->piece.size - this->arrival.GetNext() > PieceQueue::SMALL; }
};

struct Downloader::Transfer {
    std::unique_ptr<HttpExchange> exchange;
    /// In the order of their places; null for one that has all it gets here.
    std::vector<Want*> wants;
    size_t current = 0;
    SourceKind kind = SourceKind::Config;
    Key file;
    size_t server = 0;
    Urgency urgency;
    /// The whole file is asked for, its size is not known.
    bool isWhole = false;
    bool isProbe = false;
    /// It counts among the few that are.
    bool isLarge = false;
    uint64_t from = 0;
    uint64_t end = 0;
    uint64_t at = 0;
    bool isAnswered = false;
    /// What the read that is on its way asked for; 0 for none.
    uint32_t asked = 0;
    uint64_t received = 0;
    uint64_t signOfLife = 0;
    /// Since when it is watched for silence, and what had come then.
    Clock::time_point watched;
    uint64_t watchedReceived = 0;
    /// The same of all transfers together, and how often it was slow with all of them.
    uint64_t watchedTotal = 0;
    uint32_t excused = 0;
    bool isOver = false;

    bool IsWanted() const {
        return std::ranges::any_of(this->wants, [](const Want* want) { return want != nullptr; });
    }
};

// ---- DownloadInbox

void DownloadInbox::Post(Message message) {
    {
        const std::scoped_lock lock(this->m_lock);

        if (!this->m_isClosed) {
            this->m_messages.push_back(std::move(message));
            message = {};
        }
    }

    // Nobody is there any more to end it.
    for (const std::shared_ptr<FileGroup>& group : { message.started, message.cancelled }) {
        if (group) {
            group->EndWith(GroupState::Cancelled);
        }
    }

    this->Wake();
}

void DownloadInbox::Start(const std::shared_ptr<FileGroup>& group) {
    GroupState planned = GroupState::Planned;

    if (group->m_state.compare_exchange_strong(planned, GroupState::Coming)) {
        this->Post({ .started = group });
    }
}

void DownloadInbox::Cancel(const std::shared_ptr<FileGroup>& group) {
    if (!group->HasEnded()) {
        this->Post({ .cancelled = group });
    }
}

void DownloadInbox::Rank(const std::shared_ptr<FileGroup>& group) {
    this->Post({ .ranked = group });
}

void DownloadInbox::Drop(const Piece& piece) {
    this->Post({ .dropped = &piece });
}

void DownloadInbox::Clean(std::shared_ptr<const LivingPieces> living) {
    this->Post({ .living = std::move(living) });
}

// ---- The thread

Downloader::Downloader(HttpSession& session, PieceStore& store, ServerPlace place, DownloadOptions options) : m_session(session), m_store(store), m_place(std::move(place)), m_options(options), m_mailbox(std::make_shared<Mailbox>()), m_inbox(std::make_shared<DownloadInbox>(m_mailbox)), m_cleaner(store) {
    this->m_lastProgress = this->m_nextStart = this->m_allowanceTime = this->m_speedTime = Clock::now();
    this->m_manners.assign(this->m_place.servers.size(), { .most = MOST_SHARED });
    this->m_thread = std::jthread([this](const std::stop_token& stop) { this->Run(stop); });
}

Downloader::~Downloader() {
    this->Stop();
}

void Downloader::Stop() {
    std::call_once(this->m_stopped, [this] {
        this->m_thread.request_stop();
        this->m_mailbox->Wake();
        this->m_thread.join();
    });
}

void Downloader::SetLimit(uint64_t bytesPerSecond) {
    this->m_limit = bytesPerSecond;
    this->m_mailbox->Wake();
}

DownloadStatus Downloader::GetStatus() const {
    const DownloadState state = this->m_state;
    return { state == DownloadState::Online && this->m_isShort ? DownloadState::DiskFull : state, this->m_received, this->m_speed };
}

std::string Downloader::GetTrouble() const {
    const std::scoped_lock lock(this->m_troubleLock);
    return this->m_trouble;
}

void Downloader::SetTrouble(const std::string& reason) {
    const std::scoped_lock lock(this->m_troubleLock);
    this->m_trouble = reason;
}

void Downloader::Run(const std::stop_token& stop) {
    std::vector<HttpEvent> events;
    // When the wait before ended, or had to.
    Clock::time_point due = Clock::now();

    while (!stop.stop_requested()) {
        this->TakeMessages();

        for (const HttpEvent& event : events) {
            this->TakeEvent(event);
        }

        const Clock::time_point now = Clock::now();
        // The disk takes its time, the processor has others to serve, or the computer slept.
        this->Excuse(now - due);
        this->WatchQuiet(now);
        this->LookIfUnreachable(now);

        if (this->m_state == DownloadState::DiskFull && now >= this->m_nextStart) {
            this->LookAtRoom(now);

            if (this->m_room) {
                this->m_state = DownloadState::Online;
            } else {
                this->m_nextStart = now + PauseOf(++this->m_fullTimes);
            }
        }

        std::erase_if(this->m_transfers, [](const auto& transfer) { return transfer->isOver; });

        if (now - this->m_roomTime >= LOOK) {
            this->LookAtRoom(now);
        }

        this->LetGrow(now);

        while (this->StartNext(now)) {
        }

        this->ReadOn(now);
        this->m_isShort = std::ranges::any_of(this->m_idle, [&](const Want* one) { return !this->HasRoom(*one); });

        if (!this->m_store.IsSettled() && now >= this->m_store.GetSettleTime()) {
            this->m_store.Settle();
        }

        if (this->IsIdle()) {
            this->m_cleaner.GoOn(now);
        }

        this->CountSpeed(now);
        const Clock::time_point next = this->GetNextTime(now);
        this->m_mailbox->Take(next, events);
        due = std::min(next, Clock::now());
    }

    this->Close();
}

void Downloader::Close() {
    this->m_transfers.clear();

    for (const auto& [id, want] : this->m_wants) {
        want->arrival.Keep();
    }

    this->m_idle.clear();
    this->m_wants.clear();
    this->m_queue.Clear();
    this->m_store.Settle();
    this->m_state = DownloadState::Stopped;
    this->m_speed = 0;
    std::vector<DownloadInbox::Message> messages;
    {
        const std::scoped_lock lock(this->m_inbox->m_lock);
        this->m_inbox->m_isClosed = true;
        messages.swap(this->m_inbox->m_messages);
    }

    for (const DownloadInbox::Message& message : messages) {
        if (const std::shared_ptr<FileGroup>& group = message.started ? message.started : message.cancelled) {
            this->m_groups.insert(group);
        }
    }

    for (const std::shared_ptr<FileGroup>& group : this->m_groups) {
        group->EndWith(GroupState::Cancelled);
    }

    this->m_groups.clear();
}

void Downloader::TakeMessages() {
    std::vector<DownloadInbox::Message> messages;
    {
        const std::scoped_lock lock(this->m_inbox->m_lock);
        messages.swap(this->m_inbox->m_messages);
    }

    for (const DownloadInbox::Message& message : messages) {
        if (message.dropped) {
            this->m_store.Drop(*message.dropped);
        } else if (message.living) {
            this->m_cleaner.Start(message.living);
        } else if (message.ranked) {
            this->m_queue.Rank(*message.ranked);
        } else if (message.cancelled) {
            this->LeaveGroup(message.cancelled);
            message.cancelled->EndWith(GroupState::Cancelled);
        } else if (message.started->m_missing.empty()) {
            message.started->EndWith(GroupState::Here);
        } else if (message.started->m_isAwaited && this->m_state != DownloadState::Online) {
            message.started->EndWith(GroupState::Failed);
        } else if (!message.started->HasEnded()) {
            this->m_groups.insert(message.started);
            this->m_queue.Add(*message.started);
        }
    }
}

void Downloader::TakeEvent(const HttpEvent& event) {
    const auto found = std::ranges::find_if(this->m_transfers, [&](const auto& transfer) { return !transfer->isOver && transfer->exchange->GetNumber() == event.exchange; });

    // One of an exchange that was closed meanwhile.
    if (found == this->m_transfers.end()) {
        return;
    }

    Transfer& transfer = **found;

    switch (event.what) {
        case HttpEvent::What::Sent:
            if (!transfer.exchange->Receive()) {
                this->Fail(transfer, Trouble::Server, "the system refuses the connection");
            }
            break;
        case HttpEvent::What::Answered:
            this->TakeAnswer(transfer);
            break;
        case HttpEvent::What::Ready:
            if (!transfer.exchange->Take(event.count)) {
                this->Fail(transfer, Trouble::Server, "the system refuses the connection");
            }
            break;
        case HttpEvent::What::Received:
            this->TakeBytes(transfer, event.count);
            break;
        case HttpEvent::What::Failed:
            this->Fail(transfer, Trouble::Server, HttpSession::Describe(event.count));
            break;
    }
}

Clock::time_point Downloader::GetNextTime(Clock::time_point now) const {
    Clock::time_point next = Clock::time_point::max();
    const auto by = [&](Clock::time_point time) { next = std::min(next, time); };

    if (!this->m_transfers.empty()) {
        by(now + (this->m_limit ? LIMITED_LOOK : LOOK));
    }

    if (this->m_nextStart > now && (this->m_state != DownloadState::Online || !this->m_wants.empty() || !this->m_groups.empty())) {
        by(this->m_nextStart);

        if (this->m_failures && this->m_state == DownloadState::Online) {
            by(this->m_lastProgress + this->m_options.patience);
        }
    }

    for (const Want* const want : this->m_idle) {
        if (want->notBefore > now) {
            by(want->notBefore);
        }
    }

    if (!this->m_store.IsSettled()) {
        by(this->m_store.GetSettleTime());
    }

    if (this->IsIdle()) {
        by(this->m_cleaner.GetNextTime());
    }

    if (this->m_speed) {
        by(now + SPEED_STEP);
    }

    if (this->m_isShort) {
        by(now + FIRST_PAUSE);
    }

    return next;
}

void Downloader::CountSpeed(Clock::time_point now) {
    if (now - this->m_speedTime < SPEED_STEP) {
        return;
    }

    const double seconds = SecondsOf(now - this->m_speedTime);
    const uint64_t received = this->m_received;
    const double last = static_cast<double>(received - this->m_speedReceived) / seconds;
    const double before = static_cast<double>(this->m_speed);
    const double speed = before + (last - before) * (1.0 - std::exp(-seconds / SPEED_SECONDS));
    this->m_speed = this->m_transfers.empty() && received == this->m_speedReceived ? 0 : static_cast<uint64_t>(speed);

    // While nothing is asked for the line does not get slower.
    if (last > 0 || !this->m_transfers.empty()) {
        this->m_line = std::max(last, this->m_line * LINE_KEEPS);
    }

    this->m_speedTime = now;
    this->m_speedReceived = received;
}

// ---- The queue

bool Downloader::IsReady(const Want& want, Clock::time_point now) const {
    return !want.transfer && want.notBefore <= now && this->HasRoom(want);
}

bool Downloader::HasRoom(const Want& want) const {
    return !want.piece.size || want.piece.size - want.arrival.GetWritten() <= this->m_room;
}

void Downloader::LookAtRoom(Clock::time_point now) {
    this->m_room = this->m_store.GetRoom();
    this->m_roomTime = now;
}

Downloader::Urgency Downloader::UrgencyOf(const FileGroup& group) {
    return { group.m_priority, !group.m_isAwaited };
}

Downloader::Urgency Downloader::UrgencyOf(const Want& want) {
    Urgency first;

    for (const std::shared_ptr<FileGroup>& group : want.groups) {
        first = std::min(first, UrgencyOf(*group));
    }

    return first;
}

Downloader::Urgency Downloader::UrgencyOf(const Transfer& transfer) {
    Urgency first;

    for (const Want* const want : transfer.wants) {
        first = std::min(first, want ? UrgencyOf(*want) : Urgency());
    }

    return first;
}

size_t Downloader::ServerFor(const Want& want) const {
    size_t chosen = this->m_server;

    for (size_t i = 0; i < this->m_place.servers.size(); i++) {
        const size_t server = (this->m_server + i) % this->m_place.servers.size();

        if (want.absentAt & (1u << server)) {
            continue;
        }

        if (server != want.failedAt) {
            return server;
        }

        chosen = server;
    }

    return chosen;
}

uint64_t Downloader::GetBatch() const {
    const double line = this->GetLine();
    const auto large = std::ranges::count_if(this->m_transfers, [](const auto& transfer) { return !transfer->isOver && transfer->isLarge; });
    return line > 0 ? std::clamp(static_cast<uint64_t>(line / static_cast<double>(large + 1)), LEAST_BATCH, MOST_BATCH) : FIRST_BATCH;
}

uint64_t Downloader::GetBound() const {
    const double line = this->GetLine();
    return line > 0 ? std::clamp(static_cast<uint64_t>(line * BOUND_SECONDS), LEAST_BOUND, MOST_BATCH) : FIRST_BATCH;
}

double Downloader::GetLine() const {
    const double limit = static_cast<double>(this->m_limit.load());
    return limit > 0 && this->m_line > 0 ? std::min(this->m_line, limit) : std::max(this->m_line, limit);
}

size_t Downloader::GetMostLarge() const {
    return this->m_place.connections ? this->m_place.connections : MOST_LARGE;
}

size_t Downloader::GetMostAtOnce() const {
    const Manners& manners = this->m_manners[this->m_server];
    const size_t most = this->m_place.connections ? this->m_place.connections : MOST_CONNECTIONS;
    return std::min(manners.isShared ? std::max(MOST_SHARED, most) : most, manners.most);
}

Downloader::Openings Downloader::FindOpenings() const {
    const size_t most = this->GetMostAtOnce();
    const size_t mostLarge = this->GetMostLarge();
    const size_t atOnce = this->m_transfers.size();
    size_t large = 0;
    uint64_t coming = 0;

    for (const auto& transfer : this->m_transfers) {
        large += transfer->isLarge;
        coming += transfer->isLarge ? 0 : transfer->end - transfer->at;
    }

    // Some are left free for what a thread waits for, that does not wait for a full line either.
    const bool isOpen = atOnce < most;
    const bool isOpenToAll = atOnce + (most > 1 ? std::max<size_t>(1, most / FREE_SHARE) : 0) < most;
    return {
        .small = { isOpen, isOpenToAll && coming < this->GetBound() },
        .large = { isOpen && large < mostLarge, isOpenToAll && large + (mostLarge > 1) < mostLarge },
    };
}

Downloader::Want* Downloader::FindCut(const Openings& openings, Clock::time_point now) const {
    const auto rankOf = [](const Want& one) { return std::tuple(UrgencyOf(one), one.piece.archive, one.piece.offset); };
    Want* first = nullptr;

    for (Want* const one : this->m_idle) {
        if (this->IsReady(*one, now) && openings.Has(!UrgencyOf(*one).isLeftAlone, one->IsLarge()) && (!first || rankOf(*one) < rankOf(*first))) {
            first = one;
        }
    }

    return first;
}

bool Downloader::StartNext(Clock::time_point now) {
    if (now < this->m_nextStart) {
        return false;
    }

    if (this->m_state != DownloadState::Online) {
        if (this->m_state == DownloadState::Unreachable && this->m_transfers.empty()) {
            this->StartProbe(now);
        }

        return false;
    }

    const Openings openings = this->FindOpenings();
    const auto parked = static_cast<size_t>(std::ranges::count_if(this->m_idle, [&](const Want* one) { return !this->HasRoom(*one); }));
    FileGroup* group = nullptr;

    for (const bool isLarge : { false, true }) {
        FileGroup* const one = this->m_queue.GetFirst(isLarge);

        if (one && openings.Has(one->m_isAwaited, isLarge) && (parked < MOST_PARKED || one->m_isAwaited) && (!group || PieceQueue::IsBefore(*one, *group))) {
            group = one;
        }
    }

    // What was cut goes before what is new, and the start of an archive before its end.
    Want* const cut = this->FindCut(openings, now);
    const bool isCut = cut && (!group || UrgencyOf(*cut) <= UrgencyOf(*group));

    if (!cut && !group) {
        return false;
    }

    auto transfer = std::make_unique<Transfer>();
    transfer->urgency = isCut ? UrgencyOf(*cut) : UrgencyOf(*group);
    const uint64_t most = openings.Has(!transfer->urgency.isLeftAlone, true) ? this->GetBatch() : PieceQueue::SMALL;

    if (isCut) {
        this->GatherAgain(*transfer, *cut, most, now);
    } else if (!this->Gather(*transfer, *group, most)) {
        return false;
    }

    // The piece may be here, or on its way, for another group.
    if (!transfer->wants.empty()) {
        this->Begin(std::move(transfer), now);
    }

    return true;
}

bool Downloader::AddTo(Transfer& transfer, Want& want, uint64_t most) {
    const uint32_t size = want.arrival.GetSize();
    const uint64_t start = want.piece.offset + want.arrival.GetNext();
    const uint64_t end = static_cast<uint64_t>(want.piece.offset) + size;
    bool isBefore = false;

    if (transfer.wants.empty()) {
        transfer.kind = want.piece.id.kind;
        transfer.file = want.piece.archive;
        transfer.isWhole = !size;

        if (transfer.isWhole) {
            want.arrival.Restart();
        } else {
            transfer.from = transfer.at = start;
            transfer.end = std::min(end, start + most);
        }
    } else if (transfer.isWhole || !size || transfer.file != want.piece.archive || transfer.kind != want.piece.id.kind || start != want.piece.offset || transfer.wants.size() >= MOST_PIECES || std::max(end, transfer.end) - std::min(start, transfer.from) > most) {
        return false;
    } else if (start >= transfer.end && start - transfer.end <= MOST_GAP) {
        transfer.end = end;
    } else if (end <= transfer.from && transfer.from - end <= MOST_GAP) {
        transfer.from = transfer.at = start;
        isBefore = true;
    } else {
        return false;
    }

    transfer.wants.insert(isBefore ? transfer.wants.begin() : transfer.wants.end(), &want);
    want.transfer = &transfer;
    this->m_idle.erase(&want);
    return true;
}

bool Downloader::Gather(Transfer& transfer, FileGroup& group, uint64_t most) {
    const PieceQueue::Places& places = this->m_queue.Get();
    const PieceQueue::Entry first = *this->m_queue.Find(group);
    // Its end may come with the first piece.
    const std::shared_ptr<FileGroup> asking = group.shared_from_this();
    const WantedPiece& wanted = *first.piece;
    const Urgency urgency = UrgencyOf(group);
    const auto isBeside = [&](const WantedPiece& piece) { return piece.id.kind == wanted.id.kind && piece.archive == wanted.archive; };

    // The question is for this one, whatever lies around it.
    if (!this->TakePiece(transfer, first, most)) {
        return false;
    }

    if (transfer.wants.empty()) {
        return true;
    }

    // A step may end a group, and take others out: the next one is looked for by its place.
    for (auto next = places.lower_bound(first); next != places.begin();) {
        const PieceQueue::Entry entry = *std::prev(next);
        const std::shared_ptr<FileGroup> owner = entry.group->shared_from_this();

        if (!isBeside(*entry.piece) || wanted.offset - entry.piece->offset > MOST_GAP || !this->TakePiece(transfer, entry, most)) {
            break;
        }

        next = places.lower_bound(entry);
    }

    // The bytes that are less urgent, since the last that are not. A piece counts once, however many groups want it.
    uint64_t lessUrgent = 0;
    PieceId last = wanted.id;

    for (auto next = places.upper_bound(first); next != places.end();) {
        const PieceQueue::Entry entry = *next;
        const std::shared_ptr<FileGroup> owner = entry.group->shared_from_this();
        const WantedPiece& piece = *entry.piece;

        if (UrgencyOf(*owner) <= urgency) {
            lessUrgent = 0;
        } else if (piece.id != last) {
            lessUrgent += piece.size;
        }

        if (!isBeside(piece) || piece.offset > transfer.end + MOST_GAP || lessUrgent > MOST_GAP || !this->TakePiece(transfer, entry, most)) {
            break;
        }

        last = piece.id;
        next = places.upper_bound(entry);
    }

    return true;
}

bool Downloader::TakePiece(Transfer& transfer, const PieceQueue::Entry& entry, uint64_t most) {
    const std::shared_ptr<FileGroup> group = entry.group->shared_from_this();
    const WantedPiece& piece = *entry.piece;

    if (this->m_store.IsWhole(piece.id)) {
        this->m_queue.Take(entry);
        group->m_bytesDone += piece.size;
        this->EndPieceOf(group, true);
        return true;
    }

    if (const auto known = this->m_wants.find(piece.id); known != this->m_wants.end()) {
        Want& want = *known->second;

        // What was gathered goes first: the group may end here.
        if (!this->HasRoom(want) && !transfer.wants.empty()) {
            return false;
        }

        this->m_queue.Take(entry);
        group->m_bytesDone += want.credited;
        want.groups.push_back(group);

        if (!this->HasRoom(want)) {
            this->Park(want);
        }

        return true;
    }

    auto want = std::make_unique<Want>(piece, Arrival(this->m_store, piece.id, piece.size));
    want->progress = this->m_progress;
    want->base = want->reached = want->arrival.GetNext();

    // Before its bytes are asked for.
    if (!this->HasRoom(*want)) {
        if (!transfer.wants.empty()) {
            return false;
        }

        this->LookAtRoom(Clock::now());

        if (!this->m_room) {
            this->TakeDiskFull();
            return false;
        }
    }

    const bool hasRoom = this->HasRoom(*want);

    if (hasRoom && !this->AddTo(transfer, *want, most)) {
        return false;
    }

    this->m_queue.Take(entry);
    want->groups.push_back(group);
    Want& held = this->Hold(std::move(want));

    if (!hasRoom) {
        this->Park(held);
    }

    return true;
}

void Downloader::GatherAgain(Transfer& transfer, Want& first, uint64_t most, Clock::time_point now) {
    std::vector<Want*> next;

    for (Want* const want : this->m_idle) {
        if (this->IsReady(*want, now) && want->piece.archive == first.piece.archive && want->piece.offset > first.piece.offset) {
            next.push_back(want);
        }
    }

    std::ranges::sort(next, {}, [](const Want* want) { return want->piece.offset; });
    this->AddTo(transfer, first, most);

    for (Want* const want : next) {
        if (!this->AddTo(transfer, *want, most)) {
            return;
        }
    }
}

Downloader::Want& Downloader::Hold(std::unique_ptr<Want> want) {
    Want& held = *this->m_wants.emplace(want->piece.id, std::move(want)).first->second;

    if (!held.transfer) {
        this->m_idle.insert(&held);
    }

    return held;
}

void Downloader::Forget(Want& want) {
    this->m_idle.erase(&want);
    this->m_wants.erase(this->m_wants.find(want.piece.id));
}

void Downloader::Begin(std::unique_ptr<Transfer> transfer, Clock::time_point now) {
    // After a rest the servers are not judged by when they were last heard of.
    if (this->m_transfers.empty() && !this->m_failures) {
        this->m_lastProgress = now;
    }

    transfer->server = transfer->isProbe ? this->m_server : this->ServerFor(*transfer->wants.front());
    transfer->watched = now;
    transfer->watchedTotal = this->m_received;
    transfer->isLarge = transfer->isWhole || transfer->end - transfer->from > PieceQueue::SMALL;
    const std::optional<HttpRange> range = transfer->isWhole ? std::nullopt : std::optional(HttpRange{ transfer->from, transfer->end });
    transfer->exchange = this->m_session.Start(this->m_place.servers[transfer->server], this->PathOf(*transfer), range, this->m_mailbox);
    this->m_transfers.push_back(std::move(transfer));

    if (!this->m_transfers.back()->exchange) {
        this->Fail(*this->m_transfers.back(), Trouble::Server, "the system refuses the connection");
    }
}

void Downloader::StartProbe(Clock::time_point now) {
    auto probe = std::make_unique<Transfer>();
    probe->file = this->m_place.config;
    probe->isWhole = true;
    probe->isProbe = true;
    this->Begin(std::move(probe), now);
}

void Downloader::Credit(Want& want, uint64_t bytes) {
    for (const std::shared_ptr<FileGroup>& group : want.groups) {
        // It may be less than before: the sum wraps around as it should.
        group->m_bytesDone += bytes - want.credited;

        if (group->m_isAwaited) {
            group->Tell();
        }
    }

    want.credited = bytes;
}

void Downloader::Detach(Want& want) {
    if (want.transfer) {
        std::ranges::replace(want.transfer->wants, &want, nullptr);
        want.transfer = nullptr;
        this->m_idle.insert(&want);
    }
}

void Downloader::EndWant(Want& want, bool isHere) {
    Credit(want, isHere ? want.arrival.GetNext() - want.base : 0);
    this->Detach(want);
    const std::vector<std::shared_ptr<FileGroup>> groups = std::move(want.groups);
    this->Forget(want);

    for (const std::shared_ptr<FileGroup>& group : groups) {
        this->EndPieceOf(group, isHere);
    }
}

void Downloader::Park(Want& want) {
    this->Detach(want);
    Credit(want, want.arrival.GetNext() - want.base);

    // Somebody made room meanwhile.
    if (this->HasRoom(want)) {
        return;
    }

    this->SetTrouble("there is no room on the disk for the file " + want.piece.id.key.Text() + " of " + std::to_string((want.piece.size >> 20) + 1) + " MB");
    const std::vector<std::shared_ptr<FileGroup>> groups = want.groups;

    for (const std::shared_ptr<FileGroup>& group : groups) {
        if (group->m_isAwaited) {
            this->FailGroup(group);
        }
    }
}

void Downloader::StartAgain(Want& want) {
    Credit(want, 0);
    this->Detach(want);
    want.arrival.Leave();
    want.base = want.reached = 0;
}

void Downloader::EndPieceOf(const std::shared_ptr<FileGroup>& group, bool isHere) {
    group->m_failed += !isHere;

    if (!--group->m_left) {
        this->EndGroup(group, group->m_failed ? GroupState::Failed : GroupState::Here);
    }
}

void Downloader::EndGroup(const std::shared_ptr<FileGroup>& group, GroupState state) {
    // The one given may be the one in the list.
    const std::shared_ptr<FileGroup> ended = group;
    this->m_groups.erase(ended);
    ended->EndWith(state);
}

void Downloader::LeaveGroup(const std::shared_ptr<FileGroup>& group) {
    // Those behind it were never looked at.
    const std::span<const WantedPiece> looked = std::span(group->m_missing).first(group->m_next);
    this->m_queue.Remove(*group);
    this->m_groups.erase(group);

    for (const WantedPiece& piece : looked) {
        const auto found = this->m_wants.find(piece.id);

        if (found == this->m_wants.end()) {
            continue;
        }

        Want& want = *found->second;

        if (std::erase(want.groups, group) && want.groups.empty()) {
            want.arrival.Keep();
            this->Detach(want);
            this->Forget(want);
        }
    }

    for (const auto& transfer : this->m_transfers) {
        if (!transfer->isOver && !transfer->isProbe && !transfer->IsWanted() && (transfer->isWhole || transfer->at < transfer->end)) {
            this->EndTransfer(*transfer);
        }
    }
}

void Downloader::FailGroup(const std::shared_ptr<FileGroup>& group) {
    this->LeaveGroup(group);
    group->EndWith(GroupState::Failed);
}

void Downloader::FailAwaited() {
    const std::set<std::shared_ptr<FileGroup>> groups = this->m_groups;

    for (const std::shared_ptr<FileGroup>& group : groups) {
        if (group->m_isAwaited) {
            this->FailGroup(group);
        }
    }
}

// ---- A transfer

std::string Downloader::PathOf(const Transfer& transfer) const {
    const std::string name = transfer.file.Text();
    return "/" + this->m_place.path + (transfer.kind == SourceKind::Config ? "/config/" : "/data/") + name.substr(0, 2) + "/" + name.substr(2, 2) + "/" + name + (transfer.kind == SourceKind::Index ? ".index" : "");
}

const Downloader::Transfer* Downloader::FindOnly() const {
    uint64_t held = 0;

    for (const Want* const want : this->m_idle) {
        held += want->arrival.GetHeld();
    }

    // Of a transfer only the piece it is at has begun.
    for (const auto& transfer : this->m_transfers) {
        const Want* const want = transfer->current < transfer->wants.size() ? transfer->wants[transfer->current] : nullptr;
        held += want ? want->arrival.GetHeld() : 0;
    }

    const Transfer* only = nullptr;

    // The oldest of the first ones, so that it stays the same until it has all.
    for (const auto& transfer : this->m_transfers) {
        if (held > this->m_options.mostHeld && !transfer->isOver && transfer->isAnswered && (!only || transfer->urgency < only->urgency)) {
            only = transfer.get();
        }
    }

    return only;
}

void Downloader::ReadOn(Clock::time_point now) {
    const double limit = static_cast<double>(this->m_limit.load());
    // No more than a quarter of a second is saved up.
    const double most = std::max(limit / 4.0, 1.0);
    this->m_allowance = std::min(this->m_allowance + limit * SecondsOf(now - this->m_allowanceTime), most);
    this->m_allowanceTime = now;
    std::vector<Transfer*> waiting;

    for (const auto& transfer : this->m_transfers) {
        // It changes with the groups that ask for the same pieces.
        if (transfer->IsWanted()) {
            transfer->urgency = UrgencyOf(*transfer);
        }

        if (!transfer->isOver && transfer->isAnswered && !transfer->asked) {
            waiting.push_back(transfer.get());
        }
    }

    const Transfer* const only = this->FindOnly();

    // The one that waited longest first, among equals.
    std::ranges::sort(waiting, {}, [](const Transfer* transfer) { return std::tuple(transfer->urgency, transfer->watched); });

    for (Transfer* const transfer : waiting) {
        uint32_t count = ONE_READ;

        // The failure of one before it may have ended it.
        if (transfer->isOver) {
            continue;
        }

        // Not a byte at a time either. That it is held up is no silence of the server.
        if ((only && transfer != only) || (limit > 0 && this->m_allowance < std::min(most / 2.0, 16384.0))) {
            transfer->watched = now;
            transfer->watchedReceived = transfer->received;
            transfer->watchedTotal = this->m_received;
            continue;
        }

        if (limit > 0) {
            count = static_cast<uint32_t>(std::clamp(this->m_allowance, 1.0, static_cast<double>(ONE_READ)));
            this->m_allowance -= count;
        }

        transfer->asked = count;

        if (!transfer->exchange->Read(count)) {
            this->Fail(*transfer, Trouble::Server, "the system refuses the connection");
        }
    }
}

void Downloader::TakeAnswer(Transfer& transfer) {
    const HttpAnswer answer = transfer.exchange->GetAnswer();
    const std::string said = this->m_place.servers[transfer.server].Text() + " answers " + std::to_string(answer.status);
    transfer.isAnswered = true;
    this->m_manners[transfer.server].isShared = answer.isShared;

    if (answer.status == 404 || answer.status == 410 || answer.status == 416) {
        this->Fail(transfer, transfer.isProbe ? Trouble::Server : Trouble::NotThere, said + " for the file " + transfer.file.Text());
        return;
    }

    if (answer.status == 429 || answer.status == 503) {
        this->Fail(transfer, transfer.isProbe ? Trouble::Server : this->TakeRefusal(transfer, Clock::now()), said);
        return;
    }

    if (answer.status != (transfer.isWhole ? 200u : 206u)) {
        const bool isElsewhere = answer.status >= 300 && answer.status < 400;
        this->Fail(transfer, Trouble::Server, said + (isElsewhere ? ", another address, which is not followed" : answer.status == 200 ? " to a question for a part of a file" : ""));
        return;
    }

    if (transfer.isProbe) {
        this->EndTransfer(transfer);
        this->MakeProgress();
        return;
    }

    if (transfer.isWhole) {
        if (answer.length && *answer.length > Arrival::MostOf(transfer.kind)) {
            this->Fail(transfer, Trouble::Wrong, "the file " + transfer.file.Text() + " is too large");
        }

        return;
    }

    if (answer.range != HttpRange{ transfer.from, transfer.end } || (answer.length && *answer.length != transfer.end - transfer.from)) {
        this->Fail(transfer, Trouble::Server, said + " with another part of the file than the one asked for");
    }
}

void Downloader::CountReceived(const Want& want, uint32_t count) {
    const std::vector<std::shared_ptr<FileGroup>> groups = want.groups;

    for (const std::shared_ptr<FileGroup>& group : groups) {
        group->m_received += count;

        if (group->m_received > group->m_mostReceived) {
            this->SetTrouble(this->m_place.servers.front().Text() + " has larger lists than any storage");
            this->FailGroup(group);
        }
    }
}

void Downloader::TakeBytes(Transfer& transfer, uint32_t count) {
    this->m_allowance += transfer.asked - std::min(transfer.asked, count);
    transfer.asked = 0;
    transfer.received += count;
    this->m_received += count;

    if (transfer.received - transfer.signOfLife >= SIGN_OF_LIFE) {
        transfer.signOfLife = transfer.received;
        this->MakeProgress();
    }

    if (!count) {
        if (transfer.isWhole && transfer.IsWanted()) {
            Want& want = *transfer.wants.front();
            this->TakeState(transfer, want, want.arrival.End());
            this->EndTransfer(transfer);
        } else if (transfer.at < transfer.end) {
            this->Fail(transfer, Trouble::Server, "the server ends before the end of the file");
        } else {
            this->EndTransfer(transfer);
        }

        return;
    }

    if (transfer.isWhole && transfer.IsWanted()) {
        this->CountReceived(*transfer.wants.front(), count);

        if (transfer.isOver) {
            return;
        }
    }

    if (!transfer.isWhole && count > transfer.end - transfer.at) {
        this->Fail(transfer, Trouble::Server, "the server sends more than was asked for");
        return;
    }

    this->Deliver(transfer, transfer.exchange->GetBytes(count));

    // Nothing more is wanted of it. One that is at its end is left to say so: its connection is then free for the next.
    if (!transfer.isOver && !transfer.IsWanted() && (transfer.isWhole || transfer.at < transfer.end)) {
        this->EndTransfer(transfer);
    }
}

void Downloader::Deliver(Transfer& transfer, Bytes bytes) {
    while (!bytes.empty() && !transfer.isOver && transfer.current < transfer.wants.size()) {
        Want* const want = transfer.wants[transfer.current];

        if (!want) {
            transfer.current++;
            continue;
        }

        const uint64_t start = transfer.isWhole ? transfer.at : want->piece.offset + want->arrival.GetNext();

        if (transfer.at < start) {
            const size_t skipped = static_cast<size_t>(std::min<uint64_t>(bytes.size(), start - transfer.at));
            transfer.at += skipped;
            bytes = bytes.subspan(skipped);
            continue;
        }

        const uint64_t left = transfer.isWhole ? bytes.size() : static_cast<uint64_t>(want->piece.offset) + want->arrival.GetSize() - transfer.at;
        const Bytes part = bytes.first(static_cast<size_t>(std::min<uint64_t>(bytes.size(), left)));
        transfer.at += part.size();
        bytes = bytes.subspan(part.size());
        this->TakeState(transfer, *want, want->arrival.Take(part));
    }

    transfer.at += bytes.size();
}

void Downloader::TakeState(Transfer& transfer, Want& want, ArrivalState state) {
    if (want.arrival.IsDropped()) {
        this->StartAgain(want);
        return;
    }

    switch (state) {
        case ArrivalState::More:
            // It comes: the server does not always refuse it.
            want.refused = 0;
            Credit(want, want.arrival.GetNext() - want.base);
            break;
        case ArrivalState::Whole:
            this->m_fullTimes = 0;
            this->MakeProgress();
            this->EndWant(want, true);
            break;
        case ArrivalState::Wrong:
            this->SetTrouble(this->m_place.servers[transfer.server].Text() + " sends wrong bytes for the file " + want.piece.id.key.Text());
            this->FailWant(want, Trouble::Wrong, transfer.server, Clock::now());
            break;
        case ArrivalState::NoRoom:
            this->LookAtRoom(Clock::now());

            // Without a list nothing else is worth its room.
            if (!this->m_room || !want.piece.size) {
                this->TakeDiskFull();
            } else {
                this->Park(want);
            }
            break;
        case ArrivalState::NotWritten:
            this->TakeDiskFull();
            break;
        case ArrivalState::NoMemory:
            this->SetTrouble("there is too little memory for the file " + want.piece.id.key.Text());
            this->EndWant(want, false);
            break;
    }
}

void Downloader::EndTransfer(Transfer& transfer) {
    for (Want* const want : transfer.wants) {
        if (want) {
            want->transfer = nullptr;
            this->m_idle.insert(want);
        }
    }

    transfer.wants.clear();
    transfer.exchange.reset();
    transfer.isOver = true;
}

void Downloader::Fail(Transfer& transfer, Trouble trouble, const std::string& reason) {
    const Clock::time_point now = Clock::now();
    const std::vector<Want*> wants = transfer.wants;
    this->SetTrouble(reason);
    this->EndTransfer(transfer);

    for (Want* const want : wants) {
        if (want) {
            this->FailWant(*want, trouble, transfer.server, now);
        }
    }

    if (trouble == Trouble::Server || trouble == Trouble::Busy) {
        this->Pause(now);
    }
}

Downloader::Trouble Downloader::TakeRefusal(const Transfer& transfer, Clock::time_point now) {
    // Those that were refused together count once.
    if (now < this->m_nextStart) {
        return Trouble::Busy;
    }

    const auto atOnce = static_cast<size_t>(std::ranges::count_if(this->m_transfers, [](const auto& one) { return !one->isOver; }));

    // It is not their number.
    if (atOnce < 2) {
        return Trouble::Server;
    }

    Manners& manners = this->m_manners[transfer.server];

    // Others came since these were refused before. A few such are at fault themselves; with many it is the number all the same.
    if (std::ranges::all_of(transfer.wants, [&](const Want* want) { return !want || (want->refused && want->progress != this->m_progress); })) {
        manners.again = now - std::exchange(manners.refusedAgain, now) < FIRST_PAUSE ? manners.again + 1 : 1;

        if (manners.again <= std::max<size_t>(1, atOnce / AGAIN_SHARE)) {
            return Trouble::Refused;
        }
    }

    manners.most = std::max<size_t>(1, std::min(atOnce, manners.most) / 2);
    manners.grown = now;
    return Trouble::Busy;
}

void Downloader::LetGrow(Clock::time_point now) {
    for (Manners& manners : this->m_manners) {
        if (manners.most < MOST_SHARED && now - manners.grown >= GROW_STEP) {
            const auto steps = (now - manners.grown) / GROW_STEP;
            manners.most = std::min(MOST_SHARED, manners.most + static_cast<size_t>(steps));
            manners.grown += steps * GROW_STEP;
        }
    }
}

void Downloader::Pause(Clock::time_point now) {
    // Those that were cut together count once.
    if (now >= this->m_nextStart) {
        this->m_nextStart = now + PauseOf(++this->m_failures);
        this->m_server = (this->m_server + 1) % this->m_place.servers.size();
    }

    this->LookIfUnreachable(now);
}

void Downloader::LookIfUnreachable(Clock::time_point now) {
    if (this->m_failures && this->m_state == DownloadState::Online && now - this->m_lastProgress >= this->m_options.patience) {
        this->m_state = DownloadState::Unreachable;
        this->FailAwaited();
    }
}

void Downloader::FailWant(Want& want, Trouble trouble, size_t server, Clock::time_point now) {
    uint32_t most = MOST_WRONG;
    this->Detach(want);
    Credit(want, want.arrival.GetNext() - want.base);

    switch (trouble) {
        case Trouble::Busy:
        case Trouble::Refused:
            want.failedAt = server;
            want.refused += !want.refused || this->m_progress != want.progress;
            want.progress = this->m_progress;
            want.notBefore = now + std::min(PauseOf(want.refused), LONGEST_BUSY);

            if (want.refused >= MOST_BUSY) {
                this->EndWant(want, false);
            }
            return;
        case Trouble::NotThere:
            want.absentAt |= 1u << server;

            if (static_cast<size_t>(std::popcount(want.absentAt)) == this->m_place.servers.size()) {
                for (const std::shared_ptr<FileGroup>& group : want.groups) {
                    group->m_absent++;
                }

                this->EndWant(want, false);
                return;
            }
            break;
        case Trouble::Wrong:
            want.failedAt = server;
            want.tries++;
            want.notBefore = now + PauseOf(want.tries);
            break;
        case Trouble::Server: {
            // Half of what is missing each time is a bad line, that ends all the same. While nothing comes at all, the fault is not of this piece.
            const uint64_t next = want.arrival.GetNext();
            const uint64_t missing = std::max<uint64_t>(want.arrival.GetSize(), next) - std::min(want.reached, next);
            const bool isOnItsWay = next > want.reached && next - want.reached >= std::min(SIGN_OF_LIFE, missing / 2);
            most = MOST_REFUSED;
            want.failedAt = server;
            want.tries += this->m_progress != want.progress && !isOnItsWay;
            want.progress = this->m_progress;
            want.reached = next;
            break;
        }
    }

    if (want.tries >= most) {
        this->EndWant(want, false);
    }
}

void Downloader::WatchQuiet(Clock::time_point now) {
    // By number: a failure may end others.
    for (size_t i = 0; i < this->m_transfers.size(); i++) {
        Transfer& transfer = *this->m_transfers[i];

        if (transfer.isOver || now - transfer.watched < this->m_options.quiet) {
            continue;
        }

        if (transfer.received - transfer.watchedReceived < LEAST_BYTES) {
            // Many share a slow line: none of them gets much then, and it is no silence while they get something together.
            const uint64_t total = this->m_received - transfer.watchedTotal;

            if (total < LEAST_BYTES || total >= LEAST_BYTES * this->m_transfers.size() || ++transfer.excused > MOST_EXCUSED) {
                this->Fail(transfer, Trouble::Server, "the server does not answer");
                continue;
            }
        }

        // On a slow line a large piece takes long, and nothing else shows that the server is there.
        this->m_lastProgress = now;
        transfer.watched = now;
        transfer.watchedReceived = transfer.received;
        transfer.watchedTotal = this->m_received;
    }
}

void Downloader::Excuse(Clock::duration time) {
    const Clock::time_point now = Clock::now();
    this->m_lastProgress = std::min(this->m_lastProgress + time, now);

    for (const auto& transfer : this->m_transfers) {
        transfer->watched = std::min(transfer->watched + time, now);
    }
}

void Downloader::MakeProgress() {
    this->m_progress++;
    this->m_failures = 0;
    this->m_lastProgress = Clock::now();

    if (this->m_state == DownloadState::Unreachable) {
        this->m_state = DownloadState::Online;
    }
}

void Downloader::TakeDiskFull() {
    for (const auto& transfer : this->m_transfers) {
        if (!transfer->isOver) {
            this->EndTransfer(*transfer);
        }
    }

    this->SetTrouble("the disk is full, or takes no more files");
    this->m_state = DownloadState::DiskFull;
    this->m_nextStart = Clock::now() + PauseOf(++this->m_fullTimes);
    this->FailAwaited();
}

} // namespace Casc
