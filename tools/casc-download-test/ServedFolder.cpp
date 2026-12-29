// Gives a storage of this computer to a client, as a web server would, until it is stopped:
//   CascDownloadTest --serve <folder with v2 and tpr> [--port 8080] [--speed <KB/s of each connection>] [--damage <n>]
// --damage: one byte of every n-th answer of more than 1 KB is another one. The file "cdns" of the storage has to name http://127.0.0.1:<port>.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <system_error>
#include <thread>
#include "tools/casc-download-test/TestServer.h"

int RunServedFolder(int argc, char** argv) {
    std::map<std::string, std::string> values = { { "--port", "8080" }, { "--speed", "0" }, { "--damage", "0" } };

    for (int i = 1; i + 1 < argc; i += 2) {
        values[argv[i]] = argv[i + 1];
    }

    const std::filesystem::path folder = values["--serve"];
    const uint64_t speed = std::stoull(values["--speed"]);
    const uint32_t damage = static_cast<uint32_t>(std::stoul(values["--damage"]));
    std::atomic<uint32_t> answers = 0;
    TestServer server({}, static_cast<uint16_t>(std::stoul(values["--port"])));
    server.SetReply([&](const Request& request, Reply& reply) {
        const std::filesystem::path path = folder / request.path.substr(1);
        std::error_code failed;
        const uint64_t size = std::filesystem::file_size(path, failed);
        reply = {};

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
