#include "engine/casc/download/FileGroup.h"
#include <algorithm>
#include <tuple>
#include "engine/casc/NameHash.h"
#include "engine/casc/download/Downloader.h"

namespace Casc {

/// How often a thread that waits asks whether it still should.
static constexpr std::chrono::milliseconds LOOK(50);

bool FileList::AddName(std::string_view name) {
    CatalogueEntry entry;

    if (!this->m_storage.GetCatalogue().FindName(NameHash(name), this->m_language, entry)) {
        return false;
    }

    this->Add(entry);
    return true;
}

bool FileList::AddNumber(uint32_t number) {
    CatalogueEntry entry;

    if (!this->m_storage.GetCatalogue().FindNumber(number, this->m_language, entry)) {
        return false;
    }

    this->Add(entry);
    return true;
}

void FileList::Add(const CatalogueEntry& entry) {
    const StoredPlace place = this->m_storage.PlaceOf(entry);
    this->m_pieces.push_back({ { SourceKind::Data, place.key }, place.packedSize, place.archive, place.offset });
}

FileGroup::FileGroup(std::vector<WantedPiece> pieces, const PieceStore& store, std::shared_ptr<DownloadInbox> inbox) : m_missing(std::move(pieces)), m_inbox(std::move(inbox)) {
    std::erase_if(this->m_missing, [&](const WantedPiece& piece) { return store.IsWhole(piece.id); });
    const auto place = [](const WantedPiece& piece) { return std::tie(piece.archive, piece.offset, piece.id); };
    std::ranges::sort(this->m_missing, {}, place);
    const auto twice = std::ranges::unique(this->m_missing, {}, place);
    this->m_missing.erase(twice.begin(), twice.end());
    this->m_left = this->m_missing.size();

    for (const WantedPiece& piece : this->m_missing) {
        const Piece* const part = store.Find(piece.id);
        this->m_bytes += piece.size - std::min(piece.size, part ? part->good.load() : 0);
    }
}

void FileGroup::SetPriority(Priority priority) {
    this->m_priority = priority;
    this->m_inbox->Rank(this->shared_from_this());
}

void FileGroup::Cancel() {
    this->m_inbox->Cancel(this->shared_from_this());
}

void FileGroup::Wait() {
    this->WaitUntil([] { return false; });
}

void FileGroup::WaitUntil(const std::function<bool()>& isEnough, const std::function<bool()>& goesOn) {
    std::unique_lock lock(this->m_lock);
    const auto isOver = [&] { return this->m_isTold || isEnough(); };

    if (!goesOn) {
        this->m_changed.wait(lock, isOver);
        return;
    }

    while (!this->m_changed.wait_for(lock, LOOK, isOver)) {
        // It may end the source, which tells every group.
        lock.unlock();

        if (!goesOn()) {
            return;
        }

        lock.lock();
    }
}

void FileGroup::Tell() {
    // Somebody who found nothing to go on with holds the lock until it sleeps.
    { const std::scoped_lock lock(this->m_lock); }
    this->m_changed.notify_all();
}

void FileGroup::SetEnd(GroupEnd end) {
    {
        const std::scoped_lock lock(this->m_lock);

        if (!this->m_isEnding) {
            this->m_end = std::move(end);
            return;
        }
    }

    end(*this);
}

void FileGroup::EndWith(GroupState state) {
    GroupState before = this->GetState();

    do {
        if (before >= GroupState::Here) {
            return;
        }
    } while (!this->m_state.compare_exchange_weak(before, state));

    GroupEnd end;
    {
        const std::scoped_lock lock(this->m_lock);
        this->m_isEnding = true;
        end.swap(this->m_end);
    }

    if (end) {
        end(*this);
        // What it holds is let go of before anybody hears of the end.
        end = {};
    }

    {
        const std::scoped_lock lock(this->m_lock);
        this->m_isTold = true;
    }
    this->m_changed.notify_all();
}

} // namespace Casc
