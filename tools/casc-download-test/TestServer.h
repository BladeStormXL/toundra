#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include "engine/casc/Bytes.h"
#include "tools/casc-test/BuiltStorage.h"

/** What a client asked for. */
struct Request {
    std::string path;
    std::string head; ///< all its lines
    std::optional<std::pair<uint64_t, uint64_t>> range; ///< from, end
    uint32_t number; ///< of all requests, from 0
    uint32_t atOnce; ///< those the server is in, this one included
};

/** What the server does with it. A test changes the right answer into another one. */
struct Reply {
    int status = 200;
    std::string head; ///< more lines, each with its end
    std::vector<uint8_t> body;
    std::optional<uint64_t> length; ///< told in place of the size of the body
    bool hasLength = true;
    std::optional<std::string> range; ///< Content-Range
    size_t cutAt = SIZE_MAX; ///< the connection ends after so many bytes of the body
    std::chrono::milliseconds wait{}; ///< before the first byte
    size_t part = SIZE_MAX; ///< sent at once
    std::chrono::milliseconds partWait{}; ///< between two parts
};

using ReplyFunc = std::function<void(const Request& request, Reply& reply)>;

/** A web server on 127.0.0.1, with a thread for each connection. */
class TestServer {
    public:
    /// @param port  0: any that is free
    explicit TestServer(const BuiltStorage& storage, uint16_t port = 0);
    ~TestServer();
    TestServer(const TestServer&) = delete;
    TestServer& operator=(const TestServer&) = delete;

    std::string Address() const { return "http://127.0.0.1:" + std::to_string(this->m_port); }
    /// From here on it has the files of this one too, and gives it as the current build.
    void SetStorage(const BuiltStorage& storage);
    /// `hosts`: the columns Hosts and Servers of cdns, with '|' between them.
    void SetHosts(const std::string& hosts);
    void SetReply(ReplyFunc change);
    /// Closed: the connections are cut and no other one is taken. The port stays the same.
    void SetOpen(bool isOpen);

    std::vector<Request> TakeRequests();
    uint64_t GetBytesSent() const { return this->m_bytesSent; }
    uint32_t GetMostAtOnce() const { return this->m_mostAtOnce; }
    uint32_t GetConnections() const { return this->m_connections; }

    private:
    std::mutex m_lock;
    std::map<std::string, std::vector<uint8_t>> m_files;
    ReplyFunc m_change;
    std::vector<Request> m_requests;
    uint32_t m_count = 0;
    std::map<uint64_t, uintptr_t> m_open;
    std::vector<std::thread> m_threads;
    std::atomic<bool> m_isClosing = false;
    std::atomic<uint64_t> m_bytesSent = 0;
    std::atomic<uint32_t> m_atOnce = 0;
    std::atomic<uint32_t> m_mostAtOnce = 0;
    std::atomic<uint32_t> m_connections = 0;
    uint16_t m_port = 0;
    uintptr_t m_listener;
    std::thread m_accepting;

    void Listen();
    void Accept(uintptr_t listener);
    void Serve(uintptr_t socket);
    bool Answer(uintptr_t socket, const std::string& head);
    void SetText(const std::string& name, const std::string& text);
    /// False when the server closes.
    bool Sleep(std::chrono::milliseconds time) const;
};
