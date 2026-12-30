#include "engine/casc/download/PieceStore.h"
#include <algorithm>
#include <bit>
#include <charconv>
#include <set>
#include <windows.h>
#include <ankerl/unordered_dense.h>
#include "engine/casc/BlockTable.h"
#include "engine/casc/LargeVector.h"
#include "engine/casc/Utf8Path.h"

namespace Casc {

namespace {

/// One more for each change of what is written: the records of another one are not taken.
constexpr uint64_t STORE_VERSION = 1;
constexpr uint32_t MOST_FILES_OF_STORE = 65536;
constexpr uint64_t MOST_PLACE = 1ull << 40;
/// Of one index: a data file of pieces of 512 bytes. More of it is not read.
constexpr uint64_t MOST_INDEX_SIZE = 2'000'000 * sizeof(StoreRecord);
/// What a crash may lose.
constexpr uint64_t MOST_UNSETTLED = 64 << 20;
constexpr std::chrono::seconds LONGEST_UNSETTLED(3);
/// In milliseconds, for another client that looks at the same files.
constexpr uint32_t LONGEST_DOOR = 2000;

StoreRecord DropOf(StoreRecord record) {
    record.good = 0;
    record.check = record.GetCheck();
    return record;
}

bool ReadWhole(const DiskHandle& file, LargeVector<uint8_t>& bytes) {
    uint64_t size = 0;

    if (!file || !file.GetSize(size) || size > MOST_INDEX_SIZE) {
        return false;
    }

    bytes.resize(static_cast<size_t>(size));
    return file.ReadAt(0, bytes);
}

std::string NameOf(uint32_t number, const char* extension) {
    std::string name = std::to_string(number);
    name.insert(0, 4 - std::min<size_t>(name.size(), 4), '0');
    return name + extension;
}

/// The number of a file with a name the store gives, with this extension; false for any other.
bool ParseName(const std::filesystem::path& path, const char* extension, uint32_t& number) {
    const std::string stem = TextOf(path.stem());
    const auto [end, failed] = std::from_chars(stem.data(), stem.data() + stem.size(), number);
    return failed == std::errc() && number < MOST_FILES_OF_STORE && TextOf(path.filename()) == NameOf(number, extension);
}

} // namespace

uint64_t StoreRecord::GetCheck() const {
    StoreRecord record = *this;
    record.check = STORE_VERSION;
    const auto bytes = std::bit_cast<std::array<uint8_t, sizeof(StoreRecord)>>(record);
    return ankerl::unordered_dense::detail::hash_bytes(bytes.data(), bytes.size());
}

std::vector<StoreRecord> StoreRecord::RetiredOf(uint32_t file, Bytes index, const std::set<uint32_t>& keepers) {
    const Key key = Key::Of(index);
    const uint32_t count = static_cast<uint32_t>(keepers.size());
    std::vector<StoreRecord> records;

    for (const uint32_t keeper : keepers) {
        StoreRecord record = { key, index.size(), keeper, static_cast<uint32_t>(records.size()) << 16 | count, file, RETIRED, 0 };
        record.check = record.GetCheck();
        records.push_back(record);
    }

    return records;
}

PieceStore::PieceStore(StoreOptions options) : m_options(std::move(options)) {
}

PieceStore::~PieceStore() {
    this->Settle();
}

std::filesystem::path PieceStore::PathOfFile(uint32_t number, const char* extension) const {
    return this->m_options.folder / NameOf(number, extension);
}

bool PieceStore::IsOwnFile(const std::filesystem::path& path) {
    uint32_t number = 0;
    return ParseName(path, ".data", number) || ParseName(path, ".index", number);
}

bool PieceStore::HasIndex(uint32_t number) const {
    std::error_code failed;
    const uint64_t size = std::filesystem::file_size(this->PathOfFile(number, ".index"), failed);
    return !failed && size;
}

uint64_t PieceStore::GetRoom() const {
    uint64_t free = 0;

    if (this->m_options.freeSpace) {
        free = this->m_options.freeSpace();
    } else {
        ULARGE_INTEGER bytes;
        free = GetDiskFreeSpaceExW(this->m_options.folder.c_str(), &bytes, nullptr, nullptr) ? bytes.QuadPart : 0;
    }

    return free > this->m_options.keepFree ? free - this->m_options.keepFree : 0;
}

bool PieceStore::Hold(StoreFile& file, DiskHandle data) const {
    if (file.dataWriter) {
        return true;
    }

    if (!data) {
        data = DiskHandle(this->PathOfFile(file.number, ".data"), DiskMode::WriteAlone);
    }

    DiskHandle index = data ? DiskHandle(this->PathOfFile(file.number, ".index"), DiskMode::WriteAlone) : DiskHandle();
    uint64_t size = 0;

    if (!index || !index.GetSize(size)) {
        return false;
    }

    data.AllowHoles();
    file.dataWriter = std::move(data);
    file.indexWriter = std::move(index);
    // A record that was cut is written over.
    file.indexEnd = file.heldAt = size - size % sizeof(StoreRecord);
    return true;
}

bool PieceStore::IsReached(uint32_t number, Bytes index) const {
    const DiskHandle data(this->PathOfFile(number, ".data"), DiskMode::ReadShared);
    uint64_t size = 0;

    if (!data || !data.GetSize(size)) {
        return false;
    }

    const Records<StoreRecord> records(index);

    for (size_t i = 0; i < records.size(); i++) {
        if (const StoreRecord record = records[i]; record.IsRight() && record.IsPiece() && record.file == number && !Fits(size, record.at, record.good)) {
            return false;
        }
    }

    return true;
}

void PieceStore::DeletePair(uint32_t number, const Key& known) {
    const std::filesystem::path dataPath = this->PathOfFile(number, ".data");
    const DiskHandle index(this->PathOfFile(number, ".index"), DiskMode::ReadAlone);
    LargeVector<uint8_t> bytes;

    // Again: now nobody changes it any more.
    if (!index || !index.IsPlain() || !ReadWhole(index, bytes) || Key::Of(bytes) != known) {
        return;
    }

    uint64_t size = 0;
    {
        const DiskHandle data(dataPath, DiskMode::ReadAlone);

        // The data goes first: without its index nobody could tell whose it is.
        if (!data ? GetLastError() != ERROR_FILE_NOT_FOUND : !data.IsPlain() || !data.GetSize(size) || !data.Delete()) {
            return;
        }
    }
    std::error_code failed;

    if (!std::filesystem::exists(dataPath, failed) && !failed && index.Delete()) {
        this->m_givenBack += size + bytes.size();
    }
}

void PieceStore::DeleteRetired() {
    /** All lines of one file that is to go. */
    struct Retired {
        StoreRecord record;
        std::vector<uint32_t> keepers;
    };
    std::vector<Retired> retired;
    std::set<uint32_t> reached;
    uint32_t highest = 0;
    std::error_code failed;

    for (std::filesystem::directory_iterator it(this->m_options.folder, failed), end; !failed && it != end; it.increment(failed)) {
        uint32_t number = 0;

        if (!ParseName(it->path(), ".index", number)) {
            highest = std::max(highest, ParseName(it->path(), ".data", number) ? number : 0);
            continue;
        }

        LargeVector<uint8_t> bytes;

        if (!ReadWhole(DiskHandle(it->path(), DiskMode::ReadShared), bytes)) {
            continue;
        }

        if (this->IsReached(number, bytes)) {
            reached.insert(number);
        }

        const Records<StoreRecord> found{ Bytes(bytes) };

        for (size_t i = 0; i < found.size(); i++) {
            const StoreRecord record = found[i];

            if (record.kind != StoreRecord::RETIRED || !record.IsRight()) {
                continue;
            }

            const uint32_t count = record.good & 0xFFFF;
            const uint32_t which = record.good >> 16;

            if (!which && record.file < MOST_FILES_OF_STORE) {
                retired.push_back({ record, { record.size } });
            } else if (which && !retired.empty() && retired.back().keepers.size() == which && retired.back().record.file == record.file && retired.back().record.key == record.key && (retired.back().record.good & 0xFFFF) == count) {
                retired.back().keepers.push_back(record.size);
            }
        }
    }

    // A disk may have lost what was copied, whatever it said then.
    std::erase_if(retired, [&](const Retired& one) { return one.keepers.size() != (one.record.good & 0xFFFF) || !std::ranges::all_of(one.keepers, [&](uint32_t keeper) { return reached.contains(keeper); }); });

    if (failed || retired.empty() || !IsPlainFolder(this->m_options.folder)) {
        return;
    }

    for (const Retired& one : retired) {
        // The highest number stays, so that none is given twice: an index elsewhere may still speak of it.
        if (one.record.file < highest) {
            this->DeletePair(one.record.file, one.record.key);
        }
    }
}

bool PieceStore::Open(std::string& error) {
    std::error_code failed;
    std::filesystem::create_directories(this->m_options.folder, failed);
    this->m_guard.Enter(this->m_options.folder);
    // One that is retiring a file ends first. If it does not, each file it empties is still there.
    const StoreGuard::Door door(this->m_guard, LONGEST_DOOR);
    this->DeleteRetired();

    for (std::filesystem::directory_iterator it(this->m_options.folder, failed), end; !failed && it != end; it.increment(failed)) {
        uint32_t number = 0;

        if (ParseName(it->path(), ".data", number)) {
            this->m_files.push_back(std::make_unique<StoreFile>());
            this->m_files.back()->number = number;
        }
    }

    if (failed) {
        error = "the folder " + TextOf(this->m_options.folder) + " cannot be made or read";
        return false;
    }

    std::ranges::sort(this->m_files, {}, [](const auto& file) { return file->number; });
    LargeVector<StoreRecord> records;

    for (const auto& file : this->m_files) {
        file->data = DiskHandle(this->PathOfFile(file->number, ".data"), DiskMode::ReadShared);
        uint64_t size = 0;

        if (!file->data || !file->data.GetSize(size)) {
            continue;
        }

        // Before its index is read: from then on nobody else changes it. Bytes without an index are somebody else's, and so may be an index
        // without bytes.
        const bool isMine = !this->m_current && size < this->m_options.fileSize && (size > 0) == this->HasIndex(file->number) && this->Hold(*file);

        if (!this->ReadIndex(*file, records) || (size && !file->end)) {
            // Nothing can be said of its bytes, which may be somebody else's: they are left as they are.
            file->dataWriter = DiskHandle();
            file->indexWriter = DiskHandle();
            continue;
        }

        if (isMine && file->end < this->m_options.fileSize) {
            this->m_current = file.get();
        }

        this->m_hasDrops = this->m_hasDrops || !file->unnamed.empty();

        // The bytes of a download that was cut before they were named.
        if (isMine && size > file->end) {
            file->dataWriter.SetSize(file->end);
        }
    }

    // A piece that was damaged and came again is there twice: first of all, which place is not to be used.
    std::set<std::pair<uint32_t, uint64_t>> dropped;

    for (const StoreRecord& record : records) {
        if (!record.good) {
            dropped.emplace(record.file, record.at);
        }
    }

    for (const StoreRecord& record : records) {
        if (record.good && !dropped.contains({ record.file, record.at })) {
            this->TakeRecord(**std::ranges::find(this->m_files, record.file, [](const auto& file) { return file->number; }), record);
        }
    }

    return true;
}

bool PieceStore::ReadIndex(StoreFile& file, LargeVector<StoreRecord>& records) const {
    const DiskHandle index(this->PathOfFile(file.number, ".index"), DiskMode::ReadShared);
    uint64_t size = 0;
    uint64_t dataSize = 0;

    if (!index || !index.GetSize(size) || !file.data.GetSize(dataSize)) {
        return false;
    }

    file.indexRead = size - size % sizeof(StoreRecord);
    file.hasOthers = file.indexRead > MOST_INDEX_SIZE;
    size = std::min(file.indexRead, MOST_INDEX_SIZE);
    LargeVector<uint8_t> bytes(static_cast<size_t>(size));

    if (!index.ReadAt(0, bytes)) {
        return false;
    }

    const Records<StoreRecord> found{ Bytes(bytes) };

    for (size_t i = 0; i < found.size(); i++) {
        const StoreRecord record = found[i];

        // Each stands for itself: a damaged one loses its piece and no other.
        if (!record.IsRight() || !record.IsPiece()) {
            file.hasOthers = file.hasOthers || (record.IsRight() && record.kind != StoreRecord::RETIRED);
            continue;
        }

        if (!record.good) {
            records.push_back(record);
        } else if (record.file == file.number && record.good <= record.size && record.size <= MOST_STORED && record.at <= MOST_PLACE) {
            // No place is used twice, not even one whose bytes the disk lost.
            file.end = std::max(file.end, record.at + record.size);

            if (Fits(dataSize, record.at, record.good)) {
                records.push_back(record);
            } else if (file.dataWriter) {
                // The file will grow over it again, with other bytes.
                file.unnamed.push_back(DropOf(record));
            }
        }
    }

    return true;
}

void PieceStore::TakeRecord(const StoreFile& file, const StoreRecord& record) {
    const PieceId id = { static_cast<SourceKind>(record.kind), record.key };
    const Piece* const known = this->m_table.Find(id);

    // Of two that are the same the later one counts: a file that is being emptied has the lower number.
    if (known && known->good > record.good) {
        return;
    }

    // Records of one large piece follow each other as it grew: the last one tells the most.
    if (known && known->file == &file && known->at == record.at && !this->m_pieces.empty() && known == &this->m_pieces.back()) {
        this->m_pieces.back().good = record.good;
        return;
    }

    this->m_table.Put(this->m_pieces.emplace_back(id, record.size, record.at, &file, record.good));
}

bool PieceStore::Read(const Piece& piece, uint64_t at, std::span<uint8_t> out) {
    return Fits(piece.good.load(std::memory_order_acquire), at, out.size()) && piece.file->data.ReadAt(piece.at + at, out);
}

StoreFile* PieceStore::MakeFile() {
    auto file = std::make_unique<StoreFile>();
    // Held from the moment it is made: another process never finds it free.
    DiskHandle made;

    for (file->number = this->m_files.empty() ? 0 : this->m_files.back()->number + 1; !made; file->number += !made) {
        if (file->number >= MOST_FILES_OF_STORE) {
            return nullptr;
        }

        // Of a data file that is gone, or somebody else's.
        if (this->HasIndex(file->number)) {
            continue;
        }

        made = DiskHandle(this->PathOfFile(file->number, ".data"), DiskMode::WriteNew);

        // Another process made it since the start.
        if (!made && GetLastError() != ERROR_FILE_EXISTS && GetLastError() != ERROR_SHARING_VIOLATION) {
            return nullptr;
        }
    }

    file->data = DiskHandle(this->PathOfFile(file->number, ".data"), DiskMode::ReadShared);

    if (!file->data || !this->Hold(*file, std::move(made))) {
        return nullptr;
    }

    this->m_files.push_back(std::move(file));
    return this->m_files.back().get();
}

StoreFile* PieceStore::FileFor(uint32_t size) {
    // A piece larger than what is left goes in a file that is empty: no file is much larger than it should be.
    if (!this->m_current || (this->m_current->end && this->m_current->end + size > this->m_options.fileSize)) {
        this->m_current = this->MakeFile();
    }

    return this->m_current;
}

Piece* PieceStore::Reserve(const PieceId& id, uint32_t size) {
    if (!size || size > MOST_STORED || this->GetRoom() < size) {
        return nullptr;
    }

    StoreFile* const file = this->FileFor(size);

    if (!file) {
        return nullptr;
    }

    Piece& piece = this->m_pieces.emplace_back(id, size, file->end, file);
    file->end += size;
    return &piece;
}

Piece* PieceStore::GoOn(const PieceId& id) {
    const Piece* const piece = this->m_table.Find(id);

    if (!piece) {
        return nullptr;
    }

    const auto owned = std::ranges::find_if(this->m_pieces, [&](const Piece& one) { return &one == piece; });
    return this->Hold(this->OwnerOf(*piece)) ? &*owned : nullptr;
}

StoreFile& PieceStore::OwnerOf(const Piece& piece) const {
    return **std::ranges::find_if(this->m_files, [&](const auto& one) { return one.get() == piece.file; });
}

bool PieceStore::Write(const Piece& piece, uint32_t at, Bytes bytes) {
    if (!Fits(piece.size, at, bytes.size()) || this->GetRoom() < bytes.size() || !this->OwnerOf(piece).dataWriter.WriteAt(piece.at + at, bytes)) {
        return false;
    }

    if (this->IsSettled()) {
        this->m_settleTime = std::chrono::steady_clock::now() + LONGEST_UNSETTLED;
    }

    this->m_unsettledBytes += bytes.size();

    if (this->m_unsettledBytes >= MOST_UNSETTLED) {
        this->m_settleTime = std::chrono::steady_clock::time_point::min();
    }

    return true;
}

void PieceStore::Publish(Piece& piece, uint32_t good) {
    const bool isNew = !piece.good.load(std::memory_order_relaxed);
    piece.good.store(good, std::memory_order_release);
    this->Name(this->OwnerOf(piece), piece, good);

    if (isNew) {
        this->m_table.Put(piece);
    }
}

bool PieceStore::Add(Piece& piece, Bytes bytes) {
    const uint32_t good = piece.good.load(std::memory_order_relaxed);

    if (!this->Write(piece, good, bytes)) {
        return false;
    }

    this->Publish(piece, good + static_cast<uint32_t>(bytes.size()));
    return true;
}

void PieceStore::Name(StoreFile& file, const Piece& piece, uint32_t good) {
    StoreRecord record = { piece.id.key, piece.at, piece.size, good, piece.file->number, static_cast<uint32_t>(piece.id.kind), 0 };
    record.check = record.GetCheck();

    // The one before of a piece that goes on growing says less.
    if (!file.unnamed.empty() && good && file.unnamed.back().at == record.at && file.unnamed.back().good && file.unnamed.back().file == record.file) {
        file.unnamed.back() = record;
    } else {
        file.unnamed.push_back(record);
    }
}

void PieceStore::Drop(const Piece& piece) {
    // It may be in a file of another process: the word goes in one that is ours.
    if (StoreFile* const file = this->FileFor(0)) {
        if (this->IsSettled()) {
            this->m_settleTime = std::chrono::steady_clock::now() + LONGEST_UNSETTLED;
        }

        this->Name(*file, piece, 0);
        this->m_hasDrops = true;
    }
}

bool PieceStore::Settle() {
    bool isWhole = true;

    for (const auto& file : this->m_files) {
        if (file->unnamed.empty()) {
            continue;
        }

        std::vector<uint8_t> bytes(file->unnamed.size() * sizeof(StoreRecord));
        std::memcpy(bytes.data(), file->unnamed.data(), bytes.size());

        if (!file->dataWriter.Flush() || !file->indexWriter.WriteAt(file->indexEnd, bytes) || !file->indexWriter.Flush()) {
            isWhole = false;
            continue;
        }

        file->indexEnd += bytes.size();
        file->unnamed.clear();
    }

    if (isWhole) {
        this->m_unsettledBytes = 0;
        this->m_hasDrops = false;
    }

    this->m_settleTime = std::chrono::steady_clock::now() + LONGEST_UNSETTLED;
    return isWhole;
}

} // namespace Casc
