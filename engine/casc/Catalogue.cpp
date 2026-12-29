#include "engine/casc/Catalogue.h"
#include <algorithm>
#include <bit>
#include <filesystem>
#include <functional>
#include <new>
#include <tuple>
#include <vector>
#include <windows.h>
#include <ankerl/unordered_dense.h>
#include "engine/casc/BlockTable.h"
#include "engine/casc/Config.h"
#include "engine/casc/Lists.h"
#include "engine/casc/PackedFile.h"
#include "engine/casc/Utf8Path.h"

namespace Casc {

namespace {

// ---- The table

constexpr uint32_t TABLE_MAGIC = 0x54434C58;
/// One more for each change of the table, or of what is put in it.
constexpr uint32_t TABLE_VERSION = 1;
constexpr uint32_t START_BITS = 16;
constexpr uint32_t START_COUNT = (1u << START_BITS) + 1;

constexpr std::pair<std::string_view, uint32_t> LANGUAGE_NAMES[] = {
    { "enUS", LANGUAGE_EN_US }, { "koKR", LANGUAGE_KO_KR }, { "frFR", LANGUAGE_FR_FR }, { "deDE", LANGUAGE_DE_DE }, { "zhCN", LANGUAGE_ZH_CN },
    { "esES", LANGUAGE_ES_ES }, { "zhTW", LANGUAGE_ZH_TW }, { "enGB", LANGUAGE_EN_GB }, { "enCN", LANGUAGE_EN_CN }, { "enTW", LANGUAGE_EN_TW },
    { "esMX", LANGUAGE_ES_MX }, { "ruRU", LANGUAGE_RU_RU }, { "ptBR", LANGUAGE_PT_BR }, { "itIT", LANGUAGE_IT_IT }, { "ptPT", LANGUAGE_PT_PT },
};

struct TableHeader {
    uint32_t magic;
    uint32_t version;
    CatalogueOrigin origin;
    uint64_t size; ///< of the table, this header included
    uint64_t check; ///< of all that follows
    uint32_t count;
    uint32_t named;
    uint32_t archives;
    uint32_t leftOut;
    uint32_t languages;
    uint32_t padding;
};
static_assert(sizeof(TableHeader) == 80);

constexpr size_t CHECKED_FROM = offsetof(TableHeader, count);

/// Where the parts of a table lie. The starts are followed by four bytes, so that all the rest is aligned.
struct Places {
    uint64_t starts = sizeof(TableHeader);
    uint64_t entries = starts + (START_COUNT + 1) * sizeof(uint32_t);
    uint64_t numbers;
    uint64_t archives;
    uint64_t end;

    Places(uint32_t count, uint32_t archiveCount) : numbers(entries + static_cast<uint64_t>(count) * sizeof(CatalogueEntry)), archives(numbers + static_cast<uint64_t>(count) * 2 * sizeof(uint32_t)), end(archives + static_cast<uint64_t>(archiveCount) * sizeof(Key)) {}
};

uint64_t CheckOf(Bytes table) {
    return ankerl::unordered_dense::detail::hash_bytes(table.data() + CHECKED_FROM, table.size() - CHECKED_FROM);
}

size_t StartOf(uint64_t name) {
    return static_cast<size_t>(name >> (64 - START_BITS));
}

template <class T>
void Put(LargeVector<uint8_t>& table, uint64_t at, std::span<const T> values) {
    if (!values.empty()) {
        std::memcpy(table.data() + at, values.data(), values.size_bytes());
    }
}

/// The fewest languages first.
int LanguageCount(uint32_t languages) {
    return std::popcount(languages & LANGUAGE_ALL);
}

bool IsPossible(const CatalogueEntry& entry, uint32_t archives) {
    return entry.packedSize > LEAST_HEADER && entry.size <= LargestSize(entry.packedSize) && (entry.archive == CatalogueEntry::ALONE || (entry.archive < archives && Fits(1ull << 32, entry.offset, entry.packedSize)));
}

// ---- What it is made of

/// The lists of one build: more than this is none of them. For three million files the root file takes 84 MB and the encoding file about 120 MB.
constexpr uint64_t MOST_CONFIG = 16 << 20;
constexpr uint64_t MOST_INDEX = 256 << 20;
constexpr uint64_t MOST_LIST = 384 << 20;
/// An archive holds 256 MB: this is 4 TB.
constexpr size_t MOST_ARCHIVES = 16384;
/// The archives of a storage hold the files of several builds.
constexpr size_t MOST_PLACES = 2 * MOST_FILES;

struct Place {
    uint32_t archive;
    uint32_t offset;
    uint32_t packedSize;
};

struct Stored {
    Key key;
    uint32_t size;
    Place place;
};

template <class Value>
using KeyMap = ankerl::unordered_dense::map<Key, Value, KeyHash, std::equal_to<Key>, LargeAllocator<std::pair<Key, Value>>>;
using PlaceMap = KeyMap<Place>;
using StoredMap = KeyMap<Stored>;

bool ReadConfig(const Source& source, const Key& key, std::string& text, std::string& error) {
    LargeVector<uint8_t> bytes;

    if (!ReadWhole(source, SourceKind::Config, key, MOST_CONFIG, bytes, error)) {
        return false;
    }

    if (Key::Of(bytes) != key) {
        error = "the config " + key.Text() + " is damaged";
        return false;
    }

    text.assign(bytes.begin(), bytes.end());
    return true;
}

bool ReadPlaces(const Source& source, const std::vector<Key>& archives, const std::vector<Key>& alone, PlaceMap& places, std::string& error) {
    std::vector<Key> names = archives;
    names.insert(names.end(), alone.begin(), alone.end());
    std::ranges::sort(names);

    if (names.size() > MOST_ARCHIVES) {
        error = "the config of the storage names too many archives";
        return false;
    }

    if (const auto twice = std::ranges::adjacent_find(names); twice != names.end()) {
        error = "the config of the storage names the archive " + twice->Text() + " twice";
        return false;
    }

    source.Expect(SourceKind::Index, names);
    LargeVector<uint8_t> bytes;
    LargeVector<IndexEntry> index;

    for (size_t i = 0; i < archives.size() + alone.size(); i++) {
        const bool isArchive = i < archives.size();
        const Key& key = isArchive ? archives[i] : alone[i - archives.size()];
        bool isAlone = false;

        if (!ReadWhole(source, SourceKind::Index, key, MOST_INDEX, bytes, error)) {
            return false;
        }

        if (!ReadIndex(bytes, key, index, isAlone, error) || isAlone == isArchive) {
            error = "the index " + key.Text() + ": " + (error.empty() ? "it is of the wrong kind" : error);
            return false;
        }

        if (places.size() + index.size() > MOST_PLACES) {
            error = "the archives of the storage hold too many files";
            return false;
        }

        for (const IndexEntry& entry : index) {
            places.try_emplace(entry.stored, Place{ isArchive ? static_cast<uint32_t>(i) : CatalogueEntry::ALONE, entry.offset, entry.packedSize });
        }
    }

    return true;
}

/// A list of the build: a file that stands alone.
bool ReadList(const Source& source, const Key& key, uint64_t size, const char* name, LargeVector<uint8_t>& bytes, std::string& error) {
    std::unique_ptr<SourceFile> file = source.Open(SourceKind::Data, key);
    const uint64_t packed = file ? file->GetSize() : 0;

    if (!file || packed > MOST_LIST || size > MOST_LIST || size > LargestSize(packed)) {
        error = std::string("the ") + name + " file " + key.Text() + (file ? " has a wrong size" : " is not there");
        return false;
    }

    bytes.resize(static_cast<size_t>(size));
    const ReadResult result = PackedFile(std::move(file), static_cast<uint32_t>(packed), static_cast<uint32_t>(size), key).Read(0, bytes);

    if (result == ReadResult::NoMemory) {
        throw std::bad_alloc();
    }

    if (result != ReadResult::Read) {
        error = std::string("the ") + name + " file " + key.Text() + " is damaged";
        return false;
    }

    return true;
}

/// Where each content of the build is. The lists it is made of are large, and are gone when it ends.
bool ReadStored(const Source& source, const std::vector<Key>& archives, const std::vector<Key>& alone, const Key& encoding, uint64_t encodingSize, StoredMap& stored, std::string& error) {
    LargeVector<EncodingEntry> contents;

    if (LargeVector<uint8_t> bytes; !ReadList(source, encoding, encodingSize, "encoding", bytes, error) || !ReadEncoding(bytes, contents, error)) {
        return false;
    }

    PlaceMap places;

    if (!ReadPlaces(source, archives, alone, places, error)) {
        return false;
    }

    stored.reserve(contents.size());

    for (const EncodingEntry& content : contents) {
        if (const auto place = places.find(content.stored); place != places.end() && content.size <= UINT32_MAX) {
            stored.try_emplace(content.content, Stored{ content.stored, static_cast<uint32_t>(content.size), place->second });
        }
    }

    return true;
}

bool ReadFiles(const Source& source, const Key& root, const StoredMap& stored, LargeVector<RootEntry>& files, std::string& error) {
    const auto found = stored.find(root);
    LargeVector<uint8_t> bytes;

    if (found == stored.end() || found->second.place.archive != CatalogueEntry::ALONE) {
        error = "the root file " + root.Text() + " is not in the storage";
        return false;
    }

    return ReadList(source, found->second.key, found->second.size, "root", bytes, error) && ReadRoot(bytes, files, error);
}

/// @param header  its counts and its languages are filled
bool ReadEntries(const Source& source, const std::vector<Key>& archives, const std::vector<Key>& alone, const Key& root, const Key& encoding, uint64_t encodingSize, LargeVector<CatalogueEntry>& entries, TableHeader& header, std::string& error) {
    StoredMap stored;
    LargeVector<RootEntry> files;

    if (!ReadStored(source, archives, alone, encoding, encodingSize, stored, error) || !ReadFiles(source, root, stored, files, error)) {
        return false;
    }

    entries.reserve(files.size());

    for (const RootEntry& file : files) {
        const auto found = stored.find(file.content);

        if (found == stored.end()) {
            header.leftOut++;
            continue;
        }

        const Stored& one = found->second;
        const CatalogueEntry entry = { file.name, one.key, file.number, one.size, one.place.packedSize, one.place.offset, one.place.archive, file.languages };

        if (!IsPossible(entry, static_cast<uint32_t>(archives.size()))) {
            header.leftOut++;
            continue;
        }

        entries.push_back(entry);
        header.named += entry.name != 0;

        if (LanguageCount(file.languages) != LanguageCount(LANGUAGE_ALL)) {
            header.languages |= file.languages & LANGUAGE_ALL;
        }
    }

    header.count = static_cast<uint32_t>(entries.size());
    header.archives = static_cast<uint32_t>(archives.size());
    return true;
}

} // namespace

uint32_t LanguageOf(std::string_view name) {
    const auto* const found = std::ranges::find(LANGUAGE_NAMES, name, &std::pair<std::string_view, uint32_t>::first);
    return found != std::end(LANGUAGE_NAMES) ? found->second : 0;
}

// ---- The file

/** A file of this computer seen as memory. */
struct Catalogue::Mapping {
    HANDLE file = INVALID_HANDLE_VALUE;
    HANDLE section = nullptr;
    const void* view = nullptr;
    size_t size = 0;

    explicit Mapping(const std::string& path) {
        this->file = CreateFileW(PathOf(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        LARGE_INTEGER bytes;

        if (this->file == INVALID_HANDLE_VALUE || !GetFileSizeEx(this->file, &bytes) || !bytes.QuadPart) {
            return;
        }

        this->section = CreateFileMappingW(this->file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        this->view = this->section ? MapViewOfFile(this->section, FILE_MAP_READ, 0, 0, 0) : nullptr;
        this->size = this->view ? static_cast<size_t>(bytes.QuadPart) : 0;
    }

    ~Mapping() {
        if (this->view) {
            UnmapViewOfFile(this->view);
        }

        if (this->section) {
            CloseHandle(this->section);
        }

        if (this->file != INVALID_HANDLE_VALUE) {
            CloseHandle(this->file);
        }
    }

    Mapping(const Mapping&) = delete;
    Mapping& operator=(const Mapping&) = delete;

    Bytes Get() const { return Bytes(static_cast<const uint8_t*>(this->view), this->size); }
};

Catalogue::Catalogue() = default;
Catalogue::~Catalogue() = default;

bool Catalogue::Load(const std::string& path, const CatalogueOrigin& origin) {
    auto mapping = std::make_unique<Mapping>(path);

    if (!this->Take(mapping->Get(), origin)) {
        return false;
    }

    this->m_mapping = std::move(mapping);
    return true;
}

bool Catalogue::Save(const std::string& path) const {
    const std::filesystem::path place = PathOf(path);
    std::filesystem::path made = place;
    made += ".new";
    std::error_code failed;
    std::filesystem::create_directories(place.parent_path(), failed);
    const HANDLE file = CreateFileW(made.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }

    DWORD written = 0;
    const DWORD size = static_cast<DWORD>(this->m_made.size());
    const bool whole = this->m_made.size() == size && WriteFile(file, this->m_made.data(), size, &written, nullptr) && written == size;
    CloseHandle(file);

    if (whole && MoveFileExW(made.c_str(), place.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        return true;
    }

    DeleteFileW(made.c_str());
    return false;
}

bool Catalogue::Take(Bytes table, const CatalogueOrigin& origin) {
    if (table.size() < sizeof(TableHeader)) {
        return false;
    }

    const auto header = Casc::Load<TableHeader>(table);
    const Places places(header.count, header.archives);

    if (header.magic != TABLE_MAGIC || header.version != TABLE_VERSION || header.origin != origin || header.size != table.size() || places.end != table.size() || header.named > header.count || header.check != CheckOf(table)) {
        return false;
    }

    const auto part = [&](uint64_t from, uint64_t to) { return table.subspan(static_cast<size_t>(from), static_cast<size_t>(to - from)); };
    const Records<uint32_t> starts(part(places.starts, places.starts + START_COUNT * sizeof(uint32_t)));
    const Records<CatalogueEntry> entries(part(places.entries, places.numbers));
    const Records<NumberRow> numbers(part(places.numbers, places.archives));

    if (starts[0] != 0 || starts[START_COUNT - 1] != header.named) {
        return false;
    }

    for (size_t start = 0; start + 1 < START_COUNT; start++) {
        if (starts[start] > starts[start + 1]) {
            return false;
        }
    }

    for (size_t i = 0; i < header.count; i++) {
        if (!IsPossible(entries[i], header.archives) || numbers[i].entry >= header.count || (i && numbers[i].number < numbers[i - 1].number)) {
            return false;
        }
    }

    this->m_origin = origin;
    this->m_leftOut = header.leftOut;
    this->m_languages = header.languages;
    this->m_starts = starts;
    this->m_entries = entries;
    this->m_numbers = numbers;
    this->m_archives = Records<Key>(part(places.archives, places.end));
    return true;
}

bool Catalogue::Make(const Source& source, const CatalogueOrigin& origin, std::string& error) {
    std::string buildText;
    std::string cdnText;

    if (!ReadConfig(source, origin.build, buildText, error) || !ReadConfig(source, origin.cdn, cdnText, error)) {
        return false;
    }

    const Config build(buildText);
    const Config cdn(cdnText);
    std::vector<Key> root;
    std::vector<Key> encoding;
    std::vector<Key> archives;
    std::vector<Key> alone;
    const std::vector<std::string_view> sizes = build.Words("encoding-size");
    uint64_t encodingSize = 0;

    if (!build.Keys("root", root) || root.empty() || !build.Keys("encoding", encoding) || encoding.size() != 2 || sizes.empty() || sizes[0].size() > 10 || !cdn.Keys("archives", archives) || !cdn.Keys("file-index", alone)) {
        error = "the configs of the build " + origin.build.Text() + " do not name its lists";
        return false;
    }

    for (const char digit : sizes[0]) {
        encodingSize = encodingSize * 10 + static_cast<uint64_t>(digit - '0');
    }

    LargeVector<CatalogueEntry> entries;
    TableHeader header = {};

    if (!ReadEntries(source, archives, alone, root[0], encoding[1], encodingSize, entries, header, error)) {
        return false;
    }

    // The files without a name last.
    std::ranges::sort(entries, {}, [](const CatalogueEntry& entry) { return std::tuple(!entry.name, entry.name, LanguageCount(entry.languages), entry.number); });
    LargeVector<NumberRow> numbers(entries.size());
    std::vector<uint32_t> starts(START_COUNT);

    for (uint32_t i = 0; i < entries.size(); i++) {
        numbers[i] = { entries[i].number, i };

        if (entries[i].name) {
            starts[StartOf(entries[i].name) + 1]++;
        }
    }

    for (size_t start = 1; start < starts.size(); start++) {
        starts[start] += starts[start - 1];
    }

    std::ranges::sort(numbers, {}, [&](const NumberRow& row) { return std::tuple(row.number, LanguageCount(entries[row.entry].languages), row.entry); });

    const Places parts(static_cast<uint32_t>(entries.size()), static_cast<uint32_t>(archives.size()));
    LargeVector<uint8_t> table(static_cast<size_t>(parts.end));
    Put<uint32_t>(table, parts.starts, starts);
    Put<CatalogueEntry>(table, parts.entries, entries);
    Put<NumberRow>(table, parts.numbers, numbers);
    Put<Key>(table, parts.archives, archives);
    header.magic = TABLE_MAGIC;
    header.version = TABLE_VERSION;
    header.origin = origin;
    header.size = table.size();
    Put<TableHeader>(table, 0, std::span(&header, 1));
    header.check = CheckOf(table);
    Put<TableHeader>(table, 0, std::span(&header, 1));

    this->m_mapping.reset();
    this->m_made = std::move(table);
    return this->Take(this->m_made, origin);
}

// ---- The questions

bool Catalogue::FindName(uint64_t name, uint32_t language, CatalogueEntry& entry) const {
    if (!name || !this->m_starts.size()) {
        return false;
    }

    const size_t start = StartOf(name);

    for (size_t i = this->m_starts[start]; i < this->m_starts[start + 1]; i++) {
        const CatalogueEntry one = this->m_entries[i];

        if (one.name == name && (one.languages & language)) {
            entry = one;
            return true;
        }
    }

    return false;
}

bool Catalogue::FindNumber(uint32_t number, uint32_t language, CatalogueEntry& entry) const {
    size_t low = 0;

    for (size_t high = this->m_numbers.size(); low < high;) {
        const size_t middle = low + (high - low) / 2;

        if (this->m_numbers[middle].number < number) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    for (; low < this->m_numbers.size() && this->m_numbers[low].number == number; low++) {
        const CatalogueEntry one = this->m_entries[this->m_numbers[low].entry];

        if (one.languages & language) {
            entry = one;
            return true;
        }
    }

    return false;
}

} // namespace Casc
