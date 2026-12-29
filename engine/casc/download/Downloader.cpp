#include "engine/casc/download/Downloader.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <tuple>

namespace Casc {

namespace {

using std::chrono::milliseconds;

/// What one read of an answer takes at most.
constexpr uint32_t ONE_READ = 128 << 10;
/// One question asks for what a connection brings in about a second, so that what becomes urgent does not wait long, within these.
constexpr uint64_t LEAST_BATCH = 256 << 10;
constexpr uint64_t FIRST_BATCH = 1 << 20;
constexpr uint64_t MOST_BATCH = 8 << 20;
constexpr size_t MOST_PIECES = 512;
/// Bytes nobody asked for between two pieces, taken along: less than another question costs.
constexpr uint64_t MOST_GAP = 32 << 10;
/// Less than this in the quiet time is silence, and this much is a sign of life.
constexpr uint64_t LEAST_BYTES = 16 << 10;
constexpr uint64_t SIGN_OF_LIFE = 64 << 10;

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
};

struct Downloader::Transfer {
    std::unique_ptr<HttpExchange> exchange;
    /// In the order of their places; null for one that has all it gets here.
    std::vector<Want*> wants;
    size_t current = 0;
    SourceKind kind = SourceKind::Config;
    Key file;
    size_t server = 0;
    Priority priority = Priority::Rest;
    /// The whole file is asked for, its size is not known.
    bool isWhole = false;
    bool isProbe = false;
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
    Clock::time_point answered;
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
        this->Post({ group, nullptr });
    }
}

void DownloadInbox::Cancel(const std::shared_ptr<FileGroup>& group) {
    if (!group->HasEnded()) {
        this->Post({ nullptr, group });
    }
}

void DownloadInbox::Drop(const Piece& piece) {
    this->Post({ nullptr, nullptr, &piece });
}

// ---- The thread

Downloader::Downloader(HttpSession& session, PieceStore& store, ServerPlace place, DownloadOptions options) : m_session(session), m_store(store), m_place(std::move(place)), m_options(options), m_mailbox(std::make_shared<Mailbox>()), m_inbox(std::make_shared<DownloadInbox>(m_mailbox)) {
    this->m_lastProgress = this->m_nextStart = this->m_allowanceTime = this->m_speedTime = Clock::now();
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

        while (this->StartNext(now)) {
        }

        this->ReadOn(now);
        this->m_isShort = std::ranges::any_of(this->m_wants, [&](const auto& one) { return !this->HasRoom(*one.second); });

        if (!this->m_store.IsSettled() && now >= this->m_store.GetSettleTime()) {
            this->m_store.Settle();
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

    this->m_wants.clear();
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
        this->m_groups.push_back(message.started ? message.started : message.cancelled);
    }

    for (const std::shared_ptr<FileGroup>& group : this->m_groups) {
        if (group) {
            group->EndWith(GroupState::Cancelled);
        }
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
        } else if (message.cancelled) {
            this->LeaveGroup(message.cancelled);
            message.cancelled->EndWith(GroupState::Cancelled);
        } else if (message.started->m_missing.empty()) {
            message.started->EndWith(GroupState::Here);
        } else if (message.started->m_isAwaited && this->m_state != DownloadState::Online) {
            message.started->EndWith(GroupState::Failed);
        } else if (!message.started->HasEnded()) {
            this->m_groups.push_back(message.started);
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

    for (const auto& [id, want] : this->m_wants) {
        if (!want->transfer && want->notBefore > now) {
            by(want->notBefore);
        }
    }

    if (!this->m_store.IsSettled()) {
        by(this->m_store.GetSettleTime());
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

Priority Downloader::PriorityOf(const Want& want) {
    Priority first = Priority::Rest;

    for (const std::shared_ptr<FileGroup>& group : want.groups) {
        first = std::min(first, group->m_priority.load());
    }

    return first;
}

Priority Downloader::PriorityOf(const Transfer& transfer) {
    Priority first = Priority::Rest;

    for (const Want* const want : transfer.wants) {
        first = std::min(first, want ? PriorityOf(*want) : Priority::Rest);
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
    double rate = this->m_rate;

    if (const uint64_t limit = this->m_limit) {
        rate = std::min(rate > 0 ? rate : static_cast<double>(limit), static_cast<double>(limit) / this->m_place.connections);
    }

    return rate > 0 ? std::clamp(static_cast<uint64_t>(rate), LEAST_BATCH, MOST_BATCH) : FIRST_BATCH;
}

bool Downloader::StartNext(Clock::time_point now) {
    if (now < this->m_nextStart || this->m_transfers.size() >= this->m_place.connections) {
        return false;
    }

    if (this->m_state != DownloadState::Online) {
        if (this->m_state == DownloadState::Unreachable && this->m_transfers.empty()) {
            this->StartProbe(now);
        }

        return false;
    }

    // What was cut goes before what is new, and the start of an archive before its end.
    Want* want = nullptr;
    Priority priority = Priority::Rest;
    size_t parked = 0;
    const auto rankOf = [](const Want& one) { return std::tuple(PriorityOf(one), one.piece.archive, one.piece.offset); };

    for (const auto& [id, one] : this->m_wants) {
        parked += !this->HasRoom(*one);

        if (this->IsReady(*one, now) && (!want || rankOf(*one) < rankOf(*want))) {
            want = one.get();
            priority = PriorityOf(*one);
        }
    }

    std::shared_ptr<FileGroup> group;

    for (const std::shared_ptr<FileGroup>& one : this->m_groups) {
        if (one->m_next < one->m_missing.size() && (parked < MOST_PARKED || one->m_isAwaited) && ((!want && !group) || one->m_priority < priority)) {
            group = one;
            priority = one->m_priority;
        }
    }

    // One connection is left free for what a thread waits for.
    const bool isLast = this->m_place.connections > 1 && this->m_transfers.size() + 1 == this->m_place.connections;

    if ((!want && !group) || (isLast && priority != Priority::Now)) {
        return false;
    }

    auto transfer = std::make_unique<Transfer>();
    transfer->priority = priority;

    if (group) {
        this->Gather(*transfer, group);
    } else {
        this->GatherAgain(*transfer, *want, now);
    }

    // The group had nothing but what others brought or ask for already.
    if (!transfer->wants.empty()) {
        this->Begin(std::move(transfer), now);
    }

    return true;
}

bool Downloader::AddTo(Transfer& transfer, Want& want) const {
    const uint64_t most = this->GetBatch();
    const uint32_t size = want.arrival.GetSize();
    const uint64_t start = want.piece.offset + want.arrival.GetNext();
    const uint64_t end = static_cast<uint64_t>(want.piece.offset) + size;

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
    } else if (transfer.isWhole || !size || transfer.file != want.piece.archive || transfer.kind != want.piece.id.kind || start != want.piece.offset || start < transfer.end || start - transfer.end > MOST_GAP || end - transfer.from > most || transfer.wants.size() >= MOST_PIECES) {
        return false;
    } else {
        transfer.end = end;
    }

    transfer.wants.push_back(&want);
    want.transfer = &transfer;
    return true;
}

void Downloader::Gather(Transfer& transfer, const std::shared_ptr<FileGroup>& group) {
    while (group->m_next < group->m_missing.size()) {
        const WantedPiece& piece = group->m_missing[group->m_next];

        if (this->m_store.IsWhole(piece.id)) {
            group->m_next++;
            group->m_bytesDone += piece.size;
            this->EndPieceOf(group, true);
            continue;
        }

        if (const auto known = this->m_wants.find(piece.id); known != this->m_wants.end()) {
            Want& want = *known->second;

            // What was gathered goes first: the group may end here.
            if (!this->HasRoom(want) && !transfer.wants.empty()) {
                return;
            }

            group->m_next++;
            group->m_bytesDone += want.credited;
            want.groups.push_back(group);

            if (!this->HasRoom(want)) {
                this->Park(want);

                if (group->HasEnded()) {
                    return;
                }
            }

            continue;
        }

        auto want = std::make_unique<Want>(piece, Arrival(this->m_store, piece.id, piece.size));
        want->progress = this->m_progress;
        want->base = want->reached = want->arrival.GetNext();

        // Before its bytes are asked for.
        if (!this->HasRoom(*want)) {
            if (!transfer.wants.empty()) {
                return;
            }

            this->LookAtRoom(Clock::now());

            if (!this->m_room) {
                this->TakeDiskFull();
                return;
            }
        }

        if (!this->HasRoom(*want)) {
            Want& parked = *this->m_wants.emplace(piece.id, std::move(want)).first->second;
            group->m_next++;
            parked.groups.push_back(group);
            this->Park(parked);

            if (group->HasEnded()) {
                return;
            }

            continue;
        }

        if (!this->AddTo(transfer, *want)) {
            return;
        }

        group->m_next++;
        want->groups.push_back(group);
        this->m_wants.emplace(piece.id, std::move(want));
    }
}

void Downloader::GatherAgain(Transfer& transfer, Want& first, Clock::time_point now) {
    std::vector<Want*> next;

    for (const auto& [id, want] : this->m_wants) {
        if (this->IsReady(*want, now) && want->piece.archive == first.piece.archive && want->piece.offset > first.piece.offset) {
            next.push_back(want.get());
        }
    }

    std::ranges::sort(next, {}, [](const Want* want) { return want->piece.offset; });
    this->AddTo(transfer, first);

    for (Want* const want : next) {
        if (!this->AddTo(transfer, *want)) {
            return;
        }
    }
}

void Downloader::Begin(std::unique_ptr<Transfer> transfer, Clock::time_point now) {
    // After a rest the servers are not judged by when they were last heard of.
    if (this->m_transfers.empty() && !this->m_failures) {
        this->m_lastProgress = now;
    }

    transfer->server = transfer->isProbe ? this->m_server : this->ServerFor(*transfer->wants.front());
    transfer->watched = now;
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
    }
}

void Downloader::EndWant(Want& want, bool isHere) {
    Credit(want, isHere ? want.arrival.GetNext() - want.base : 0);
    Detach(want);
    const std::vector<std::shared_ptr<FileGroup>> groups = std::move(want.groups);
    this->m_wants.erase(this->m_wants.find(want.piece.id));

    for (const std::shared_ptr<FileGroup>& group : groups) {
        this->EndPieceOf(group, isHere);
    }
}

void Downloader::Park(Want& want) {
    Detach(want);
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
    Detach(want);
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
    std::erase(this->m_groups, ended);
    ended->EndWith(state);
}

void Downloader::LeaveGroup(const std::shared_ptr<FileGroup>& group) {
    std::erase(this->m_groups, group);

    for (auto it = this->m_wants.begin(); it != this->m_wants.end();) {
        Want& want = *it->second;

        if (!std::erase(want.groups, group) || !want.groups.empty()) {
            ++it;
            continue;
        }

        want.arrival.Keep();
        Detach(want);
        it = this->m_wants.erase(it);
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
    const std::vector<std::shared_ptr<FileGroup>> groups = this->m_groups;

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

    for (const auto& [id, want] : this->m_wants) {
        held += want->arrival.GetHeld();
    }

    const Transfer* only = nullptr;

    // The oldest of the first ones, so that it stays the same until it has all.
    for (const auto& transfer : this->m_transfers) {
        if (held > this->m_options.mostHeld && !transfer->isOver && transfer->isAnswered && (!only || transfer->priority < only->priority)) {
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
            transfer->priority = PriorityOf(*transfer);
        }

        if (!transfer->isOver && transfer->isAnswered && !transfer->asked) {
            waiting.push_back(transfer.get());
        }
    }

    const Transfer* const only = this->FindOnly();

    // The one that waited longest first, among equals.
    std::ranges::sort(waiting, {}, [](const Transfer* transfer) { return std::tuple(transfer->priority, transfer->watched); });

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
    transfer.answered = Clock::now();

    if (answer.status == 404 || answer.status == 410 || answer.status == 416) {
        this->Fail(transfer, transfer.isProbe ? Trouble::Server : Trouble::NotThere, said + " for the file " + transfer.file.Text());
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
        }
    }

    if (const double seconds = SecondsOf(Clock::now() - transfer.answered); transfer.isAnswered && transfer.received >= LEAST_BYTES && seconds > 0) {
        const double rate = static_cast<double>(transfer.received) / seconds;
        this->m_rate = this->m_rate > 0 ? (this->m_rate + rate) / 2 : rate;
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

    if (trouble == Trouble::Server) {
        this->Pause(now);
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
    Detach(want);
    Credit(want, want.arrival.GetNext() - want.base);

    switch (trouble) {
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
            this->Fail(transfer, Trouble::Server, "the server does not answer");
            continue;
        }

        // On a slow line a large piece takes long, and nothing else shows that the server is there.
        this->m_lastProgress = now;
        transfer.watched = now;
        transfer.watchedReceived = transfer.received;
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
