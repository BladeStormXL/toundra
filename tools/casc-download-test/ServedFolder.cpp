// Gives a storage of this computer to a client, as a web server would, until it is stopped:
//   CascDownloadTest --serve <folder with v2 and tpr> [--port 8080] [--speed <KB/s of each connection>] [--damage <n>] [--hold <file>]
// --damage: one byte of every n-th answer of more than 1 KB is another one. The file "cdns" of the storage has to name http://127.0.0.1:<port>.
// --hold: a text file, that may come, change and go meanwhile, with the name of a game file in each line. What asks for one of them gets no
// answer until its name has gone, or for so long that the client is about to take the server for silent.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <vector>
#include "engine/casc/Source.h"
#include "engine/casc/Storage.h"
#include "engine/casc/Utf8Path.h"
#include "engine/casc/download/FileGroup.h"
#include "tools/casc-download-test/TestServer.h"

namespace {

/** The files that are held back, by the places of their bytes in the storage. */
class HeldFiles {
    public:
    HeldFiles(const std::filesystem::path& folder, std::filesystem::path list) : m_storage(std::make_unique<Casc::FolderSource>(Casc::TextOf(folder), "")), m_list(std::move(list)) {
        if (std::string error; !this->m_storage.Open("", error)) {
            printf("nothing is held: %s\n", error.c_str());
        }
    }

    /// Returns when nothing the request asks for is held any more.
    void Wait(const Request& request) {
        for (int i = 0; i < 240 && this->Has(request); i++) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }

    private:
    Casc::Storage m_storage;
    std::filesystem::path m_list;
    std::mutex m_lock;
    std::string m_names;
    std::vector<Casc::WantedPiece> m_pieces;

    bool Has(const Request& request) {
        std::ifstream file(this->m_list, std::ios::binary);
        std::string names{ std::istreambuf_iterator<char>(file), {} };
        const std::scoped_lock lock(this->m_lock);

        if (names != this->m_names) {
            Casc::FileList list(this->m_storage, UINT32_MAX);
            std::istringstream lines(names);

            for (std::string name; std::getline(lines, name);) {
                printf("%s %s\n", list.AddName(name) ? "held:" : "not known:", name.c_str());
            }

            this->m_pieces = list.Get();
            this->m_names = std::move(names);
        }

        return std::ranges::any_of(this->m_pieces, [&](const Casc::WantedPiece& piece) {
            return request.path.ends_with(piece.archive.Text()) && (!request.range || (request.range->first < static_cast<uint64_t>(piece.offset) + piece.size && request.range->second > piece.offset));
        });
    }
};

} // namespace

int RunServedFolder(int argc, char** argv) {
    std::map<std::string, std::string> values = { { "--port", "8080" }, { "--speed", "0" }, { "--damage", "0" }, { "--hold", "" } };

    for (int i = 1; i + 1 < argc; i += 2) {
        values[argv[i]] = argv[i + 1];
    }

    const std::filesystem::path folder = values["--serve"];
    const uint64_t speed = std::stoull(values["--speed"]);
    const uint32_t damage = static_cast<uint32_t>(std::stoul(values["--damage"]));
    std::atomic<uint32_t> answers = 0;
    const std::unique_ptr<HeldFiles> held = values["--hold"].empty() ? nullptr : std::make_unique<HeldFiles>(folder, values["--hold"]);
    TestServer server({}, static_cast<uint16_t>(std::stoul(values["--port"])));
    server.SetReply([&](const Request& request, Reply& reply) {
        const std::filesystem::path path = folder / request.path.substr(1);
        std::error_code failed;
        const uint64_t size = std::filesystem::file_size(path, failed);
        reply = {};

        if (held) {
            held->Wait(request);
        }

        if (failed || request.path.find("..") != std::string::npos) {
            reply.status = 404;
            return;
        }

        const uint64_t from = request.range ? std::min(request.range->first, size) : 0;
        const uint64_t end = request.range ? std::min(request.range->second, size) : size;
        reply.body.resize(static_cast<size_t>(end - from));
        std::ifstream file(path, std::ios::binary);
        file.seekg(static_cast<std::streamoff>(from));
        std::string bytes(reply.body.size(), '\0');
        file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        std::ranges::copy(bytes, reply.body.begin());

        if (request.range) {
            reply.status = 206;
            reply.range = "bytes " + std::to_string(from) + "-" + std::to_string(end - 1) + "/" + std::to_string(size);
        }

        if (damage && reply.body.size() > 1024 && ++answers % damage == 0) {
            reply.body[reply.body.size() / 2] ^= 1;
        }

        if (speed) {
            reply.part = 64 << 10;
            reply.partWait = std::chrono::milliseconds(64 * 1000 / speed);
        }
    });
    printf("%s at %s\n", folder.string().c_str(), server.Address().c_str());

    while (true) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        // Not to keep them all.
        server.TakeRequests();
    }
}
