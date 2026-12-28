// See CMakeLists.txt.
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <thread>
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
    bytes.assign(entry.size, 0);
    return storage.OpenFile(entry)->Read(0, bytes) == ReadResult::Read;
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

    if (!storage.Open("", error)) {
        CHECK(!error.empty());
        return 0;
    }

    for (const BuiltFile& file : files) {
        CatalogueEntry entry;

        // A size that is a lie is bounded by what is there: no test here needs more than this.
        if (!storage.GetCatalogue().FindNumber(file.number, file.languages, entry) || entry.size > 64u << 20) {
            continue;
        }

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
    CheckDamage();
    s_failed += CheckStorageFiles();
    std::filesystem::remove_all("casc-test");
    printf(s_failed ? "%d checks FAILED\n" : "all checks passed\n", s_failed);
    return s_failed ? 1 : 0;
}
