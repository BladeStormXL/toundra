// See CMakeLists.txt.
#include <algorithm>
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <windows.h>
#include <tlhelp32.h>
#include "engine/casc/NameHash.h"
#include "engine/casc/Storage.h"
#include "engine/casc/download/ServerSource.h"
#include "tools/casc-download-test/TestServer.h"
#include "tools/casc-test/BuiltStorage.h"

int RunRealServer(int argc, char** argv);
int RunServedFolder(int argc, char** argv);

namespace {

using namespace Casc;
using namespace std::chrono_literals;
using File = std::vector<uint8_t>;
namespace fs = std::filesystem;

std::atomic<int> s_failed;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            printf("line %d: %s\n", __LINE__, #condition); \
            s_failed++; \
        } \
    } while (false)

const std::string FOLDER = "casc-download-test";
constexpr size_t MANY = 300;
constexpr uint32_t FIRST_MANY = 2000;
constexpr uint32_t LARGE = 100;
constexpr uint32_t LARGE_IN_ARCHIVE = 101;

void NoDamage(BuiltPart, File&) {
}

File Random(size_t count, uint32_t seed) {
    File bytes(count);
    std::mt19937 random(seed);

    for (uint8_t& byte : bytes) {
        byte = static_cast<uint8_t>(random());
    }

    return bytes;
}

/// @param seed  another one gives other contents to every third small file
std::vector<BuiltFile> Files(uint32_t seed = 0) {
    std::vector<BuiltFile> files = {
        { "Large.avi", LARGE, LANGUAGE_ALL, Random(6'000'000, 1), true, false, 256 << 10 },
        { "Large.wmo", LARGE_IN_ARCHIVE, LANGUAGE_ALL, Random(3'000'000, 2), false, true, 256 << 10 },
        { "Text.txt", 102, LANGUAGE_FR_FR, { 'o', 'u', 'i' } },
        { "Text.txt", 102, LANGUAGE_EN_US, { 'y', 'e', 's' } },
        { "Empty.txt", 103, LANGUAGE_ALL, {} },
    };

    for (uint32_t i = 0; i < MANY; i++) {
        files.push_back({ "Many\\File" + std::to_string(i) + ".blp", FIRST_MANY + i, LANGUAGE_ALL, Random(200 + 37 * i, 100 + i + (i % 3 ? 0 : seed)), false, i % 2 == 0, 4096 });
    }

    return files;
}

struct Client {
    std::unique_ptr<Storage> storage;
    ServerSource* server = nullptr;
    bool isOpen = false;
    std::string error;

    explicit operator bool() const { return this->isOpen; }
};

ServerOptions Options(const std::string& address, const std::string& folder) {
    ServerOptions options;
    options.address = address;
    options.product = "test";
    options.store.folder = FOLDER + "/" + folder;
    options.store.keepFree = 0;
    // Small, so that a store has several.
    options.store.fileSize = 4 << 20;
    options.download.quiet = 400ms;
    options.download.patience = 1200ms;
    return options;
}

Client Open(const ServerOptions& options) {
    Client client;
    auto source = std::make_unique<ServerSource>(options);
    client.server = source.get();
    client.storage = std::make_unique<Storage>(std::move(source));
    client.isOpen = client.storage->Open(client.server->GetCataloguePath(), client.error);
    return client;
}

ReadResult ReadNumber(const Client& client, uint32_t number, uint32_t language, File& bytes, WhenAbsent absent = WhenAbsent::Wait) {
    CatalogueEntry entry;

    if (!client.storage->GetCatalogue().FindNumber(number, language, entry)) {
        return ReadResult::Missing;
    }

    const std::unique_ptr<PackedFile> file = client.storage->OpenFile(entry, absent);
    bytes.assign(file->Check() == ReadResult::Read ? entry.size : 0, 0);
    return file->Read(0, bytes);
}

bool Holds(const Client& client, const BuiltFile& file, WhenAbsent absent = WhenAbsent::Wait) {
    File bytes;
    return ReadNumber(client, file.number, file.languages == LANGUAGE_ALL ? uint32_t(LANGUAGE_FR_FR) : file.languages, bytes, absent) == ReadResult::Read && bytes == file.bytes;
}

bool HoldsAll(const Client& client, const std::vector<BuiltFile>& files, WhenAbsent absent = WhenAbsent::Wait) {
    return std::ranges::all_of(files, [&](const BuiltFile& file) { return Holds(client, file, absent); });
}

FileList ListOf(const Client& client, const std::vector<BuiltFile>& files) {
    FileList list(*client.storage, LANGUAGE_FR_FR);

    for (const BuiltFile& file : files) {
        list.AddNumber(file.number);
    }

    return list;
}

bool IsHere(const Client& client, uint32_t number) {
    CatalogueEntry entry;
    return client.storage->GetCatalogue().FindNumber(number, LANGUAGE_FR_FR, entry) && client.storage->IsHere(entry);
}

double Seconds(Clock::time_point since) {
    return std::chrono::duration<double>(Clock::now() - since).count();
}

uint64_t SizeOf(const BuiltStorage& built) {
    uint64_t size = 0;

    for (const auto& [place, bytes] : built.files) {
        size += bytes.size();
    }

    return size;
}

bool WaitFor(const std::function<bool()>& is, std::chrono::milliseconds most) {
    for (const auto end = Clock::now() + most; Clock::now() < end; std::this_thread::sleep_for(2ms)) {
        if (is()) {
            return true;
        }
    }

    return is();
}

bool IsData(const Request& request) {
    return request.range.has_value();
}

File ReadDisk(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return File(std::istreambuf_iterator<char>(in), {});
}

void WriteDisk(const fs::path& path, const File& bytes) {
    std::ofstream(path, std::ios::binary).write(std::string(bytes.begin(), bytes.end()).data(), static_cast<std::streamsize>(bytes.size()));
}

// ---- The checks

void CheckAddress() {
    const auto reads = [](const char* text, const char* expected) {
        ServerAddress address;
        std::string error;
        return ServerAddress::Parse(text, address, error) && address.Text() == expected;
    };
    CHECK(reads("files.example.org", "https://files.example.org") && reads("  Files.Example.org/ ", "https://files.example.org"));
    CHECK(reads("https://files.example.org", "https://files.example.org") && reads("HTTPS://files.example.org:443/", "https://files.example.org"));
    CHECK(reads("files.example.org:8443", "https://files.example.org:8443") && reads("https://files.example.org:8443/", "https://files.example.org:8443"));
    CHECK(reads("http://127.0.0.1", "http://127.0.0.1") && reads("http://localhost:8080/", "http://localhost:8080") && reads("127.0.0.1:81", "https://127.0.0.1:81"));
    const auto refuses = [](const std::string& text, const char* word) {
        ServerAddress address;
        std::string error;
        const bool isRefused = !ServerAddress::Parse(text, address, error) && error.find(word) != std::string::npos;

        if (!isRefused) {
            printf("  %s: %s\n", text.c_str(), error.c_str());
        }

        return isRefused;
    };
    CHECK(refuses("", "empty") && refuses("   ", "empty"));
    CHECK(refuses("http://files.example.org", "http://") && refuses("http://127.0.0.1.example.org", "http://") && refuses("http://localhost.example.org", "http://"));
    CHECK(refuses("ftp://files.example.org", "https://") && refuses("file:///c:/x", "https://"));
    CHECK(refuses("files.example.org/path", "path") && refuses("files.example.org//", "path") && refuses("files.example.org\\x", "path"));
    CHECK(refuses("me:secret@files.example.org", "user") && refuses("http://127.0.0.1@example.org", "user"));
    CHECK(refuses("files.example.org?x=1", "'?'") && refuses("files.example.org/#x", "'?'"));
    CHECK(refuses("files.example.org:0", "port") && refuses("files.example.org:", "port") && refuses("files.example.org:65536", "port") && refuses("files.example.org:80x", "port") && refuses("[::1]", "port"));
    CHECK(refuses("files..example.org", "name") && refuses("-a.org", "name") && refuses("a b.org", "name") && refuses("a\r\nHost: b", "port") && refuses("fil\xC3\xA9s.org", "name") && refuses(std::string(300, 'a'), "name") && refuses("https://", "name"));
}

/// An empty store, all of a storage by name and by number, then the same without a server.
void CheckWhole() {
    const std::vector<BuiltFile> files = Files();
    const BuiltStorage built = BuildStorage(files, 1, NoDamage);
    TestServer server(built);
    ServerOptions options = Options(server.Address(), "whole");
    {
        const Client client = Open(options);
        CHECK(client && client.storage->WasCatalogueMade() && !client.server->IsLastBuild());
        // The lists are asked for, no file.
        CHECK(server.GetBytesSent() < 1'000'000 && !IsHere(client, LARGE));

        for (const Request& request : server.TakeRequests()) {
            CHECK(request.head.find("User-Agent: Toundra\r\n") != std::string::npos && request.head.find("Sec-Fetch") == std::string::npos && request.head.find("Cookie") == std::string::npos);
        }

        FileList list = ListOf(client, files);
        CHECK(list.AddName("many/file7.BLP") && !list.AddName("not there") && !list.AddNumber(5));
        const std::shared_ptr<FileGroup> group = client.server->Plan(list);
        CHECK(group->GetState() == GroupState::Planned && group->GetBytes() > 8'000'000 && group->GetBytes() < SizeOf(built) && group->GetPieces() == MANY + 4);
        std::atomic<uint32_t> told = 0;
        client.server->Start(group, Priority::Rest, [&](const FileGroup& ended) { told += ended.GetState() == GroupState::Here; });
        group->Wait();
        CHECK(group->GetState() == GroupState::Here && group->GetBytesDone() == group->GetBytes() && !group->GetFailed() && WaitFor([&] { return told == 1; }, 1000ms));
        // Neighbours come together: far fewer questions than files.
        const size_t questions = server.TakeRequests().size();
        CHECK(questions < 40);
        CHECK(server.GetMostAtOnce() <= 4 && server.GetConnections() <= 8);
        CHECK(IsHere(client, LARGE) && HoldsAll(client, files) && Holds(client, files[3]));
        CHECK(server.TakeRequests().size() == 1);
        CHECK(client.server->Plan(ListOf(client, files))->GetBytes() == 0);
        CHECK(client.server->GetStatus().state == DownloadState::Online && client.server->GetTrouble().empty());
    }
    CHECK(server.GetBytesSent() < SizeOf(built) + 100'000);
    server.SetOpen(false);
    {
        const Clock::time_point start = Clock::now();
        const Client client = Open(options);
        CHECK(client && !client.storage->WasCatalogueMade() && client.server->IsLastBuild() && Seconds(start) < 3.0);
        CHECK(HoldsAll(client, files, WhenAbsent::Answer) && HoldsAll(client, files));
    }
    server.SetOpen(true);
    server.TakeRequests();
    {
        const Client client = Open(options);
        CHECK(client && !client.storage->WasCatalogueMade() && !client.server->IsLastBuild() && HoldsAll(client, files));
        CHECK(server.TakeRequests().size() == 2);
    }

    // The addresses and products that are refused say why, and touch nothing.
    options.address = "http://example.org";
    CHECK(Open(options).error.find("https://") != std::string::npos);
    options = Options(server.Address(), "none");
    options.product = "../x";
    CHECK(Open(options).error.find("product") != std::string::npos);
    options.product = "other";
    CHECK(Open(options).error.find("404") != std::string::npos);
}

/// The three answers about a file, and how one hears that it came.
void CheckStates() {
    const std::vector<BuiltFile> files = Files();
    TestServer server(BuildStorage(files, 2, NoDamage));
    const Client client = Open(Options(server.Address(), "states"));
    CHECK(client);
    CatalogueEntry entry;
    CHECK(!client.storage->GetCatalogue().FindNumber(5, LANGUAGE_FR_FR, entry));
    server.TakeRequests();
    File bytes;
    CHECK(!IsHere(client, FIRST_MANY) && ReadNumber(client, FIRST_MANY, LANGUAGE_FR_FR, bytes, WhenAbsent::Answer) == ReadResult::NotHere);
    CHECK(server.TakeRequests().empty());
    std::atomic<bool> came = false;
    FileList list(*client.storage, LANGUAGE_FR_FR);
    list.AddNumber(FIRST_MANY);
    client.server->Start(client.server->Plan(list), Priority::Soon, [&](const FileGroup&) { came = IsHere(client, FIRST_MANY); });
    CHECK(WaitFor([&] { return came.load(); }, 2000ms) && Holds(client, files[5], WhenAbsent::Answer));

    // A slow line is no silence: 80 KB each second, seen as they come.
    server.SetReply([](const Request&, Reply& reply) { reply.part = 4 << 10; reply.partWait = 50ms; });
    std::thread reader([&] { CHECK(Holds(client, files[1 + 5 + 298]) && Holds(client, files[1 + 5 + 297])); });
    FileList slow(*client.storage, LANGUAGE_FR_FR);
    slow.AddNumber(LARGE_IN_ARCHIVE);
    const uint64_t receivedBefore = client.server->GetStatus().bytesReceived;
    const std::shared_ptr<FileGroup> slowGroup = client.server->Plan(slow);
    client.server->Start(slowGroup, Priority::Soon);
    std::this_thread::sleep_for(1000ms);
    const uint64_t slowBytes = client.server->GetStatus().bytesReceived - receivedBefore;
    printf("  %llu bytes in a second of a slow line, %s\n", static_cast<unsigned long long>(slowBytes), client.server->GetTrouble().c_str());
    CHECK(slowBytes > 40'000 && client.server->GetTrouble().empty());
    reader.join();
    slowGroup->Cancel();

    // The start of a large file is read before its end is here.
    server.SetReply([](const Request&, Reply& reply) { reply.part = 64 << 10; reply.partWait = 10ms; });
    CHECK(client.storage->GetCatalogue().FindNumber(LARGE, LANGUAGE_FR_FR, entry));
    {
        const std::unique_ptr<PackedFile> film = client.storage->OpenFile(entry);
        bytes.assign(1000, 0);
        CHECK(film->Read(0, bytes) == ReadResult::Read && std::equal(bytes.begin(), bytes.end(), files[0].bytes.begin()) && !client.storage->IsHere(entry));
        CHECK(film->Read(2'000'000, bytes) == ReadResult::Read && std::equal(bytes.begin(), bytes.end(), files[0].bytes.begin() + 2'000'000));
    }
    // Nobody holds it any more: the rest does not come.
    std::this_thread::sleep_for(100ms);
    const uint64_t sent = server.GetBytesSent();
    std::this_thread::sleep_for(200ms);
    CHECK(server.GetBytesSent() - sent < 1'000'000 && !client.storage->IsHere(entry));
}

/// Each way an answer can be wrong: a few times, and all is read in the end; always, and the read fails in time while the others go on.
void CheckWrongAnswers() {
    const std::vector<BuiltFile> all = Files();
    const std::vector<BuiltFile> files(all.begin(), all.begin() + 60);
    const BuiltStorage built = BuildStorage(files, 1, NoDamage);
    struct Way {
        const char* name;
        ReplyFunc change;
    };
    const Way ways[] = {
        { "cut in the middle", [](const Request&, Reply& reply) { reply.cutAt = (reply.body.size() + 1) / 2; } },
        { "cut before the first byte", [](const Request&, Reply& reply) { reply.cutAt = 0; } },
        { "wrong bytes", [](const Request& request, Reply& reply) { reply.body[(request.number * 7919) % reply.body.size()] ^= 0x10; } },
        { "too many bytes", [](const Request&, Reply& reply) { reply.body.resize(reply.body.size() + 5000); } },
        { "too many bytes, no size", [](const Request&, Reply& reply) { reply.body.resize(reply.body.size() + 5000); reply.hasLength = false; } },
        { "too few bytes", [](const Request&, Reply& reply) { reply.body.resize(reply.body.size() / 2); } },
        { "too few bytes, no size", [](const Request&, Reply& reply) { reply.body.resize((reply.body.size() + 1) / 2); reply.hasLength = false; } },
        { "another Content-Range", [](const Request& request, Reply& reply) { reply.range = "bytes " + std::to_string(request.range->first + 1) + "-" + std::to_string(request.range->second) + "/99999999"; } },
        { "a Content-Range that is none", [](const Request&, Reply& reply) { reply.range = "bytes 18446744073709551615-18446744073709551616/-1"; } },
        { "no Content-Range", [](const Request&, Reply& reply) { reply.range.reset(); } },
        { "200 for a part", [](const Request&, Reply& reply) { reply.status = 200; reply.range.reset(); } },
        { "500", [](const Request&, Reply& reply) { reply.status = 500; reply.range.reset(); } },
        { "another address", [](const Request&, Reply& reply) { reply.status = 302; reply.range.reset(); reply.head = "Location: http://127.0.0.1:9/elsewhere\r\n"; } },
        { "a name is asked for", [](const Request&, Reply& reply) { reply.status = 401; reply.range.reset(); reply.head = "WWW-Authenticate: Basic realm=\"x\"\r\n"; } },
        { "silence", [](const Request&, Reply& reply) { reply.wait = 3000ms; } },
        { "a byte at a time", [](const Request&, Reply& reply) { reply.part = 1; reply.partWait = 20ms; } },
    };
    std::vector<std::thread> threads;

    // Each with a server and a store of its own, all at once.
    for (size_t i = 0; i < std::size(ways); i++) {
        threads.emplace_back([&, i] {
            const Way& way = ways[i];
            const std::string folder = "wrong-" + std::to_string(i);
            TestServer server(built);
            const Client client = Open(Options(server.Address(), folder));
            const auto report = [&](const char* what) {
                printf("%s: %s (%s)\n", way.name, what, client.server->GetTrouble().c_str());
                s_failed++;
            };

            if (!client) {
                report("not opened");
                return;
            }

            // Twice, then as it should be.
            const auto count = std::make_shared<std::atomic<uint32_t>>(0);
            server.SetReply([way, count](const Request& request, Reply& reply) {
                if (IsData(request) && (*count)++ < 2) {
                    way.change(request, reply);
                }
            });
            const std::shared_ptr<FileGroup> group = client.server->Plan(ListOf(client, std::vector<BuiltFile>(files.begin() + 5, files.end())));
            client.server->Start(group, Priority::Rest);
            group->Wait();

            if (group->GetState() != GroupState::Here || !HoldsAll(client, std::vector<BuiltFile>(files.begin() + 5, files.end()))) {
                report("not all came after two wrong answers");
            }

            if (client.server->GetTrouble().empty()) {
                report("nothing was told");
            }

            // For one file always: the others come.
            CatalogueEntry entry;
            client.storage->GetCatalogue().FindNumber(LARGE, LANGUAGE_FR_FR, entry);
            const std::string name = entry.key.Text();
            server.SetReply([way, name](const Request& request, Reply& reply) {
                if (IsData(request) && request.path.ends_with(name)) {
                    way.change(request, reply);
                }
            });
            const Clock::time_point start = Clock::now();
            File bytes;
            std::thread other([&] {
                if (!Holds(client, files[1])) {
                    report("a file beside did not come");
                }
            });
            const ReadResult result = ReadNumber(client, LARGE, LANGUAGE_FR_FR, bytes);
            other.join();

            // One that is cut again and again may come all the same.
            if (Seconds(start) > 12.0 || (result == ReadResult::Read ? bytes != files[0].bytes : result != ReadResult::Missing)) {
                printf("%s: result %d after %.1f s\n", way.name, static_cast<int>(result), Seconds(start));
                report("the read did not end as it should");
            }

            // And once it is right again, it is there.
            server.SetReply({});

            if (!WaitFor([&] { return Holds(client, files[0]); }, 6000ms)) {
                report("it did not come once the server was right");
            }
        });
    }

    for (std::thread& thread : threads) {
        thread.join();
    }

    // A file the server has not: at once.
    TestServer server(built);
    const Client client = Open(Options(server.Address(), "missing"));
    CHECK(client);
    server.SetReply([](const Request& request, Reply& reply) {
        if (IsData(request)) {
            reply = Reply();
            reply.status = 404;
        }
    });
    const Clock::time_point start = Clock::now();
    File bytes;
    CHECK(ReadNumber(client, LARGE, LANGUAGE_FR_FR, bytes) == ReadResult::Missing && Seconds(start) < 0.5 && client.server->GetTrouble().find("404") != std::string::npos);
    const std::shared_ptr<FileGroup> group = client.server->Plan(ListOf(client, files));
    client.server->Start(group, Priority::Rest);
    group->Wait();
    CHECK(group->GetState() == GroupState::Failed && group->GetFailed() == group->GetPieces());
}

/// No server any more, in the middle: who waits is let go in time, nobody waits after that, and all goes on when it is back.
void CheckSilence() {
    const std::vector<BuiltFile> files = Files();
    TestServer server(BuildStorage(files, 1, NoDamage));
    const Client client = Open(Options(server.Address(), "silence"));
    CHECK(client && Holds(client, files[5]));
    server.SetOpen(false);
    Clock::time_point start = Clock::now();
    File bytes;
    CHECK(ReadNumber(client, FIRST_MANY + 1, LANGUAGE_FR_FR, bytes) == ReadResult::Missing && Seconds(start) < 5.0);
    CHECK(client.server->GetStatus().state == DownloadState::Unreachable);
    start = Clock::now();
    CHECK(ReadNumber(client, FIRST_MANY + 2, LANGUAGE_FR_FR, bytes) == ReadResult::Missing && Seconds(start) < 0.05 && Holds(client, files[5]));
    // A group stays and waits for the server.
    const std::shared_ptr<FileGroup> group = client.server->Plan(ListOf(client, files));
    client.server->Start(group, Priority::Rest);
    std::this_thread::sleep_for(300ms);
    CHECK(!group->HasEnded());
    server.SetOpen(true);
    group->Wait();
    CHECK(group->GetState() == GroupState::Here && client.server->GetStatus().state == DownloadState::Online && HoldsAll(client, files));
}

/// Holds every other thread of the process, as a computer does that sleeps or has no time for it.
void HoldOthers(std::chrono::milliseconds time) {
    std::vector<HANDLE> threads;
    THREADENTRY32 entry = {};
    entry.dwSize = sizeof(entry);
    const HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);

    for (BOOL found = Thread32First(list, &entry); found; found = Thread32Next(list, &entry)) {
        if (entry.th32OwnerProcessID == GetCurrentProcessId() && entry.th32ThreadID != GetCurrentThreadId()) {
            if (const HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME, FALSE, entry.th32ThreadID)) {
                threads.push_back(thread);
            }
        }
    }

    CloseHandle(list);

    // Nothing that takes a lock until they run again: one of them may have it.
    for (const HANDLE thread : threads) {
        SuspendThread(thread);
    }

    Sleep(static_cast<DWORD>(time.count()));

    for (const HANDLE thread : threads) {
        ResumeThread(thread);
    }

    for (const HANDLE thread : threads) {
        CloseHandle(thread);
    }
}

/// The client itself is held up in the middle of a question, for longer than a server may be silent: that is no silence of the server.
void CheckHeldUp() {
    const std::vector<BuiltFile> files = Files();
    TestServer server(BuildStorage(files, 1, NoDamage));
    const Client client = Open(Options(server.Address(), "held-up"));
    CHECK(client);
    server.SetReply([](const Request&, Reply& reply) { reply.wait = 200ms; });

    for (uint32_t i = 0; i < 5; i++) {
        ReadResult result = ReadResult::Missing;
        std::thread reader([&] {
            File bytes;
            result = ReadNumber(client, FIRST_MANY + 50 * i, LANGUAGE_FR_FR, bytes);
        });
        std::this_thread::sleep_for(100ms);
        HoldOthers(1500ms);
        reader.join();
        CHECK(result == ReadResult::Read);
        CHECK(client.server->GetStatus().state == DownloadState::Online);
    }
}

void CopyStore(const fs::path& from, const fs::path& to) {
    fs::remove_all(to);
    fs::create_directories(to);

    // The index first or last, as a crash would have it: what it names must be there in both.
    for (const auto& entry : fs::recursive_directory_iterator(from)) {
        std::error_code failed;
        const fs::path place = to / fs::relative(entry.path(), from);

        if (entry.is_directory()) {
            fs::create_directories(place, failed);
        } else {
            // A file somebody writes: read with leave to be written.
            const DiskHandle file(entry.path(), DiskMode::ReadShared);
            uint64_t size = 0;

            if (file && file.GetSize(size)) {
                File bytes(static_cast<size_t>(size));
                file.ReadAt(0, bytes);
                std::ofstream(place, std::ios::binary).write(std::string(bytes.begin(), bytes.end()).data(), static_cast<std::streamsize>(size));
            }
        }
    }
}

/// Every file a store says it has is right. @return how many
uint32_t CheckHere(const Client& client, const std::vector<BuiltFile>& files) {
    uint32_t here = 0;

    for (const BuiltFile& file : files) {
        if (file.number != 102 && IsHere(client, file.number)) {
            here++;
            CHECK(Holds(client, file, WhenAbsent::Answer));
        }
    }

    return here;
}

/// Stopped at any time, by its end or by a crash, a store is right, and what it had does not come again.
void CheckResume() {
    const std::vector<BuiltFile> files = Files();
    const BuiltStorage built = BuildStorage(files, 1, NoDamage);
    TestServer server(built);
    const ServerOptions options = Options(server.Address(), "resume");
    ServerOptions crashed = Options(server.Address(), "crashed");
    std::mt19937 random(3);
    uint32_t stops = 0;
    bool isWhole = false;
    server.SetReply([](const Request& request, Reply& reply) {
        if (IsData(request)) {
            reply.part = 128 << 10;
            reply.partWait = 1ms;
        }
    });

    for (; stops < 60 && !isWhole; stops++) {
        const Client client = Open(options);
        CHECK(client);
        const std::shared_ptr<FileGroup> group = client.server->Plan(ListOf(client, files));
        client.server->Start(group, Priority::Rest);
        std::this_thread::sleep_for(std::chrono::milliseconds(20 + random() % 200));

        if (stops % 4 == 1) {
            CopyStore(options.store.folder, crashed.store.folder);
            // Its first download may be cut before the last build is written: then it has nothing to say.
            crashed.address = server.Address();
            const Client after = Open(crashed);
            CHECK(after);
            CheckHere(after, files);
        }

        client.server->Stop();
        CHECK(group->HasEnded());
        isWhole = group->GetState() == GroupState::Here;
        CheckHere(client, files);
    }

    // On a busy computer the copy above takes long, and as much more comes meanwhile.
    CHECK(isWhole && stops > 2);
    server.SetOpen(false);
    {
        const Client client = Open(options);
        CHECK(CheckHere(client, files) == files.size() - 2);
    }
    const uint64_t sent = server.GetBytesSent();
    printf("  %u stops, %.1f MB sent for %.1f MB\n", stops, static_cast<double>(sent) / 1048576, static_cast<double>(SizeOf(built)) / 1048576);
    // Each stop may lose what was on its way: a block or a small file for each connection, and what the system had sent ahead.
    CHECK(sent < SizeOf(built) + stops * 4 * (512 << 10));

    // A large file goes on from its last good block.
    TestServer again(built);
    const ServerOptions large = Options(again.Address(), "large");
    CatalogueEntry entry;
    {
        const Client client = Open(large);
        client.storage->GetCatalogue().FindNumber(LARGE, LANGUAGE_FR_FR, entry);
        again.SetReply([](const Request& request, Reply& reply) { reply.part = 64 << 10; reply.partWait = 2ms; });
        FileList list(*client.storage, LANGUAGE_FR_FR);
        list.AddNumber(LARGE);
        const std::shared_ptr<FileGroup> group = client.server->Plan(list);
        client.server->Start(group, Priority::Rest);
        CHECK(WaitFor([&] { return group->GetBytesDone() > 2'500'000; }, 5000ms));
    }
    again.TakeRequests();
    again.SetReply({});
    const Client client = Open(large);
    FileList list(*client.storage, LANGUAGE_FR_FR);
    list.AddNumber(LARGE);
    CHECK(client.server->Plan(list)->GetBytes() < 4'000'000 && Holds(client, files[0]));

    for (const Request& request : again.TakeRequests()) {
        CHECK(!IsData(request) || request.range->first > 2'000'000);
    }
}

/// Indexes and data that the disk changed or lost: nothing wrong is read, and what is damaged comes again.
void CheckDamagedStore() {
    std::vector<BuiltFile> files = Files();
    files.erase(files.begin(), files.begin() + 5);
    TestServer server(BuildStorage(files, 1, NoDamage));
    const ServerOptions options = Options(server.Address(), "damage");
    {
        const Client client = Open(options);
        const std::shared_ptr<FileGroup> group = client.server->Plan(ListOf(client, files));
        client.server->Start(group, Priority::Rest);
        group->Wait();
        CHECK(HoldsAll(client, files));
    }
    const std::string good = FOLDER + "/damage-good";
    CopyStore(options.store.folder, good);
    std::mt19937 random(9);
    const auto change = [&](const fs::path& path, const std::function<void(File&)>& harm) {
        File bytes;
        {
            std::ifstream in(path, std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(in), {});
        }
        harm(bytes);
        std::ofstream(path, std::ios::binary).write(std::string(bytes.begin(), bytes.end()).data(), static_cast<std::streamsize>(bytes.size()));
    };
    const auto flip = [&](uint32_t count) {
        return [&random, count](File& bytes) {
            for (uint32_t i = 0; i < count && !bytes.empty(); i++) {
                bytes[random() % bytes.size()] ^= static_cast<uint8_t>(1 + random() % 255);
            }
        };
    };
    const auto cut = [&](File& bytes) { bytes.resize(random() % (bytes.size() + 1)); };
    const auto grow = [&](File& bytes) { bytes.resize(bytes.size() + 1 + random() % 200, static_cast<uint8_t>(random())); };
    const auto empty = [](File& bytes) { bytes.clear(); };

    for (uint32_t round = 0; round < 40; round++) {
        CopyStore(good, options.store.folder);
        const fs::path index = options.store.folder / "0000.index";
        const fs::path data = options.store.folder / "0000.data";
        // Of the index, of the data, of both.
        const uint32_t what = round % 8;

        if (what == 0 || what == 6) {
            change(index, flip(5));
        } else if (what == 1) {
            change(index, cut);
        } else if (what == 2) {
            change(index, grow);
        } else if (what == 3) {
            change(index, empty);
        }

        if (what == 4 || what == 6) {
            change(data, flip(5));
        } else if (what == 5) {
            change(data, cut);
        } else if (what == 7) {
            fs::remove(round % 16 == 7 ? data : index);
        }

        {
            const Client client = Open(options);
            CHECK(client && HoldsAll(client, files));
        }

        // The word that some were damaged is kept: the second time nothing comes.
        server.TakeRequests();
        const Client client = Open(options);
        CHECK(client && HoldsAll(client, files) && CheckHere(client, files) == files.size());

        if (const size_t questions = server.TakeRequests().size(); questions != 2) {
            printf("damage of kind %u, the second time: %zu questions\n", what, questions);
            s_failed++;
        }
    }

    // Without the server a damaged file is a missing one, and the others are read.
    CopyStore(good, options.store.folder);
    change(options.store.folder / "0000.data", flip(3));
    server.SetOpen(false);
    const Client client = Open(options);
    uint32_t missing = 0;

    for (const BuiltFile& file : files) {
        File bytes;
        const ReadResult result = ReadNumber(client, file.number, LANGUAGE_FR_FR, bytes);
        CHECK(result == ReadResult::Read ? bytes == file.bytes : result == ReadResult::Missing);
        missing += result != ReadResult::Read;
    }

    CHECK(missing > 0 && missing <= 3);
}

/// The lists of a build that the disk changed come again, when nothing else is left of the build.
void CheckDamagedLists() {
    const std::vector<BuiltFile> files = Files();
    const BuiltStorage built = BuildStorage(files, 1, NoDamage);

    for (const SourceKind kind : { SourceKind::Config, SourceKind::Data, SourceKind::Index }) {
        TestServer server(built);
        const ServerOptions options = Options(server.Address(), "lists-" + std::to_string(static_cast<uint32_t>(kind)));
        CHECK(Open(options));
        const fs::path data = options.store.folder / "0000.data";
        File bytes = ReadDisk(data);
        uint32_t harmed = 0;

        for (const auto& [place, content] : built.files) {
            if (place.first != kind) {
                continue;
            }

            if (const auto at = std::search(bytes.begin(), bytes.end(), content.begin(), content.end()); at != bytes.end()) {
                at[static_cast<ptrdiff_t>(content.size() / 2)] ^= 1;
                harmed++;
            }
        }

        WriteDisk(data, bytes);
        CHECK(harmed > 0);

        // The second time they are right in the store.
        for (const bool isFirst : { true, false }) {
            fs::remove_all(options.store.folder / "servers");
            server.TakeRequests();
            const Client client = Open(options);

            if (!client) {
                printf("  %u lists of kind %u damaged: %s\n", harmed, static_cast<uint32_t>(kind), client.error.c_str());
            }

            CHECK(client && !client.server->IsLastBuild() && Holds(client, files[5]));
            const size_t questions = server.TakeRequests().size();
            CHECK(isFirst ? questions == 3 + harmed : questions == 2);
        }
    }
}

/// A piece larger than the room waits by itself: all that is smaller comes.
void CheckLittleRoom() {
    const std::vector<BuiltFile> files = Files();
    TestServer server(BuildStorage(files, 1, NoDamage));
    ServerOptions options = Options(server.Address(), "room");
    std::atomic<uint64_t> room = 4 << 20;
    options.store.freeSpace = [&] { return room.load(); };
    options.download.quiet = 15s;
    options.download.patience = 20s;
    const Client client = Open(options);
    CHECK(client);
    const uint64_t before = server.GetBytesSent();
    const std::shared_ptr<FileGroup> group = client.server->Plan(ListOf(client, files));
    client.server->Start(group, Priority::Rest);
    const Clock::time_point start = Clock::now();
    uint32_t read = 0;

    for (size_t i = 5; i < 105; i++) {
        read += Holds(client, files[i]);
    }

    CHECK(read == 100 && Seconds(start) < 3.0);
    CHECK(WaitFor([&] { return CheckHere(client, files) == files.size() - 3; }, 5000ms));
    CHECK(!group->HasEnded() && client.server->GetStatus().state == DownloadState::DiskFull && client.server->GetTrouble().find("room") != std::string::npos);
    CHECK(server.GetBytesSent() - before < 5'500'000);
    // Who waits for that one is told at once, and the group goes on waiting for room.
    const Clock::time_point asked = Clock::now();
    File bytes;
    CHECK(ReadNumber(client, LARGE, LANGUAGE_FR_FR, bytes) == ReadResult::Missing && Seconds(asked) < 0.5 && !group->HasEnded());
    room = 50 << 20;
    CHECK(WaitFor([&] { return group->HasEnded(); }, 5000ms) && group->GetState() == GroupState::Here && HoldsAll(client, files));
    CHECK(client.server->GetStatus().state == DownloadState::Online);

    // Just enough room for a large file, that the file itself takes: what is written of it is not counted again, not even after a cut.
    ServerOptions tight = Options(server.Address(), "room-tight");
    tight.store.freeSpace = [folder = tight.store.folder] {
        uint64_t used = 0;
        std::error_code failed;

        for (const auto& entry : fs::directory_iterator(folder, failed)) {
            used += entry.path().extension() == ".data" ? fs::file_size(entry.path(), failed) : 0;
        }

        return used < 6'500'000 ? 6'500'000 - used : 0;
    };
    const Client second = Open(tight);
    CHECK(second);
    std::atomic<uint32_t> cuts = 0;
    server.SetReply([&](const Request& request, Reply& reply) {
        reply.part = 64 << 10;
        reply.partWait = 2ms;

        if (IsData(request) && request.range->first > 3'000'000 && !cuts++) {
            reply.cutAt = reply.body.size() / 2;
        }
    });
    const std::shared_ptr<FileGroup> large = second.server->Plan(ListOf(second, { files[0] }));
    second.server->Start(large, Priority::Rest);
    bool wasFull = false;
    CHECK(WaitFor([&] {
        wasFull = wasFull || second.server->GetStatus().state != DownloadState::Online;
        return large->HasEnded();
    }, 5000ms));
    CHECK(cuts > 0 && !wasFull && large->GetState() == GroupState::Here && Holds(second, files[0]));
}

/// No room, then room; and a disk that refuses a write.
void CheckFullDisk() {
    const std::vector<BuiltFile> files = Files();
    TestServer server(BuildStorage(files, 1, NoDamage));
    ServerOptions options = Options(server.Address(), "full");
    std::atomic<uint64_t> room = 50 << 20;
    options.store.freeSpace = [&] { return room.load(); };
    options.store.keepFree = 10 << 20;
    const Client client = Open(options);
    CHECK(client && client.server->GetRoom() == 40 << 20);
    room = 10 << 20;
    File bytes;
    Clock::time_point start = Clock::now();
    CHECK(ReadNumber(client, FIRST_MANY, LANGUAGE_FR_FR, bytes) == ReadResult::Missing && Seconds(start) < 1.0);
    CHECK(client.server->GetStatus().state == DownloadState::DiskFull && client.server->GetTrouble().find("full") != std::string::npos);
    const std::shared_ptr<FileGroup> group = client.server->Plan(ListOf(client, files));
    client.server->Start(group, Priority::Rest);
    std::this_thread::sleep_for(400ms);
    CHECK(!group->HasEnded() && client.server->GetStatus().state == DownloadState::DiskFull);
    room = 50 << 20;
    group->Wait();
    CHECK(group->GetState() == GroupState::Here && HoldsAll(client, files));

    // Another handle holds the bytes behind what is written: the system refuses each write.
    const ServerOptions held = Options(server.Address(), "held");
    const Client other = Open(held);
    CHECK(other && Holds(other, files[5]));
    const HANDLE file = CreateFileW((held.store.folder / "0000.data").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    OVERLAPPED place = {};
    CHECK(LockFileEx(file, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1 << 30, 0, &place));
    CHECK(ReadNumber(other, FIRST_MANY + 1, LANGUAGE_FR_FR, bytes) == ReadResult::Missing && other.server->GetStatus().state == DownloadState::DiskFull);
    CloseHandle(file);
    CHECK(WaitFor([&] { return other.server->GetStatus().state == DownloadState::Online; }, 3000ms) && HoldsAll(other, files));
}

/// Several threads that want the same piece ask once; what a thread waits for goes before the rest; a limit holds, and changes at once.
void CheckQueue() {
    const std::vector<BuiltFile> files = Files();
    const BuiltStorage built = BuildStorage(files, 1, NoDamage);
    TestServer server(built);
    {
        const Client client = Open(Options(server.Address(), "same"));
        server.TakeRequests();
        server.SetReply([](const Request&, Reply& reply) { reply.wait = 50ms; });
        std::barrier start(8);
        std::atomic<uint32_t> right = 0;
        std::vector<std::thread> threads;

        for (uint32_t i = 0; i < 8; i++) {
            threads.emplace_back([&] {
                start.arrive_and_wait();
                right += Holds(client, files[7]);
            });
        }

        for (std::thread& thread : threads) {
            thread.join();
        }

        CHECK(right == 8 && server.TakeRequests().size() == 1);
    }
    {
        // The rest takes all but one connection, for as long as it can.
        const Client client = Open(Options(server.Address(), "first"));
        server.SetReply([](const Request& request, Reply& reply) {
            if (request.range && request.range->second - request.range->first > 100'000) {
                reply.part = 16 << 10;
                reply.partWait = 20ms;
            }
        });
        const std::shared_ptr<FileGroup> group = client.server->Plan(ListOf(client, files));
        client.server->Start(group, Priority::Rest);
        std::this_thread::sleep_for(100ms);
        const Clock::time_point start = Clock::now();
        // The last of its archive: far behind in the queue.
        CHECK(Holds(client, files.back()) && Seconds(start) < 0.2 && !group->HasEnded());
        CHECK(server.GetMostAtOnce() <= 4 && client.server->GetStatus().bytesPerSecond > 0);
        const Clock::time_point cancelled = Clock::now();
        group->Cancel();
        group->Wait();
        CHECK(group->GetState() == GroupState::Cancelled && Seconds(cancelled) < 0.1);
        server.SetReply({});
        CHECK(WaitFor([&] { return !client.server->GetStatus().bytesPerSecond; }, 25000ms));
    }
    {
        // Each large file is one block, and no two of them may be held in memory: they come one after the other, and what is small with them.
        const std::vector<BuiltFile> blocks = {
            { "", 1, LANGUAGE_ALL, Random(2'000'000, 11), true, false, 4 << 20 },
            { "", 2, LANGUAGE_ALL, Random(2'000'000, 12), true, false, 4 << 20 },
            { "", 3, LANGUAGE_ALL, Random(2'000'000, 13), true, false, 4 << 20 },
            { "", 4, LANGUAGE_ALL, Random(1'000, 14) },
        };
        TestServer slow(BuildStorage(blocks, 1, NoDamage));
        ServerOptions options = Options(slow.Address(), "held");
        options.download.mostHeld = 500'000;
        const Client client = Open(options);
        slow.SetReply([](const Request&, Reply& reply) { reply.part = 64 << 10; reply.partWait = 5ms; });
        const std::shared_ptr<FileGroup> group = client.server->Plan(ListOf(client, blocks));
        client.server->Start(group, Priority::Rest);
        CHECK(WaitFor([&] { return group->HasEnded(); }, 10000ms) && group->GetState() == GroupState::Here && HoldsAll(client, blocks) && client.server->GetTrouble().empty());
    }
    {
        const Client client = Open(Options(server.Address(), "limit"));
        client.server->SetLimit(1'000'000);
        const uint64_t before = server.GetBytesSent();
        const std::shared_ptr<FileGroup> group = client.server->Plan(ListOf(client, files));
        client.server->Start(group, Priority::Rest);
        std::this_thread::sleep_for(2000ms);
        const double done = static_cast<double>(client.server->GetStatus().bytesReceived);
        printf("  limit of 1 MB/s: %.2f MB in 2 s, %.2f MB left the server\n", done / 1e6, static_cast<double>(server.GetBytesSent() - before) / 1e6);
        CHECK(done > 1'200'000 && done < 2'700'000 && !group->HasEnded());
        const Clock::time_point start = Clock::now();
        client.server->SetLimit(0);
        group->Wait();
        CHECK(group->GetState() == GroupState::Here && Seconds(start) < 1.5 && HoldsAll(client, files));
    }
}

uint32_t CountThreads() {
    const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 one = {};
    one.dwSize = sizeof(one);
    uint32_t count = 0;

    for (BOOL goesOn = Thread32First(all, &one); goesOn; goesOn = Thread32Next(all, &one)) {
        count += one.th32OwnerProcessID == GetCurrentProcessId();
    }

    CloseHandle(all);
    return count;
}

/// The end of the source while others wait: at once, at any step of the exchange.
void CheckStop() {
    const std::vector<BuiltFile> files = Files();
    TestServer server(BuildStorage(files, 1, NoDamage));
    const uint32_t threadsBefore = CountThreads();
    server.SetReply([](const Request& request, Reply& reply) {
        if (IsData(request)) {
            reply.wait = 10000ms;
        }
    });
    ServerOptions options = Options(server.Address(), "stop");
    options.download.quiet = 20s;
    options.download.patience = 20s;

    for (const uint32_t delay : { 0u, 1u, 5u, 100u }) {
        const Client client = Open(options);
        CHECK(client);
        std::atomic<uint32_t> let = 0;
        std::vector<std::thread> readers;

        for (uint32_t i = 0; i < 6; i++) {
            readers.emplace_back([&, i] {
                File bytes;
                let += ReadNumber(client, FIRST_MANY + 10 + i, LANGUAGE_FR_FR, bytes) == ReadResult::Missing;
            });
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(delay));
        const Clock::time_point start = Clock::now();
        client.server->Stop();

        for (std::thread& reader : readers) {
            reader.join();
        }

        CHECK(let == 6 && Seconds(start) < 0.5 && client.server->GetStatus().state == DownloadState::Stopped);
        // After it nobody waits, and what is here is read.
        File bytes;
        CHECK(ReadNumber(client, FIRST_MANY + 1, LANGUAGE_FR_FR, bytes) == ReadResult::Missing);
        client.server->Start(client.server->Plan(ListOf(client, files)), Priority::Rest);
    }

    // While the first text is waited for.
    server.SetReply([](const Request&, Reply& reply) { reply.wait = 10000ms; });
    options.store.folder = FOLDER + "/stop-first";
    auto source = std::make_unique<ServerSource>(options);
    ServerSource& waiting = *source;
    Storage storage(std::move(source));
    std::thread stopper([&] {
        std::this_thread::sleep_for(100ms);
        waiting.Stop();
    });
    const Clock::time_point start = Clock::now();
    std::string error;
    CHECK(!storage.Open(waiting.GetCataloguePath(), error) && error.find("stopped") != std::string::npos && Seconds(start) < 0.5);
    stopper.join();

    // In the pause between two questions: the next one is not waited for.
    std::atomic<uint32_t> questions = 0;
    server.SetReply([&](const Request&, Reply& reply) {
        if (questions++) {
            reply.wait = 10000ms;
        } else {
            reply = Reply();
            reply.status = 500;
        }
    });
    options.download.quiet = 5s;
    options.store.folder = FOLDER + "/stop-pause";
    auto paused = std::make_unique<ServerSource>(options);
    ServerSource& pausing = *paused;
    Storage late(std::move(paused));
    Clock::time_point stopped;
    std::thread pauseStopper([&] {
        std::this_thread::sleep_for(120ms);
        stopped = Clock::now();
        pausing.Stop();
    });
    CHECK(!late.Open(pausing.GetCataloguePath(), error) && error.find("stopped") != std::string::npos);
    pauseStopper.join();
    CHECK(Seconds(stopped) < 0.5);

    // Those of the system for the network stay a while; ours are gone.
    server.SetOpen(false);
    CHECK(WaitFor([&] { return CountThreads() <= threadsBefore + 8; }, 1000ms));
}

/// Groups at their edges: how one ends, and what ends it.
void CheckGroups() {
    const std::vector<BuiltFile> files = Files();
    const BuiltStorage built = BuildStorage(files, 1, NoDamage);
    TestServer server(built);
    {
        const Client client = Open(Options(server.Address(), "groups"));
        CHECK(client);
        // Who waited may take down all that the function uses.
        const auto told = std::make_shared<std::atomic<bool>>(false);
        const std::shared_ptr<FileGroup> group = client.server->Plan(ListOf(client, { files[5] }));
        client.server->Start(group, Priority::Soon, [told](const FileGroup&) {
            std::this_thread::sleep_for(200ms);
            *told = true;
        });
        group->Wait();
        CHECK(*told && told.use_count() == 1);

        // One that was cancelled before its start tells it all the same.
        const std::shared_ptr<FileGroup> cancelled = client.server->Plan(ListOf(client, { files[6] }));
        cancelled->Cancel();
        cancelled->Wait();
        std::atomic<uint32_t> ends = 0;
        client.server->Start(cancelled, Priority::Rest, [&](const FileGroup& ended) { ends += ended.GetState() == GroupState::Cancelled; });
        CHECK(WaitFor([&] { return ends == 1; }, 500ms));

        // Sizes no stored file has.
        std::vector<std::shared_ptr<FileGroup>> wrong;

        for (const uint32_t size : { 1u, 5u, 11u, 12u, 35u }) {
            CatalogueEntry entry;
            CHECK(client.storage->GetCatalogue().FindNumber(FIRST_MANY + 10 + size, LANGUAGE_FR_FR, entry));
            entry.packedSize = size;
            FileList list(*client.storage, LANGUAGE_FR_FR);
            list.Add(entry);
            wrong.push_back(client.server->Plan(list));
            client.server->Start(wrong.back(), Priority::Rest);
        }

        CHECK(WaitFor([&] { return std::ranges::all_of(wrong, [](const auto& one) { return one->GetState() == GroupState::Failed; }); }, 4000ms));
    }

    // The start of a large file is found damaged while its end arrives: the group ends when all of it is here.
    const ServerOptions options = Options(server.Address(), "groups-damage");
    server.SetReply([](const Request&, Reply& reply) { reply.part = 64 << 10; reply.partWait = 5ms; });
    {
        const Client client = Open(options);
        const std::shared_ptr<FileGroup> group = client.server->Plan(ListOf(client, { files[0] }));
        client.server->Start(group, Priority::Rest);
        CHECK(WaitFor([&] { return group->GetBytesDone() > 2'500'000; }, 5000ms));
    }
    uint32_t harmed = 0;

    for (const auto& entry : fs::directory_iterator(options.store.folder)) {
        if (entry.path().extension() != ".data") {
            continue;
        }

        File bytes = ReadDisk(entry.path());

        for (const auto& [place, content] : built.files) {
            if (content.size() < 5'000'000 || place.first != SourceKind::Data) {
                continue;
            }

            if (const auto at = std::search(bytes.begin(), bytes.end(), content.begin(), content.begin() + 1000); at != bytes.end()) {
                at[100'000] ^= 1;
                harmed++;
            }
        }

        WriteDisk(entry.path(), bytes);
    }

    CHECK(harmed == 1);
    const Client client = Open(options);
    const std::shared_ptr<FileGroup> group = client.server->Plan(ListOf(client, { files[0] }));
    client.server->Start(group, Priority::Rest);
    std::this_thread::sleep_for(50ms);
    std::thread reader([&] { CHECK(Holds(client, files[0])); });
    group->Wait();
    CHECK(group->GetState() == GroupState::Here && IsHere(client, LARGE));
    reader.join();
}

/// The first server of two is no good, each time in another way: all comes from the second.
void CheckTwoServers() {
    const std::vector<BuiltFile> files = Files();
    const BuiltStorage built = BuildStorage(files, 1, NoDamage);
    const ReplyFunc ways[] = {
        [](const Request&, Reply& reply) { reply = Reply(); reply.status = 500; },
        [](const Request&, Reply& reply) { reply = Reply(); reply.status = 404; },
        [](const Request&, Reply& reply) { std::ranges::fill(reply.body, uint8_t(7)); },
        [](const Request&, Reply& reply) { reply.cutAt = 0; },
    };

    for (size_t i = 0; i < std::size(ways); i++) {
        TestServer first(built);
        TestServer second(built);
        first.SetHosts("|" + first.Address() + "/?maxhosts=4 " + second.Address());
        first.SetReply([&](const Request& request, Reply& reply) {
            if (IsData(request)) {
                ways[i](request, reply);
            }
        });
        const Client client = Open(Options(first.Address(), "servers-" + std::to_string(i)));
        CHECK(client);
        const Clock::time_point start = Clock::now();
        const std::shared_ptr<FileGroup> group = client.server->Plan(ListOf(client, files));
        client.server->Start(group, Priority::Rest);
        group->Wait();
        CHECK(group->GetState() == GroupState::Here && Seconds(start) < 3.0 && HoldsAll(client, files));
    }
}

/// Two clients started from one folder, then a third.
void CheckTwoClients() {
    const std::vector<BuiltFile> files = Files();
    TestServer server(BuildStorage(files, 1, NoDamage));
    const ServerOptions options = Options(server.Address(), "two");
    {
        const Client first = Open(options);
        const Client second = Open(options);
        CHECK(first && second);

        for (size_t i = 0; i < files.size(); i++) {
            const Client& client = i % 2 ? first : second;
            const bool holds = Holds(client, files[i]);
            CHECK(holds);

            if (!holds) {
                printf("  file %zu, state %d: %s\n", i, static_cast<int>(client.server->GetStatus().state), client.server->GetTrouble().c_str());
            }
        }

        CHECK(HoldsAll(first, files) && HoldsAll(second, files));
    }
    server.SetOpen(false);
    CHECK(HoldsAll(Open(options), files, WhenAbsent::Answer));
}

/// A new build brings what changed; one that cannot be had leaves the last one; another server shares what is the same.
void CheckBuilds() {
    const std::vector<BuiltFile> files = Files();
    const std::vector<BuiltFile> changed = Files(7);
    TestServer server(BuildStorage(files, 1, NoDamage));
    const ServerOptions options = Options(server.Address(), "builds");
    const auto takeAll = [&](const Client& client, const std::vector<BuiltFile>& all) {
        const std::shared_ptr<FileGroup> group = client.server->Plan(ListOf(client, all));
        client.server->Start(group, Priority::Soon);
        group->Wait();
        return group->GetBytes();
    };
    {
        const Client client = Open(options);
        CHECK(client && takeAll(client, files) > 8'000'000);
    }
    const BuiltStorage next = BuildStorage(changed, 1, NoDamage);
    server.SetStorage(next);
    // The lists of the new one do not come.
    server.SetReply([](const Request& request, Reply& reply) {
        if (request.path.ends_with(".index")) {
            reply = Reply();
            reply.status = 404;
        }
    });
    {
        const Client client = Open(options);
        CHECK(client && client.server->IsLastBuild() && HoldsAll(client, files));
    }
    server.SetReply({});
    {
        const Client client = Open(options);
        CHECK(client && !client.server->IsLastBuild() && client.storage->WasCatalogueMade());
        const uint64_t bytes = takeAll(client, changed);
        CHECK(bytes > 100'000 && bytes < 1'000'000 && HoldsAll(client, changed));
    }

    // A new build whose files are said to be where they are not: the last one still comes from where it was.
    TestServer moved(BuildStorage(files, 1, NoDamage));
    const ServerOptions gone = Options(moved.Address(), "moved");
    CHECK(Open(gone));
    moved.SetStorage(next);
    moved.SetReply([](const Request& request, Reply& reply) {
        if (request.path.ends_with("/cdns")) {
            std::string text(reply.body.begin(), reply.body.end());
            text.replace(text.find("tpr/test"), 8, "tpr/gone");
            reply.body.assign(text.begin(), text.end());
        }
    });
    {
        const Client client = Open(gone);
        CHECK(client && client.server->IsLastBuild() && HoldsAll(client, files));
    }

    // The same files at another address: only its lists come.
    TestServer other(next);
    ServerOptions elsewhere = options;
    elsewhere.address = other.Address();
    const Client client = Open(elsewhere);
    CHECK(client && takeAll(client, changed) == 0 && HoldsAll(client, changed));

    // A first server that is not there, then one that is.
    TestServer two(next);
    two.SetHosts("|http://127.0.0.1:1/?maxhosts=2 " + two.Address());
    ServerOptions remote = Options(two.Address(), "hosts");
    remote.download.quiet = 3s;
    remote.download.patience = 10s;
    const Client third = Open(remote);
    CHECK(third && Holds(third, changed[1]));
}

/// What a hostile server can say with hashes that are right: it may give another content, and no more.
void CheckHostileLists(uint32_t seed) {
    std::vector<BuiltFile> files = Files();
    files.erase(files.begin(), files.begin() + 5);
    files.resize(30);
    std::mt19937 random(seed);
    TestServer server(BuildStorage(files, 1, NoDamage));

    for (uint32_t i = 0; i < 50; i++) {
        const auto part = static_cast<BuiltPart>(i % 5);
        uint32_t skip = random() % 4;
        server.SetStorage(BuildStorage(files, 1 + i % 2, [&](BuiltPart one, File& bytes) {
            if (one != part || bytes.empty() || (part != BuiltPart::Root && part != BuiltPart::Encoding && skip-- != 0)) {
                return;
            }

            for (uint32_t change = random() % 4 + 1; change; change--) {
                const size_t at = random() % (random() % 2 ? std::min<size_t>(bytes.size(), 64) : bytes.size());
                bytes[at] = random() % 3 ? static_cast<uint8_t>(random()) : 0xFF;
            }
        }));
        ServerOptions options = Options(server.Address(), "hostile-" + std::to_string(seed));
        options.download.patience = 300ms;
        const Clock::time_point start = Clock::now();

        if (const Client client = Open(options); client) {
            const std::shared_ptr<FileGroup> group = client.server->Plan(ListOf(client, files));
            client.server->Start(group, Priority::Rest);
            group->Wait();
            File bytes;

            for (const BuiltFile& file : files) {
                ReadNumber(client, file.number, LANGUAGE_FR_FR, bytes, WhenAbsent::Answer);
            }
        } else {
            CHECK(!client.error.empty());
        }

        CHECK(Seconds(start) < 6.0);

        if (i % 10 == 9) {
            fs::remove_all(options.store.folder);
        }
    }
}

void CheckHostile() {
    std::vector<std::thread> threads;

    for (uint32_t seed = 1; seed <= 6; seed++) {
        threads.emplace_back(CheckHostileLists, seed);
    }

    for (std::thread& thread : threads) {
        thread.join();
    }

    TestServer server(BuildStorage(Files(), 1, NoDamage));

    // An endless text, and an endless file, in place of small ones.
    server.SetReply([](const Request& request, Reply& reply) {
        if (request.path.find("versions") != std::string::npos) {
            reply.body.assign(30 << 20, 'x');
        }
    });
    CHECK(Open(Options(server.Address(), "endless")).error.find("too large") != std::string::npos);
    server.SetReply([](const Request& request, Reply& reply) {
        if (request.path.find("/config/") != std::string::npos) {
            reply.body.assign(40 << 20, 'x');
            reply.hasLength = request.number % 2;
        }
    });
    CHECK(!Open(Options(server.Address(), "endless")));
}

} // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);

    if (argc > 1 && std::string(argv[1]) == "--server") {
        return RunRealServer(argc, argv);
    }

    if (argc > 1 && std::string(argv[1]) == "--serve") {
        return RunServedFolder(argc, argv);
    }

    const std::pair<const char*, void (*)()> checks[] = {
        { "address", CheckAddress },
        { "whole", CheckWhole },
        { "states", CheckStates },
        { "wrong answers", CheckWrongAnswers },
        { "silence", CheckSilence },
        { "held up", CheckHeldUp },
        { "resume", CheckResume },
        { "damaged store", CheckDamagedStore },
        { "damaged lists", CheckDamagedLists },
        { "little room", CheckLittleRoom },
        { "full disk", CheckFullDisk },
        { "queue", CheckQueue },
        { "stop", CheckStop },
        { "groups", CheckGroups },
        { "two servers", CheckTwoServers },
        { "two clients", CheckTwoClients },
        { "builds", CheckBuilds },
        { "hostile", CheckHostile },
    };
    fs::remove_all(FOLDER);

    for (const auto& [name, check] : checks) {
        if (argc > 1 && std::string(name).find(argv[1]) == std::string::npos) {
            continue;
        }

        const int before = s_failed;
        const Clock::time_point start = Clock::now();
        check();
        printf("%s: %s, %.1f s\n", name, s_failed == before ? "passed" : "FAILED", Seconds(start));
    }

    fs::remove_all(FOLDER);
    printf(s_failed ? "%d checks FAILED\n" : "all checks passed\n", s_failed.load());
    return s_failed ? 1 : 0;
}
