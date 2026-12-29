// Opens a storage as the client does, reads all its files with some threads and says how long each part took.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <windows.h>
#include <psapi.h>
#include "engine/casc/NameHash.h"
#include "engine/casc/Storage.h"

namespace {

using Clock = std::chrono::steady_clock;

double MsSince(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

} // namespace

int RunRealStorage(const std::string& folder, const std::string& catalogue, const std::string& languageName, uint32_t threadCount) {
    const uint32_t language = Casc::LanguageOf(languageName);

    if (!language) {
        printf("%s is no language\n", languageName.c_str());
        return 2;
    }

    Casc::Storage storage(std::make_unique<Casc::FolderSource>(folder, ""));
    std::string error;
    Clock::time_point start = Clock::now();

    if (!storage.Open(catalogue, error)) {
        printf("refused: %s\n", error.c_str());
        return 1;
    }

    printf("opened in %.1f ms, catalogue %s: %u files, %u left out, languages %x, %u archives\n", MsSince(start), storage.WasCatalogueMade() ? "made" : "of a start before", storage.GetCatalogue().GetCount(),
        storage.GetCatalogue().GetLeftOut(), storage.GetCatalogue().GetLanguages(), storage.GetCatalogue().GetArchiveCount());

    start = Clock::now();
    std::vector<uint8_t> list;

    if (!storage.ReadFile(Casc::Storage::NAME_LIST, language, list)) {
        printf("no list of names\n");
        return 1;
    }

    std::vector<std::string> names;

    for (size_t at = 0; at < list.size();) {
        const auto end = std::find(list.begin() + static_cast<ptrdiff_t>(at), list.end(), '\n');
        names.emplace_back(list.begin() + static_cast<ptrdiff_t>(at), end);
        at = static_cast<size_t>(end - list.begin()) + 1;
    }

    printf("%zu names read in %.1f ms\n", names.size(), MsSince(start));
    start = Clock::now();
    std::vector<Casc::CatalogueEntry> entries(names.size());
    size_t found = 0;

    for (const std::string& name : names) {
        found += storage.GetCatalogue().FindName(Casc::NameHash(name), language, entries[found]);
    }

    printf("%zu found by name in %.1f ms\n", found, MsSince(start));
    entries.resize(found);
    start = Clock::now();
    std::atomic<size_t> next = 0;
    std::atomic<uint64_t> bytes = 0;
    std::atomic<uint64_t> packedBytes = 0;
    std::atomic<uint32_t> refused = 0;
    std::vector<std::thread> threads;

    for (uint32_t i = 0; i < threadCount; i++) {
        threads.emplace_back([&] {
            std::vector<uint8_t> out;

            for (size_t at = next++; at < entries.size(); at = next++) {
                if (out.size() < entries[at].size) {
                    out.resize(entries[at].size);
                }

                if (storage.OpenFile(entries[at])->Read(0, std::span(out).first(entries[at].size)) == Casc::ReadResult::Read) {
                    bytes += entries[at].size;
                    packedBytes += entries[at].packedSize;
                } else if (refused++ < 10) {
                    printf("refused: number %u\n", entries[at].number);
                }
            }
        });
    }

    for (std::thread& thread : threads) {
        thread.join();
    }

    const double ms = MsSince(start);
    PROCESS_MEMORY_COUNTERS memory = {};
    memory.cb = sizeof(memory);
    K32GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory));
    printf("%zu files read with %u threads in %.1f s: %.2f GB, %.0f MB/s, from %.2f GB packed; %u refused; %.0f MB of memory at most\n", entries.size(), threadCount, ms / 1000.0, static_cast<double>(bytes) / 1073741824.0,
        static_cast<double>(bytes) / 1048576.0 / (ms / 1000.0), static_cast<double>(packedBytes) / 1073741824.0, refused.load(), static_cast<double>(memory.PeakWorkingSetSize) / 1048576.0);
    return refused ? 1 : 0;
}
