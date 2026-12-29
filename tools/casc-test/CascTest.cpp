// See CMakeLists.txt.
#include <algorithm>
#include <atomic>
#include <barrier>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <new>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <windows.h>
#include <ankerl/unordered_dense.h>
#include "engine/casc/Lists.h"
#include "engine/casc/NameHash.h"
#include "engine/casc/Storage.h"
#include "tools/casc-test/BuiltStorage.h"

int RunRealStorage(const std::string& folder, const std::string& catalogue, const std::string& language, uint32_t threads);
int CheckStorageFiles();

namespace {

using namespace Casc;
using File = std::vector<uint8_t>;

int s_failed;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            printf("line %d: %s\n", __LINE__, #condition); \
            s_failed++; \
        } \
    } while (false)

const char* const CATALOGUE = "casc-test\\made.catalogue";

void NoDamage(BuiltPart, File&) {
}

File Text(const char* text) {
    return File(text, text + strlen(text));
}

/// Bytes that zlib makes smaller, and that differ from one place to the next.
File Numbers(size_t count, uint32_t seed) {
    File bytes(count);
    std::mt19937 random(seed);

    for (uint8_t& byte : bytes) {
        byte = static_cast<uint8_t>(random() % 23);
    }

    return bytes;
}

std::vector<BuiltFile> Files() {
    std::vector<BuiltFile> files = {
        { "Interface\\FrameXML\\UI.toc", 1000000000, LANGUAGE_ALL, Text("first line\nsecond line\n") },
        { "World\\Large.adt", 1000000001, LANGUAGE_ALL, Numbers(5000, 1) },
        { "Sound\\Plain.mp3", 1000000002, LANGUAGE_ALL, Numbers(3000, 2), false, false },
        { "Alone.avi", 1000000003, LANGUAGE_ALL, Numbers(9000, 3), true, false },
        { "Empty.txt", 1000000004, LANGUAGE_ALL, {} },
        { "DBFilesClient\\Spell.dbc", 1000000005, LANGUAGE_FR_FR, Text("bonjour") },
        { "DBFilesClient\\Spell.dbc", 1000000005, LANGUAGE_EN_US | LANGUAGE_EN_GB, Text("hello") },
        { "component.wow-deDE.txt", 1000000006, LANGUAGE_DE_DE, Text("german") },
        { "Mixed.txt", 1000000007, LANGUAGE_ALL, Text("for all") },
        { "Mixed.txt", 1000000007, LANGUAGE_FR_FR, Text("for one") },
        { "", 189000, LANGUAGE_ALL, Numbers(700, 4) },
        { "", 1000000008, LANGUAGE_DE_DE, Text("a number of another language") },
    };

    for (uint32_t i = 0; i < 300; i++) {
        files.push_back({ "Many\\File" + std::to_string(i) + ".blp", 2000 + 3 * i, LANGUAGE_ALL, Numbers(20 + i, 100 + i) });
    }

    return files;
}

bool ReadAll(const Storage& storage, const CatalogueEntry& entry, File& bytes) {
    const std::unique_ptr<PackedFile> file = storage.OpenFile(entry);

    if (file->Check() != ReadResult::Read) {
        bytes.clear();
        return false;
    }

    bytes.assign(entry.size, 0);
    return file->Read(0, bytes) == ReadResult::Read;
}

bool Holds(const Storage& storage, const char* name, uint32_t language, const File& expected) {
    File bytes;
    return storage.ReadFile(name, language, bytes) && bytes == expected;
}

void CheckHash() {
    struct Known {
        const char* name;
        uint64_t hash;
    };

    // Of another program that writes storages CascLib reads.
    constexpr Known KNOWN[] = {
        { "a", 0x01014BA110786E8Cull },
        { "Data/x.blp", 0x8BBA1B1E6C33C972ull },
        { "World\\Maps.a", 0xCD8F4E4F5A94F819ull },
        { "World\\Maps.ab", 0xBCCC1B872413D181ull },
        { "Interface\\Icons\\Temp.b", 0xD950B05A3AC1CD4Eull },
        { "Interface/Icons/Temp.blp", 0x7335D62C984ECC1Bull },
        { "DBFilesClient\\Spell.dbc", 0x3B66A272E6449E52ull },
        { "World\\Maps\\Azeroth\\Azeroth_32_48.adt", 0x9897C59AF296E6BEull },
        { "été.txt", 0xE6B04CE8B897BA4Aull },
    };

    for (const Known& known : KNOWN) {
        CHECK(NameHash(known.name) == known.hash);
    }

    CHECK(NameHash("world/maps\\A.wdt") == NameHash("WORLD\\MAPS/a.WDT"));
}

void CheckContents(const Storage& storage, const std::vector<BuiltFile>& files) {
    CHECK(storage.GetCatalogue().GetCount() == files.size() && !storage.GetCatalogue().GetLeftOut());
    CHECK(storage.GetCatalogue().GetLanguages() == (LANGUAGE_FR_FR | LANGUAGE_EN_US | LANGUAGE_EN_GB | LANGUAGE_DE_DE));

    for (const BuiltFile& file : files) {
        const uint32_t language = file.languages == LANGUAGE_ALL ? LANGUAGE_RU_RU : file.languages;
        CatalogueEntry entry;
        File bytes;
        CHECK(storage.GetCatalogue().FindNumber(file.number, language, entry) && ReadAll(storage, entry, bytes) && bytes == file.bytes);
        CHECK(file.name.empty() || Holds(storage, file.name.c_str(), language, file.bytes));
    }

    CatalogueEntry entry;
    CHECK(Holds(storage, "dbfilesclient/spell.DBC", LANGUAGE_FR_FR, Text("bonjour")) && Holds(storage, "DBFilesClient\\Spell.dbc", LANGUAGE_EN_GB, Text("hello")));
    CHECK(!storage.GetCatalogue().FindName(NameHash("DBFilesClient\\Spell.dbc"), LANGUAGE_DE_DE, entry));
    CHECK(!storage.GetCatalogue().FindName(NameHash("component.wow-deDE.txt"), LANGUAGE_FR_FR, entry));
    CHECK(Holds(storage, "Mixed.txt", LANGUAGE_FR_FR, Text("for one")) && Holds(storage, "Mixed.txt", LANGUAGE_KO_KR, Text("for all")));
    CHECK(!storage.GetCatalogue().FindNumber(1000000008, LANGUAGE_FR_FR, entry) && storage.GetCatalogue().FindNumber(1000000008, LANGUAGE_DE_DE, entry));
    CHECK(!storage.GetCatalogue().FindName(NameHash("Not there.txt"), LANGUAGE_FR_FR, entry) && !storage.GetCatalogue().FindNumber(5, LANGUAGE_FR_FR, entry));
}

/// Reads of every size at every place, forwards and back, give what one read of the whole gives.
void CheckParts(const Storage& storage, const std::vector<BuiltFile>& files) {
    std::mt19937 random(7);

    for (size_t i = 1; i < 4; i++) {
        CatalogueEntry entry;
        CHECK(storage.GetCatalogue().FindNumber(files[i].number, LANGUAGE_FR_FR, entry));
        const std::unique_ptr<PackedFile> file = storage.OpenFile(entry);

        for (uint32_t read = 0; read < 2000; read++) {
            const uint32_t at = random() % (entry.size + 1);
            File part(random() % (std::min<uint32_t>(entry.size - at, read % 2 ? 40 : 2000) + 1));
            CHECK(file->Read(at, part) == ReadResult::Read && std::equal(part.begin(), part.end(), files[i].bytes.begin() + at));
        }

        File past(2);
        CHECK(file->Read(entry.size - 1, past) != ReadResult::Read);
    }
}

void CheckThreads(const Storage& storage, const std::vector<BuiltFile>& files) {
    std::vector<std::thread> threads;
    std::atomic<uint32_t> wrong = 0;

    for (uint32_t t = 0; t < 8; t++) {
        threads.emplace_back([&, t] {
            for (size_t i = 0; i < 3000; i++) {
                const BuiltFile& file = files[(i * 7 + t * 31) % files.size()];
                CatalogueEntry entry;
                File bytes;
                wrong += !storage.GetCatalogue().FindNumber(file.number, file.languages, entry) || !ReadAll(storage, entry, bytes) || (entry.languages == file.languages && bytes != file.bytes);
            }
        });
    }

    for (std::thread& thread : threads) {
        thread.join();
    }

    CHECK(!wrong);
}

File ReadDisk(const char* path) {
    std::ifstream in(path, std::ios::binary);
    return File(std::istreambuf_iterator<char>(in), {});
}

void WriteDisk(const char* path, const File& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    std::ranges::copy(bytes, std::ostreambuf_iterator<char>(out));
}

void CheckFolder(const std::vector<BuiltFile>& files) {
    const std::string folder = "casc-test\\www";
    const BuiltStorage built = BuildStorage(files, 1, NoDamage);
    WriteStorage(built, folder);
    std::string error;

    {
        Storage first(std::make_unique<FolderSource>(folder, ""));
        CHECK(first.Open(CATALOGUE, error) && first.WasCatalogueMade());
        CheckContents(first, files);
        CheckParts(first, files);
        CheckThreads(first, files);
    }

    const File good = ReadDisk(CATALOGUE);
    CHECK(!good.empty());

    {
        Storage second(std::make_unique<FolderSource>(folder, "test"));
        CHECK(second.Open(CATALOGUE, error) && !second.WasCatalogueMade());
        CheckContents(second, files);
        CheckThreads(second, files);
    }

    // A catalogue that was cut, made longer or changed at any place is made again.
    const CatalogueOrigin origin = { built.build, built.cdn };
    std::mt19937 random(11);
    const auto refused = [&](const File& bytes) {
        WriteDisk(CATALOGUE, bytes);
        return !Catalogue().Load(CATALOGUE, origin);
    };

    for (uint32_t i = 0; i < 300; i++) {
        File bad = good;
        bad[i < 80 ? i : random() % bad.size()] ^= static_cast<uint8_t>(1 + random() % 255);
        CHECK(refused(bad));
    }

    for (const size_t size : { size_t(0), size_t(1), size_t(79), size_t(80), good.size() / 2, good.size() - 1, good.size() + 1 }) {
        File bad = good;
        bad.resize(size);
        CHECK(refused(bad));
    }

    {
        Storage third(std::make_unique<FolderSource>(folder, ""));
        CHECK(third.Open(CATALOGUE, error) && third.WasCatalogueMade());
        CheckContents(third, files);
    }

    // The new one cannot be written: the client goes on, and the one before stays.
    {
        WriteDisk(CATALOGUE, Text("damaged"));
        const std::string made = std::string(CATALOGUE) + ".new";
        const HANDLE held = CreateFileA(made.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        Storage locked(std::make_unique<FolderSource>(folder, ""));
        CHECK(held != INVALID_HANDLE_VALUE && locked.Open(CATALOGUE, error) && locked.WasCatalogueMade() && ReadDisk(CATALOGUE) == Text("damaged"));
        CheckContents(locked, files);
        CloseHandle(held);
        Storage after(std::make_unique<FolderSource>(folder, ""));
        CHECK(after.Open(CATALOGUE, error) && after.WasCatalogueMade() && !std::filesystem::exists(made));
    }

    // Another build: the catalogue of the first one does not stand for it.
    CHECK(ReadDisk(CATALOGUE) == good);
    CHECK(!Catalogue().Load(CATALOGUE, { built.cdn, built.build }));

    const auto refusedWith = [&](const char* where, const char* product, const char* word) {
        Storage none(std::make_unique<FolderSource>(where, product));
        error.clear();
        return !none.Open("", error) && error.find(word) != std::string::npos;
    };
    CHECK(refusedWith("casc-test\\nothing", "", "nothing"));
    CHECK(refusedWith(folder.c_str(), "other", "other"));
    CHECK(refusedWith(folder.c_str(), "..", ".."));
    CHECK(refusedWith(folder.c_str(), "a/b", "a/b"));
    WriteStorage(built, folder + "\\..\\two");
    std::filesystem::rename("casc-test\\two\\v2\\products\\test", "casc-test\\two\\v2\\products\\one");
    WriteStorage(built, "casc-test\\two");
    CHECK(refusedWith("casc-test\\two", "", "several"));

    // An archive that is not there: its files are refused, the others are read.
    for (const auto& [place, bytes] : built.files) {
        if (place.first == SourceKind::Index && built.files.contains({ SourceKind::Data, place.second })) {
            const std::string name = place.second.Text();
            std::filesystem::remove(std::filesystem::path(folder) / "tpr/test/data" / name.substr(0, 2) / name.substr(2, 2) / name);
            break;
        }
    }

    Storage part(std::make_unique<FolderSource>(folder, ""));
    CHECK(part.Open(CATALOGUE, error));
    uint32_t read = 0;
    uint32_t missing = 0;

    for (const BuiltFile& file : files) {
        CatalogueEntry entry;
        File bytes(file.bytes.size());

        if (part.GetCatalogue().FindNumber(file.number, file.languages, entry)) {
            bytes.resize(entry.size);
            const ReadResult result = part.OpenFile(entry)->Read(0, bytes);
            read += result == ReadResult::Read;
            missing += result == ReadResult::Missing;
        }
    }

    CHECK(read > 100 && missing > 100 && read + missing == files.size());
}

/// The table of a catalogue file (Catalogue.cpp): the places of its parts, and its hash made right again.
struct Table {
    static constexpr size_t CHECK_AT = 48;
    static constexpr size_t COUNT = 56;
    static constexpr size_t NAMED = 60;
    static constexpr size_t STARTS = 80;
    static constexpr size_t ENTRIES = STARTS + 65538 * 4;

    File bytes;

    uint32_t Get(size_t at) const { return Load<uint32_t>(bytes, at); }
    void Put(size_t at, uint32_t value) { memcpy(this->bytes.data() + at, &value, 4); }
    size_t Numbers() const { return ENTRIES + this->Get(COUNT) * sizeof(CatalogueEntry); }

    void Seal() {
        const uint64_t check = ankerl::unordered_dense::detail::hash_bytes(this->bytes.data() + COUNT, this->bytes.size() - COUNT);
        memcpy(this->bytes.data() + CHECK_AT, &check, sizeof(check));
    }
};

/// A catalogue file whose hash is right and that says anything: refused, or all it answers can be asked for and read.
void CheckHostileCatalogue(const std::vector<BuiltFile>& files) {
    const BuiltStorage built = BuildStorage(files, 1, NoDamage);
    const CatalogueOrigin origin = { built.build, built.cdn };
    std::string error;
    {
        Storage storage(std::make_unique<BuiltSource>(built));
        CHECK(storage.Open(CATALOGUE, error));
    }
    const Table good = { ReadDisk(CATALOGUE) };
    const auto loads = [&](size_t at, uint32_t value) {
        Table table = good;
        table.Put(at, value);
        table.Seal();
        WriteDisk(CATALOGUE, table.bytes);
        return Catalogue().Load(CATALOGUE, origin);
    };
    const size_t entry = Table::ENTRIES + 3 * sizeof(CatalogueEntry);
    CHECK(loads(Table::COUNT, good.Get(Table::COUNT)));
    CHECK(!loads(Table::COUNT, good.Get(Table::COUNT) - 1) && !loads(Table::COUNT, ~0u));
    CHECK(!loads(Table::NAMED, good.Get(Table::COUNT) + 1) && !loads(Table::NAMED, good.Get(Table::NAMED) - 1));
    CHECK(!loads(Table::STARTS, 1) && !loads(Table::STARTS + 4 * 30000, ~0u) && !loads(Table::STARTS + 4 * 65536, ~0u));
    CHECK(!loads(good.Numbers(), ~0u) && !loads(good.Numbers() + 4, good.Get(Table::COUNT)));
    CHECK(!loads(entry + offsetof(CatalogueEntry, size), ~0u) && !loads(entry + offsetof(CatalogueEntry, packedSize), 1) && !loads(entry + offsetof(CatalogueEntry, archive), 2));
    std::mt19937 random(5);
    uint32_t taken = 0;

    for (uint32_t i = 0; i < 1500; i++) {
        Table table = good;

        for (uint32_t change = random() % 3 + 1; change; change--) {
            const size_t from = random() % 8 ? Table::ENTRIES : Table::COUNT;
            table.bytes[from + random() % (table.bytes.size() - from)] = static_cast<uint8_t>(random());
        }

        table.Seal();
        WriteDisk(CATALOGUE, table.bytes);
        {
            // One that is refused is made again.
            Storage storage(std::make_unique<BuiltSource>(built));
            CHECK(storage.Open(CATALOGUE, error));
            taken += !storage.WasCatalogueMade();

            for (const BuiltFile& file : files) {
                CatalogueEntry found;
                File bytes;

                if (storage.GetCatalogue().FindNumber(file.number, file.languages, found)) {
                    ReadAll(storage, found, bytes);
                }

                storage.ReadFile(file.name, file.languages, bytes);
            }
        }
    }

    CHECK(taken > 300);
}

/** A storage in memory whose archives are counted when they are opened, and can be refused. */
class WatchedSource : public BuiltSource {
    public:
    struct State {
        std::set<Key> archives;
        std::atomic<uint32_t> opened = 0;
        std::atomic<bool> refuses = false;
        std::atomic<bool> lacksMemory = false;
    };

    WatchedSource(const BuiltStorage& storage, State& state) : BuiltSource(storage), m_state(state) {
        for (const auto& [place, bytes] : storage.files) {
            if (place.first == SourceKind::Index && storage.files.contains({ SourceKind::Data, place.second })) {
                state.archives.insert(place.second);
            }
        }
    }

    std::unique_ptr<SourceFile> Open(SourceKind kind, const Key& key) const override {
        if (this->m_state.lacksMemory && kind == SourceKind::Index) {
            throw std::bad_alloc();
        }

        if (kind == SourceKind::Data && this->m_state.archives.contains(key)) {
            this->m_state.opened++;

            if (this->m_state.refuses) {
                return nullptr;
            }
        }

        return BuiltSource::Open(kind, key);
    }

    private:
    State& m_state;
};

void CheckArchives(const std::vector<BuiltFile>& files) {
    const BuiltStorage built = BuildStorage(files, 1, NoDamage);
    std::string error;

    // The first open of an archive, by all the threads at once.
    for (uint32_t round = 0; round < 200; round++) {
        WatchedSource::State state;
        Storage storage(std::make_unique<WatchedSource>(built, state));
        CHECK(storage.Open("", error));
        std::barrier start(8);
        std::atomic<uint32_t> wrong = 0;
        std::vector<std::thread> threads;

        for (uint32_t t = 0; t < 8; t++) {
            threads.emplace_back([&, t] {
                start.arrive_and_wait();

                for (size_t i = t % 2; i < 3; i++) {
                    wrong += !Holds(storage, files[i].name.c_str(), files[i].languages, files[i].bytes);
                }
            });
        }

        for (std::thread& thread : threads) {
            thread.join();
        }

        CHECK(!wrong && state.archives.size() == 2 && state.opened == 2);
    }

    // One that cannot be opened: tried again later, not at each read.
    WatchedSource::State state;
    Storage storage(std::make_unique<WatchedSource>(built, state));
    CHECK(storage.Open("", error));
    state.refuses = true;

    for (uint32_t i = 0; i < 50; i++) {
        CHECK(!Holds(storage, files[0].name.c_str(), files[0].languages, files[0].bytes));
    }

    CHECK(state.opened < 10);
    state.refuses = false;
    std::this_thread::sleep_for(2 * Storage::TRY_AGAIN);
    CHECK(Holds(storage, files[0].name.c_str(), files[0].languages, files[0].bytes));

    state.lacksMemory = true;
    Storage poor(std::make_unique<WatchedSource>(built, state));
    CHECK(!poor.Open("", error) && error.find("memory") != std::string::npos);
}

/// What is told too large is refused before any memory is taken for it.
void CheckLimits(const std::vector<BuiltFile>& files) {
    const auto refusal = [&](BuiltPart part, const std::function<void(File&)>& change) {
        const BuiltStorage built = BuildStorage(files, 1, [&](BuiltPart one, File& bytes) {
            if (one == part) {
                change(bytes);
            }
        });
        Storage storage(std::make_unique<BuiltSource>(built));
        std::string error;
        return storage.Open("", error) ? "" : error;
    };
    CHECK(refusal(BuiltPart::Root, [](File& bytes) { std::fill_n(bytes.begin() + 12, 4, uint8_t(0x7F)); }).find("too many files") != std::string::npos);
    const auto archives = [&](const std::function<std::string(const std::string&)>& names) {
        return refusal(BuiltPart::Config, [&](File& bytes) {
            std::string text(bytes.begin(), bytes.end());

            if (const size_t at = text.find("archives = "); at != std::string::npos) {
                text.insert(at + 11, names(text.substr(at + 11, 32)));
                bytes.assign(text.begin(), text.end());
            }
        });
    };
    CHECK(archives([](const std::string& first) { return first + " "; }).find("twice") != std::string::npos);
    CHECK(archives([](const std::string&) {
        std::string names;

        for (uint32_t i = 0; i < 20000; i++) {
            char name[40];
            snprintf(name, sizeof(name), "%032x ", i);
            names += name;
        }

        return names;
    }).find("too many archives") != std::string::npos);

    // An encoding file of contents that are each stored many times: 254 keys fill a page.
    {
        constexpr size_t PAGES = MOST_FILES / 254 + 1;
        File encoding(22 + PAGES * (32 + 4096));
        const uint8_t head[] = { 'E', 'N', 1, 16, 16, 0, 4, 0, 4, 0, static_cast<uint8_t>(PAGES >> 16), static_cast<uint8_t>(PAGES >> 8 & 0xFF), static_cast<uint8_t>(PAGES & 0xFF) };
        std::ranges::copy(head, encoding.begin());

        for (size_t page = 0; page < PAGES; page++) {
            encoding[22 + PAGES * 32 + page * 4096] = 254;
        }

        LargeVector<EncodingEntry> contents;
        std::string error;
        CHECK(!ReadEncoding(encoding, contents, error) && error.find("too many contents") != std::string::npos);
    }

    // The small files are told to have 1 GB, first in the encoding file alone, then with an index that gives them the packed size for it.
    for (const bool inIndex : { false, true }) {
        uint32_t indexPart = 0;
        const BuiltStorage built = BuildStorage(files, 1, [&](BuiltPart part, File& bytes) {
            if (part == BuiltPart::Encoding) {
                for (size_t page = 22 + 2 + LoadBig(bytes, 9, 4) * 32; page < bytes.size(); page += 4096) {
                    for (size_t row = page; row + 38 <= page + 4096 && bytes[row]; row += 38) {
                        if (LoadBig(bytes, row + 1, 5) < 500) {
                            std::ranges::copy(File{ 0, 0x3F, 0xFF, 0xFF, 0xFF }, bytes.begin() + static_cast<ptrdiff_t>(row) + 1);
                        }
                    }
                }
            }

            // The one page of each of the two archives, each followed by the end of its index.
            if (part == BuiltPart::Index && inIndex && (indexPart == 0 || indexPart == 2)) {
                for (size_t row = 0; row + 24 <= bytes.size() && LoadBig(bytes, row + 16, 4); row += 24) {
                    bytes[row + 16] = 0x10;
                }
            }

            indexPart += part == BuiltPart::Index;
        });
        Storage storage(std::make_unique<BuiltSource>(built));
        std::string error;
        CHECK(storage.Open("", error));
        CHECK(inIndex == (storage.GetCatalogue().GetLeftOut() < 5));
        uint32_t large = 0;

        for (const BuiltFile& file : files) {
            CatalogueEntry entry;

            if (storage.GetCatalogue().FindNumber(file.number, file.languages, entry) && entry.size == 0x3FFFFFFF) {
                large++;
                CHECK(storage.OpenFile(entry)->Check() == ReadResult::Missing);
            }
        }

        CHECK(inIndex ? large > 20 : !large);
    }
}

/**
 * Opens a damaged storage and reads all it says it has.
 *
 * @param mayDiffer  whether a content may be another one than was put in: every hash above the damage is right
 * @return the files that were read
 */
uint32_t Survive(const BuiltStorage& built, const std::vector<BuiltFile>& files, bool mayDiffer) {
    Storage storage(std::make_unique<BuiltSource>(built));
    std::string error;
    uint32_t read = 0;
    uint64_t largest = 0;

    for (const auto& [place, bytes] : built.files) {
        largest = std::max<uint64_t>(largest, bytes.size());
    }

    if (!storage.Open("", error)) {
        CHECK(!error.empty());
        return 0;
    }

    for (const BuiltFile& file : files) {
        CatalogueEntry entry;

        if (!storage.GetCatalogue().FindNumber(file.number, file.languages, entry)) {
            continue;
        }

        // A size that is a lie is bounded by the bytes that are there.
        CHECK(storage.OpenFile(entry)->Check() != ReadResult::Read || entry.size <= 1032 * largest);
        File bytes;

        if (ReadAll(storage, entry, bytes)) {
            read++;
            CHECK(mayDiffer || bytes == file.bytes || entry.languages != file.languages);
        }
    }

    return read;
}

void CheckDamage() {
    std::vector<BuiltFile> files = Files();
    files.resize(40);
    std::mt19937 random(3);

    for (const uint32_t version : { 1u, 2u }) {
        const BuiltStorage whole = BuildStorage(files, version, NoDamage);
        CHECK(Survive(whole, files, false) == files.size());

        // A byte changed, or a file cut, with the hashes as they were: nothing wrong is ever read.
        for (const auto& [place, bytes] : whole.files) {
            for (uint32_t i = 0; i < 60; i++) {
                BuiltStorage bad = whole;
                File& changed = bad.files[place];

                if (i % 6 == 5) {
                    changed.resize(random() % changed.size());
                } else {
                    changed[i % 2 ? random() % changed.size() : std::min<size_t>(i, changed.size() - 1)] ^= static_cast<uint8_t>(1 + random() % 255);
                }

                Survive(bad, files, false);
            }
        }

        // The same below hashes that are right: what a hostile storage can say. It may give another content, and no more.
        for (uint32_t i = 0; i < 4000; i++) {
            const auto part = static_cast<BuiltPart>(i % 5);
            uint32_t skip = random() % 4;
            const BuiltStorage bad = BuildStorage(files, version, [&](BuiltPart one, File& bytes) {
                if (one != part || bytes.empty() || (part != BuiltPart::Root && part != BuiltPart::Encoding && skip-- != 0)) {
                    return;
                }

                for (uint32_t change = random() % 4 + 1; change; change--) {
                    // The start of a file holds its counts and sizes.
                    const size_t at = random() % (random() % 2 ? std::min<size_t>(bytes.size(), 64) : bytes.size());
                    bytes[at] = random() % 3 ? static_cast<uint8_t>(random()) : 0xFF;
                }

                if (random() % 8 == 0) {
                    bytes.resize(random() % (bytes.size() + 1));
                }
            });
            Survive(bad, files, true);
        }
    }
}

/// What a read of a harmed file gave: its answer, and whether the bytes it gave are those of the file and none beside them was written.
struct HarmedRead {
    ReadResult result;
    bool isSame;
};

/// Reads the bytes `at` to `at + size` of a file whose stored bytes are given, into the middle of a guarded room.
HarmedRead ReadHarmed(const BuiltStorage& built, const CatalogueEntry& entry, const File& expected, uint32_t at, uint32_t size) {
    constexpr size_t GUARD = 64;
    constexpr uint8_t MARK = 0xA5;
    File room(size + 2 * GUARD, MARK);
    PackedFile file(BuiltSource(built).Open(SourceKind::Data, entry.key), entry.packedSize, entry.size, entry.key);
    const ReadResult result = file.Read(at, std::span(room).subspan(GUARD, size));
    const auto isMark = [](uint8_t byte) { return byte == MARK; };
    CHECK(std::all_of(room.begin(), room.begin() + GUARD, isMark) && std::all_of(room.end() - GUARD, room.end(), isMark));
    return { result, std::equal(room.begin() + GUARD, room.end() - GUARD, expected.begin() + at) };
}

/// Each way a stored file can be harmed, one at a time: it is told, no byte outside is written, and the other blocks are still read.
void CheckHarmedBlocks() {
    constexpr uint32_t BLOCK = 512;
    constexpr uint32_t BLOCKS = 3;
    File repeated;

    while (repeated.size() < BLOCKS * BLOCK) {
        const File part = Numbers(9, static_cast<uint32_t>(repeated.size() / 40));
        repeated.insert(repeated.end(), part.begin(), part.end());
    }

    repeated.resize(BLOCKS * BLOCK);
    // Packed with letters alone, packed with many copies, and plain.
    const std::vector<BuiltFile> harmed = {
        { "Letters", 1, LANGUAGE_ALL, Numbers(BLOCKS * BLOCK, 1), true, true, BLOCK },
        { "Copies", 2, LANGUAGE_ALL, repeated, true, true, BLOCK },
        { "Plain", 3, LANGUAGE_ALL, Numbers(BLOCKS * BLOCK, 2), true, false, BLOCK },
    };
    // An archive holds at least one file.
    std::vector<BuiltFile> files = harmed;
    files.push_back({ "One.txt", 4, LANGUAGE_ALL, Text("one") });
    files.push_back({ "Other.txt", 5, LANGUAGE_ALL, Text("other") });
    constexpr uint32_t WHOLE = BLOCKS * BLOCK;
    constexpr size_t HEADER = 12 + BLOCKS * 24;
    const BuiltStorage built = BuildStorage(files, 1, NoDamage);
    Storage storage(std::make_unique<BuiltSource>(built));
    std::string error;
    CHECK(storage.Open("", error));

    for (const BuiltFile& file : harmed) {
        CatalogueEntry entry;
        CHECK(storage.GetCatalogue().FindNumber(file.number, LANGUAGE_FR_FR, entry));
        BuiltStorage bad = built;
        File& stored = bad.files.at({ SourceKind::Data, entry.key });
        const size_t second = HEADER + LoadBig(stored, 12, 4);
        const size_t third = second + LoadBig(stored, 12 + 24, 4);
        CHECK(ReadHarmed(bad, entry, file.bytes, 0, WHOLE).result == ReadResult::Read);

        // Each bit of the header, then each of the second block.
        for (size_t bit = 0; bit < third * 8; bit++) {
            if (bit / 8 >= HEADER && bit / 8 < second) {
                continue;
            }

            stored[bit / 8] ^= static_cast<uint8_t>(1 << bit % 8);
            const HarmedRead whole = ReadHarmed(bad, entry, file.bytes, 0, WHOLE);

            // A part of the block goes another way than the whole of it.
            const HarmedRead part = ReadHarmed(bad, entry, file.bytes, BLOCK + 100, 50);
            CHECK(whole.result == ReadResult::Damaged && part.result == ReadResult::Damaged);

            if (bit / 8 >= HEADER) {
                const HarmedRead first = ReadHarmed(bad, entry, file.bytes, 0, BLOCK);
                const HarmedRead last = ReadHarmed(bad, entry, file.bytes, 2 * BLOCK, BLOCK);
                CHECK(first.result == ReadResult::Read && first.isSame && last.result == ReadResult::Read && last.isSame);
            }

            stored[bit / 8] ^= static_cast<uint8_t>(1 << bit % 8);
        }

        // Cut at any place, or longer than the lists say: the bytes are not all there, or too many are asked for.
        const File good = stored;

        for (size_t size = 0; size < good.size(); size++) {
            stored.resize(size);
            CHECK(ReadHarmed(bad, entry, file.bytes, 0, WHOLE).result == ReadResult::Missing);
            stored = good;
        }

        for (const int32_t change : { -300, -1, 1, 300 }) {
            CatalogueEntry wrong = entry;
            wrong.packedSize += static_cast<uint32_t>(change);
            stored.resize(good.size() + 300);
            CHECK(ReadHarmed(bad, wrong, file.bytes, 0, 1).result == ReadResult::Damaged);
            stored = good;
            wrong = entry;
            wrong.size += static_cast<uint32_t>(change);
            CHECK(ReadHarmed(bad, wrong, file.bytes, 0, 1).result == ReadResult::Damaged);
        }
    }

    // A header whose own hash is right, and that gives the first two blocks sizes that are not theirs, with the same sum: packed, then unpacked.
    for (const size_t at : { size_t(0), size_t(4) }) {
        for (const int32_t change : { -100, -1, 1, 100 }) {
            const BuiltStorage bad = BuildStorage(files, 1, [&](BuiltPart part, File& bytes) {
                for (const size_t row : { size_t(12), size_t(36) }) {
                    if (part == BuiltPart::Header && bytes.size() == HEADER) {
                        const uint32_t size = static_cast<uint32_t>(LoadBig(bytes, row + at, 4) + static_cast<uint32_t>(row == 12 ? change : -change));

                        for (size_t i = 0; i < 4; i++) {
                            bytes[row + at + i] = static_cast<uint8_t>(size >> 8 * (3 - i));
                        }
                    }
                }
            });
            Storage lying(std::make_unique<BuiltSource>(bad));
            CHECK(lying.Open("", error));

            for (const BuiltFile& file : harmed) {
                CatalogueEntry entry;
                CHECK(lying.GetCatalogue().FindNumber(file.number, LANGUAGE_FR_FR, entry));
                CHECK(ReadHarmed(bad, entry, file.bytes, 0, WHOLE).result == ReadResult::Damaged && ReadHarmed(bad, entry, file.bytes, 700, 50).result == ReadResult::Damaged);
            }
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1) {
        std::string storage;
        std::string catalogue;
        std::string language = "frFR";
        uint32_t threads = 1;

        for (int i = 1; i + 1 < argc; i += 2) {
            const std::string option = argv[i];
            const std::string value = argv[i + 1];

            if (option == "--storage") {
                storage = value;
            } else if (option == "--catalogue") {
                catalogue = value;
            } else if (option == "--language") {
                language = value;
            } else if (option == "--threads") {
                threads = static_cast<uint32_t>(std::stoul(value));
            }
        }

        if (storage.empty()) {
            printf("CascTest [--storage <folder> [--catalogue <file>] [--language <enUS...>] [--threads <n>]]\n");
            return 2;
        }

        return RunRealStorage(storage, catalogue, language, threads);
    }

    std::filesystem::remove_all("casc-test");
    std::filesystem::create_directories("casc-test");
    const std::vector<BuiltFile> files = Files();
    CheckHash();

    for (const uint32_t version : { 1u, 2u }) {
        const BuiltStorage built = BuildStorage(files, version, NoDamage);
        Storage storage(std::make_unique<BuiltSource>(built));
        std::string error;
        CHECK(storage.Open("", error));
        CheckContents(storage, files);
    }

    CheckFolder(files);
    const std::vector<BuiltFile> few(files.begin(), files.begin() + 40);
    CheckHostileCatalogue(few);
    CheckArchives(few);
    CheckLimits(few);
    CheckDamage();
    CheckHarmedBlocks();
    s_failed += CheckStorageFiles();
    std::filesystem::remove_all("casc-test");
    printf(s_failed ? "%d checks FAILED\n" : "all checks passed\n", s_failed);
    return s_failed ? 1 : 0;
}
