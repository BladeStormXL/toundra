// The socket headers go before the one of the system.
#include <winsock2.h>
#include <ws2tcpip.h>
#include "tools/casc-download-test/TestServer.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

using namespace std::chrono_literals;

TestServer::TestServer(const BuiltStorage& storage, uint16_t port) : m_port(port) {
    WSADATA data;
    WSAStartup(MAKEWORD(2, 2), &data);
    this->Listen();
    this->SetHosts("|" + this->Address() + "/?maxhosts=4");
    this->SetStorage(storage);
}

TestServer::~TestServer() {
    this->SetOpen(false);
    WSACleanup();
}

void TestServer::Listen() {
    const SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in name = {};
    name.sin_family = AF_INET;
    name.sin_port = htons(this->m_port);
    name.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sockaddr any = {};
    static_assert(sizeof(any) == sizeof(name));
    memcpy(&any, &name, sizeof(name));
    int size = sizeof(any);

    if (bind(listener, &any, sizeof(any)) || listen(listener, SOMAXCONN) || getsockname(listener, &any, &size)) {
        printf("the test server cannot listen: %d\n", WSAGetLastError());
        std::exit(2);
    }

    memcpy(&name, &any, sizeof(name));
    this->m_port = ntohs(name.sin_port);
    this->m_listener = listener;
    this->m_isClosing = false;
    this->m_accepting = std::thread([this, listener] { this->Accept(listener); });
}

void TestServer::SetOpen(bool isOpen) {
    if (isOpen) {
        if (!this->m_accepting.joinable()) {
            this->Listen();
        }

        return;
    }

    if (!this->m_accepting.joinable()) {
        return;
    }

    this->m_isClosing = true;
    closesocket(this->m_listener);
    this->m_accepting.join();
    std::vector<std::thread> threads;
    {
        const std::scoped_lock lock(this->m_lock);

        for (const auto& [number, one] : this->m_open) {
            shutdown(one, SD_BOTH);
        }

        threads.swap(this->m_threads);
    }

    for (std::thread& thread : threads) {
        thread.join();
    }
}

void TestServer::SetText(const std::string& name, const std::string& text) {
    this->m_files["/v2/products/test/" + name] = std::vector<uint8_t>(text.begin(), text.end());
}

void TestServer::SetHosts(const std::string& hosts) {
    const std::scoped_lock lock(this->m_lock);
    this->SetText("cdns", "Name!STRING:0|Path!STRING:0|Hosts!STRING:0|Servers!STRING:0\nus|tpr/test|" + hosts + "\n");
}

void TestServer::SetStorage(const BuiltStorage& storage) {
    const std::scoped_lock lock(this->m_lock);
    this->SetText("versions", "Region!STRING:0|BuildConfig!HEX:16|CDNConfig!HEX:16|BuildId!DEC:4\nus|" + storage.build.Text() + "|" + storage.cdn.Text() + "|1\n");

    for (const auto& [place, bytes] : storage.files) {
        const std::string name = place.second.Text();
        this->m_files[std::string("/tpr/test/") + (place.first == Casc::SourceKind::Config ? "config/" : "data/") + name.substr(0, 2) + "/" + name.substr(2, 2) + "/" + name + (place.first == Casc::SourceKind::Index ? ".index" : "")] = bytes;
    }
}

void TestServer::SetReply(ReplyFunc change) {
    const std::scoped_lock lock(this->m_lock);
    this->m_change = std::move(change);
}

std::vector<Request> TestServer::TakeRequests() {
    const std::scoped_lock lock(this->m_lock);
    return std::exchange(this->m_requests, {});
}

bool TestServer::Sleep(std::chrono::milliseconds time) const {
    for (const auto end = std::chrono::steady_clock::now() + time; std::chrono::steady_clock::now() < end;) {
        if (this->m_isClosing) {
            return false;
        }

        std::this_thread::sleep_for(std::min(time, 5ms));
    }

    return !this->m_isClosing;
}

void TestServer::Accept(uintptr_t listener) {
    while (true) {
        const SOCKET one = accept(listener, nullptr, nullptr);

        if (one == INVALID_SOCKET) {
            return;
        }

        this->m_connections++;
        const std::scoped_lock lock(this->m_lock);
        this->m_open.emplace(one, one);
        this->m_threads.emplace_back([this, one] { this->Serve(one); });
    }
}

void TestServer::Serve(uintptr_t socket) {
    std::string text;

    while (!this->m_isClosing) {
        const size_t end = text.find("\r\n\r\n");

        if (end == std::string::npos) {
            char bytes[4096];
            const int count = recv(socket, bytes, sizeof(bytes), 0);

            if (count <= 0) {
                break;
            }

            text.append(bytes, static_cast<size_t>(count));
            continue;
        }

        const std::string head = text.substr(0, end + 2);
        text.erase(0, end + 4);
        const uint32_t atOnce = ++this->m_atOnce;
        this->m_mostAtOnce = std::max(this->m_mostAtOnce.load(), atOnce);
        const bool goesOn = this->Answer(socket, head);
        this->m_atOnce--;

        if (!goesOn) {
            break;
        }
    }

    const std::scoped_lock lock(this->m_lock);
    this->m_open.erase(socket);
    closesocket(socket);
}

bool TestServer::Answer(uintptr_t socket, const std::string& head) {
    Request request;
    Reply reply;
    ReplyFunc change;
    request.head = head;
    request.path = head.substr(4, head.find(' ', 4) - 4);
    request.atOnce = this->m_atOnce;

    if (const size_t at = head.find("Range: bytes="); at != std::string::npos) {
        const char* text = head.c_str() + at + 13;
        char* next = nullptr;
        const uint64_t from = strtoull(text, &next, 10);
        request.range = { from, strtoull(next + 1, nullptr, 10) + 1 };
    }

    {
        const std::scoped_lock lock(this->m_lock);
        request.number = this->m_count++;
        this->m_requests.push_back(request);
        change = this->m_change;
        const auto file = this->m_files.find(request.path);

        if (file == this->m_files.end()) {
            reply.status = 404;
        } else if (!request.range) {
            reply.body = file->second;
        } else if (request.range->first >= file->second.size()) {
            reply.status = 416;
        } else {
            const uint64_t end = std::min<uint64_t>(request.range->second, file->second.size());
            reply.status = 206;
            reply.body.assign(file->second.begin() + static_cast<ptrdiff_t>(request.range->first), file->second.begin() + static_cast<ptrdiff_t>(end));
            reply.range = "bytes " + std::to_string(request.range->first) + "-" + std::to_string(end - 1) + "/" + std::to_string(file->second.size());
        }
    }

    if (change) {
        change(request, reply);
    }

    if (!this->Sleep(reply.wait)) {
        return false;
    }

    std::string answer = "HTTP/1.1 " + std::to_string(reply.status) + " Answer\r\n" + reply.head;

    if (reply.hasLength) {
        answer += "Content-Length: " + std::to_string(reply.length.value_or(reply.body.size())) + "\r\n";
    }

    if (reply.range) {
        answer += "Content-Range: " + *reply.range + "\r\n";
    }

    answer += "\r\n";
    const auto put = [&](const char* bytes, size_t size) {
        while (size) {
            const int count = send(socket, bytes, static_cast<int>(std::min<size_t>(size, 1 << 20)), 0);

            if (count <= 0) {
                return false;
            }

            bytes += count;
            size -= static_cast<size_t>(count);
        }

        return true;
    };

    if (!put(answer.data(), answer.size())) {
        return false;
    }

    const size_t size = std::min(reply.body.size(), reply.cutAt);
    const std::string body(reply.body.begin(), reply.body.begin() + static_cast<ptrdiff_t>(size));

    for (size_t at = 0; at < size;) {
        const size_t part = std::min(reply.part, size - at);

        if (!put(body.data() + at, part)) {
            return false;
        }

        this->m_bytesSent += part;
        at += part;

        if (at < size && !this->Sleep(reply.partWait)) {
            return false;
        }
    }

    return reply.hasLength && size == reply.length.value_or(size) && reply.cutAt == SIZE_MAX;
}
