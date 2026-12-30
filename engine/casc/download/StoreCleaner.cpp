#include "engine/casc/download/StoreCleaner.h"
#include <algorithm>
#include "engine/casc/Catalogue.h"
#include "engine/casc/Config.h"
#include "engine/casc/Utf8Path.h"
#include "engine/casc/download/Arrival.h"

namespace Casc {

namespace {

/// What is copied at once: the most a download may have to wait for.
constexpr uint32_t PART = 1 << 20;
/// What a small piece costs beside its bytes.
constexpr uint32_t LEAST_COST = 4096;
/// A file is emptied when one byte in so many of it is dead: each byte won costs three that are copied at most.
constexpr uint64_t DEAD_SHARE = 4;
/// Left free beside what is copied, above what the store leaves free anyway: cleaning never brings a download to a full disk.
constexpr uint64_t MARGIN = 256 << 20;
constexpr uint64_t MOST_TEXT = 1 << 20;

/** What the store has, for who reads the lists of a build. It keeps in mind which ones were read. */
class ListSource : public Source {
    public:
    ListSource(const PieceStore& store, LargeVector<PieceId>& opened, const std::function<bool()>& goesOn) : m_store(store), m_opened(opened), m_goesOn(goesOn) {}

    bool ReadCurrent(Key&, Key&, std::string& error) override {
        error = "it is not asked";
        return false;
    }

    std::string Describe() const override { return "the store"; }

    std::unique_ptr<SourceFile> Open(SourceKind kind, const Key& key) const override {
        const Piece* const piece = this->m_goesOn() ? this->m_store.Find({ kind, key }) : nullptr;

        // Who reads a stored file checks it.
        if (!piece || piece->good != piece->size || (kind != SourceKind::Data && !IsSound(*piece))) {
            return nullptr;
        }

        this->m_opened.push_back(piece->id);
        return std::make_unique<File>(*piece);
    }

    private:
    class File : public SourceFile {
        public:
        explicit File(const Piece& piece) : m_piece(piece) {}
        uint64_t GetSize() const override { return this->m_piece.size; }
        ReadResult ReadAt(uint64_t at, std::span<uint8_t> out) const override { return PieceStore::Read(this->m_piece, at, out) ? ReadResult::Read : ReadResult::Damaged; }

        private:
        const Piece& m_piece;
    };

    const PieceStore& m_store;
    LargeVector<PieceId>& m_opened;
    const std::function<bool()>& m_goesOn;
};

bool IsPlainFile(const std::filesystem::path& path) {
    std::error_code failed;
    return std::filesystem::symlink_status(path, failed).type() == std::filesystem::file_type::regular && !failed && std::filesystem::hard_link_count(path, failed) == 1 && !failed;
}

} // namespace

bool ReadBuilds(const std::filesystem::path& servers, ServerBuilds& builds) {
    std::error_code failed;
    builds.clear();

    for (std::filesystem::directory_iterator it(servers, failed), end; !failed && it != end; it.increment(failed)) {
        const std::string name = TextOf(it->path().filename());

        if (Key key; !Key::Parse(name, key)) {
            continue;
        }

        const DiskHandle file(it->path() / "last", DiskMode::Read);
        uint64_t size = 0;

        if (!file || !file.GetSize(size) || !size || size > MOST_TEXT) {
            return false;
        }

        std::vector<uint8_t> bytes(static_cast<size_t>(size));

        if (!file.ReadAt(0, bytes)) {
            return false;
        }

        builds.emplace(name, std::string(bytes.begin(), bytes.end()));
    }

    return !failed;
}

bool LivingPieces::Has(const PieceId& id) const {
    return std::ranges::binary_search(this->pieces, id);
}

bool FindLiving(const PieceStore& store, LivingPieces& living, const std::function<bool()>& goesOn, std::string& reason) {
    if (!ReadBuilds(living.servers, living.builds)) {
        reason = "a server of the store does not say which build it has";
        return false;
    }

    const ListSource source(store, living.pieces, goesOn);

    for (const auto& [name, text] : living.builds) {
        const Config config(text);
        std::vector<Key> builds;
        std::vector<Key> cdns;

        if (!config.Keys("build", builds) || builds.size() != 1 || !config.Keys("cdn", cdns) || cdns.size() != 1) {
            reason = "the build of the server " + name + " cannot be read";
            return false;
        }

        // Always from the lists, and not from the catalogue beside them: it does not say which ones it was made of.
        Catalogue catalogue;

        if (!catalogue.Make(source, { builds[0], cdns[0] }, reason) || !goesOn()) {
            reason = "the lists of the server " + name + " are not whole: " + reason;
            return false;
        }

        living.pieces.reserve(living.pieces.size() + catalogue.GetCount());

        for (uint32_t i = 0; i < catalogue.GetCount(); i++) {
            living.pieces.push_back({ SourceKind::Data, catalogue.GetEntry(i).key });
        }
    }

    std::ranges::sort(living.pieces);
    const auto twice = std::ranges::unique(living.pieces);
    living.pieces.erase(twice.begin(), twice.end());
    return true;
}

// ---- StoreCleaner

void StoreCleaner::End(const std::string& reason) {
    const std::shared_ptr<const LivingPieces> living = std::move(this->m_living);
    this->m_living = nullptr;
    this->m_waiting.clear();
    this->m_from = nullptr;
    this->m_copy = nullptr;

    if (living->end) {
        living->end(this->m_emptied, reason);
    }
}

void StoreCleaner::GoOn(std::chrono::steady_clock::time_point now) {
    if (!this->m_living || now < this->m_next) {
        return;
    }

    // The disk is for the game first.
    if (this->m_store.WasRead()) {
        this->m_next = now + this->m_living->options.quiet;
        return;
    }

    this->m_next = now + this->m_living->options.pause;

    try {
        this->Step();
    } catch (const std::bad_alloc&) {
        this->End("there is too little memory");
    }
}

void StoreCleaner::Step() {
    // Another one may read a newer build, or write.
    if (!this->m_store.m_guard.IsAlone()) {
        this->End("another client uses the store, or that cannot be known");
    } else if (!IsPlainFolder(this->m_store.m_options.folder)) {
        this->End("the folder of the store is a link, or below one");
    } else if (!this->m_isCounted) {
        this->m_isCounted = true;

        if (!this->Count()) {
            this->End({});
        }
    } else if (!this->m_from) {
        if (!this->TakeNext()) {
            this->End({});
        }
    } else if (!this->CopyPart()) {
        this->Retire();
    }
}

bool StoreCleaner::Lives(const Piece& piece) const {
    // Not one that is there again elsewhere.
    return this->m_store.Find(piece.id) == &piece && this->m_living->Has(piece.id);
}

bool StoreCleaner::Count() {
    std::map<const StoreFile*, uint64_t> living;
    uint64_t dead = 0;

    for (const Piece& piece : this->m_store.m_pieces) {
        if (this->Lives(piece)) {
            living[piece.file] += piece.size;
        }
    }

    for (const auto& file : this->m_store.m_files) {
        const uint64_t alive = living[file.get()];

        // One without any piece is not known to be the store's.
        if (file->data && file->end > alive && !file->hasOthers && (file->end - alive) * DEAD_SHARE >= file->end) {
            this->m_waiting.emplace_back(file.get(), alive);
            this->m_chosen.insert(file.get());
            dead += file->end - alive;
        }
    }

    std::ranges::stable_sort(this->m_waiting, {}, [](const auto& one) { return static_cast<double>(one.second) / static_cast<double>(one.first->end); });
    return dead && dead >= this->m_living->options.least;
}

bool StoreCleaner::TakeNext() {
    while (!this->m_waiting.empty()) {
        const auto [file, alive] = this->m_waiting.front();
        this->m_waiting.pop_front();

        // What is emptied leaves the disk at the next start only: no more than one file's room is taken meanwhile.
        if (this->m_copied + alive > this->m_store.m_options.fileSize || (alive && this->m_store.GetRoom() < alive + MARGIN)) {
            continue;
        }

        if (!IsPlainFile(this->m_store.PathOfFile(file->number, ".data")) || !IsPlainFile(this->m_store.PathOfFile(file->number, ".index"))) {
            continue;
        }

        // Another client may have written in it since its index was read, and ended.
        if (!this->m_store.Hold(*file) || file->heldAt != file->indexRead || !this->TakeTarget(*file)) {
            continue;
        }

        this->m_copied += alive;
        this->m_from = file;
        this->m_at = 0;
        return true;
    }

    return false;
}

bool StoreCleaner::TakeTarget(const StoreFile& from) {
    PieceStore& store = this->m_store;
    StoreFile* const last = store.m_files.back().get();

    // Of two copies the one in the higher number counts at the next start: after a stop nothing is copied again. It also keeps the highest number
    // there, so that no number is ever given twice.
    if (last->number > from.number && !this->m_chosen.contains(last) && last->end < store.m_options.fileSize && (last == store.m_current || (last->end && store.Hold(*last) && last->heldAt == last->indexRead))) {
        store.m_current = last;
        return true;
    }

    store.m_current = nullptr;
    return store.FileFor(0) != nullptr;
}

bool StoreCleaner::CopyPart() {
    PieceStore& store = this->m_store;
    LargeVector<uint8_t> bytes;

    for (uint32_t cost = 0; cost < PART; this->m_at++) {
        while (this->m_at < store.m_pieces.size() && (store.m_pieces[this->m_at].file != this->m_from || !this->Lives(store.m_pieces[this->m_at]))) {
            this->m_at++;
            this->m_copy = nullptr;
        }

        if (this->m_at == store.m_pieces.size()) {
            return false;
        }

        const Piece& piece = store.m_pieces[this->m_at];

        if (!this->m_copy) {
            this->m_good = piece.good;
            this->m_done = 0;
            this->m_copy = store.Reserve(piece.id, piece.size);

            if (!this->m_copy) {
                this->End("the disk has no room for it");
                return true;
            }
        }

        while (this->m_done < this->m_good && cost < PART) {
            bytes.resize(std::min(PART - cost, this->m_good - this->m_done));

            if (!PieceStore::Read(piece, this->m_done, bytes)) {
                this->End("the disk does not give the bytes of the store");
                return true;
            }

            if (!store.Write(*this->m_copy, this->m_done, bytes)) {
                this->End("the disk does not take more");
                return true;
            }

            const uint32_t count = static_cast<uint32_t>(bytes.size());
            this->m_done += count;
            cost += std::max(count, LEAST_COST);
        }

        if (this->m_done < this->m_good) {
            return true;
        }

        Piece& copy = *std::exchange(this->m_copy, nullptr);

        // More of it came meanwhile, or it was found damaged: it is looked at again before the file goes.
        if (this->Lives(piece) && piece.good == this->m_good) {
            store.Publish(copy, this->m_good);
        }
    }

    return true;
}

void StoreCleaner::Retire() {
    PieceStore& store = this->m_store;
    StoreFile& from = *this->m_from;

    if (std::ranges::any_of(store.m_pieces, [&](const Piece& piece) { return piece.file == &from && this->Lives(piece); })) {
        this->m_at = 0;
        return;
    }

    // First of all the disk has the copies, and the indexes name them.
    if (!store.Settle()) {
        this->End("the disk does not take more");
        return;
    }

    // From the last look at who else is there to the word that is written, nobody comes.
    const StoreGuard::Door door(store.m_guard, 0);

    if (!door) {
        return;
    }

    ServerBuilds builds;
    StoreFile* const target = store.FileFor(0);
    uint64_t size = 0;

    if (!store.m_guard.IsAlone() || !ReadBuilds(this->m_living->servers, builds) || builds != this->m_living->builds) {
        this->End("another client used the store meanwhile");
        return;
    }

    if (!target || target == &from || !from.indexWriter.GetSize(size)) {
        this->End("the store has no file to write in");
        return;
    }

    LargeVector<uint8_t> index(static_cast<size_t>(size));

    if (!from.indexWriter.ReadAt(0, index)) {
        this->End("the disk does not give the bytes of the store");
        return;
    }

    // What it says of damage in files that stay is said again.
    const Records<StoreRecord> records{ Bytes(index) };

    for (size_t i = 0; i < records.size(); i++) {
        if (const StoreRecord record = records[i]; record.IsRight() && record.IsDrop() && record.file != from.number && std::ranges::find(store.m_files, record.file, [](const auto& file) { return file->number; }) != store.m_files.end()) {
            target->unnamed.push_back(record);
        }
    }

    // It is known before the file that said it may go.
    if (!store.Settle()) {
        this->End("the disk does not take more");
        return;
    }

    // Where all of it that lives is now, whichever start copied it, and the file that says so.
    std::set<uint32_t> keepers = { target->number };

    for (const Piece& piece : store.m_pieces) {
        if (const Piece* const other = piece.file == &from && this->m_living->Has(piece.id) ? store.Find(piece.id) : nullptr) {
            keepers.insert(other->file->number);
        }
    }

    const std::vector<StoreRecord> marks = StoreRecord::RetiredOf(from.number, index, keepers);
    target->unnamed.insert(target->unnamed.end(), marks.begin(), marks.end());

    if (!store.Settle()) {
        std::erase_if(target->unnamed, [](const StoreRecord& record) { return record.kind == StoreRecord::RETIRED; });
        this->End("the disk does not take more");
        return;
    }

    this->m_emptied += from.end + size;
    this->m_from = nullptr;
}

} // namespace Casc
