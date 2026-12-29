// Asks a real server for some hundred files, by name and by number, and holds them against the same storage in a folder:
//   CascDownloadTest --server <address> --product <name> --store <folder> --compare <folder> [--language frFR] [--files 300]
//                    [--most <MB>] [--limit <KB/s>] [--offline 1]
// --offline: the same store with an address nobody answers at.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <windows.h>
#include "engine/casc/NameHash.h"
#include "engine/casc/Storage.h"
#include "engine/casc/download/ServerSource.h"

namespace {

using namespace Casc;

double Seconds(Clock::time_point since) {
    return std::chrono::duration<double>(Clock::now() - since).count();
}

/// The time the processor spent in this program.
double ProcessorSeconds() {
    FILETIME ignored[2];
    FILETIME kernel;
    FILETIME user;
    GetProcessTimes(GetCurrentProcess(), &ignored[0], &ignored[1], &kernel, &user);
    const auto ticks = [](const FILETIME& time) { return static_cast<double>(time.dwHighDateTime) * 4294967296.0 + time.dwLowDateTime; };
    return (ticks(kernel) + ticks(user)) / 1e7;
}

Key FolderKey(const std::string& address, const std::string& product) {
    ServerAddress server;
    std::string error;
    ServerAddress::Parse(address, server, error);
    const std::string name = server.Text() + "/" + product;
    return Key::Of(std::vector<uint8_t>(name.begin(), name.end()));
}

} // namespace

int RunRealServer(int argc, char** argv) {
    std::map<std::string, std::string> values = { { "--language", "frFR" }, { "--files", "300" }, { "--most", "300" }, { "--limit", "0" } };

    for (int i = 1; i + 1 < argc; i += 2) {
        values[argv[i]] = argv[i + 1];
    }

    const uint32_t language = LanguageOf(values["--language"]);
    ServerOptions options;
    options.address = values["--server"];
    options.product = values["--product"];
    options.store.folder = values["--store"];
    const bool isOffline = values.contains("--offline");

    if (isOffline) {
        const std::string nobody = "http://127.0.0.1:1";
        const std::filesystem::path servers = options.store.folder / "servers";
        const std::filesystem::path to = servers / FolderKey(nobody, options.product).Text();
        std::filesystem::remove_all(to);
        std::filesystem::copy(servers / FolderKey(options.address, options.product).Text(), to);
        std::string text;
        {
            std::ifstream in(to / "last", std::ios::binary);
            text.assign(std::istreambuf_iterator<char>(in), {});
        }
        text.replace(text.find("servers = "), std::string::npos, "servers = " + nobody + "\n");
        std::ofstream(to / "last", std::ios::binary) << text;
        options.address = nobody;
    }

    Storage local(std::make_unique<FolderSource>(values["--compare"], options.product));
    std::string error;

    if (!local.Open("", error)) {
        printf("the folder: %s\n", error.c_str());
        return 1;
    }

    auto source = std::make_unique<ServerSource>(options);
    ServerSource& server = *source;
    server.SetLimit(std::stoull(values["--limit"]) * 1000);
    Storage storage(std::move(source));
    Clock::time_point start = Clock::now();
    double processor = ProcessorSeconds();

    if (!storage.Open(server.GetCataloguePath(), error)) {
        printf("the server: %s (%s)\n", error.c_str(), server.GetTrouble().c_str());
        return 1;
    }

    const auto report = [&](const char* what) {
        printf("%s: %.2f s, %.2f s of processor, %.1f MB received in all\n", what, Seconds(start), ProcessorSeconds() - processor, static_cast<double>(server.GetStatus().bytesReceived) / 1048576.0);
        start = Clock::now();
        processor = ProcessorSeconds();
    };
    report(storage.WasCatalogueMade() ? "opened, catalogue made" : "opened, catalogue of before");
    printf("%u files, %s build\n", storage.GetCatalogue().GetCount(), server.IsLastBuild() ? "the last" : "the current");

    // Names spread over the whole list, the small ones and the large ones.
    std::vector<uint8_t> list;

    if (!local.ReadFile(Storage::NAME_LIST, language, list)) {
        printf("no list of names\n");
        return 1;
    }

    std::vector<std::string> names;

    for (auto at = list.begin(); at != list.end();) {
        const auto end = std::find(at, list.end(), '\n');
        names.emplace_back(at, end);
        at = end == list.end() ? end : end + 1;
    }

    const size_t wanted = std::stoull(values["--files"]);
    const uint64_t most = std::stoull(values["--most"]) << 20;
    std::vector<std::pair<std::string, CatalogueEntry>> files;
    FileList asked(storage, language);
    uint64_t packed = 0;

    for (size_t i = 0; i < wanted; i++) {
        const std::string& name = names[i * names.size() / wanted];
        CatalogueEntry entry;

        if (storage.GetCatalogue().FindName(NameHash(name), language, entry) && packed + entry.packedSize <= most) {
            packed += entry.packedSize;
            files.emplace_back(name, entry);

            // Two thirds as a group, the others when they are read.
            if (i % 3) {
                asked.Add(entry);
            }
        }
    }

    const std::shared_ptr<FileGroup> group = server.Plan(asked);
    printf("%zu files chosen, %.1f MB; a group of %u with %.1f MB to come\n", files.size(), static_cast<double>(packed) / 1048576.0, group->GetPieces(), static_cast<double>(group->GetBytes()) / 1048576.0);
    start = Clock::now();
    server.Start(group, Priority::Rest);
    group->Wait();
    report("the group came");
    size_t same = 0;
    uint64_t compared = 0;

    for (size_t i = 0; i < files.size(); i++) {
        const auto& [name, entry] = files[i];
        std::vector<uint8_t> expected;
        std::vector<uint8_t> bytes;
        bool isRead = false;

        if (i % 2) {
            isRead = storage.ReadFile(name, language, bytes);
        } else if (CatalogueEntry one; storage.GetCatalogue().FindNumber(entry.number, language, one)) {
            bytes.resize(one.size);
            isRead = storage.OpenFile(one)->Read(0, bytes) == ReadResult::Read;
        }

        if (isRead && local.ReadFile(name, language, expected) && bytes == expected) {
            same++;
            compared += bytes.size();
        } else {
            printf("not the same: %s\n", name.c_str());
        }
    }

    report("read by name and by number, and compared");
    printf("%zu of %zu are the same, %.1f MB; the group: %u failed; trouble: \"%s\"\n", same, files.size(), static_cast<double>(compared) / 1048576.0, group->GetFailed(), server.GetTrouble().c_str());
    return same == files.size() && !files.empty() ? 0 : 1;
}
