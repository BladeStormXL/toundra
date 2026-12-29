#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "engine/casc/Bytes.h"
#include "engine/casc/download/ServerAddress.h"

namespace Casc {

using Clock = std::chrono::steady_clock;

/** What became of an exchange with a server. */
struct HttpEvent {
    enum class What : uint8_t {
        Sent, ///< the question left: Receive is next
        Answered, ///< the head of the answer is there: GetAnswer and Read are next
        Ready, ///< `count` bytes wait in the system: Take is next
        Received, ///< `count` bytes are in GetBytes; 0 at the end of the answer
        Failed, ///< `count` is the error of the system; nothing follows
    };

    uint64_t exchange;
    What what;
    uint32_t count;
};

/** Where the threads of the system leave what happened, for the one thread that acts on it. */
class Mailbox {
    public:
    void Post(const HttpEvent& event);
    /// The waiting thread goes on, with or without an event.
    void Wake();
    /// Puts what came in `events`, and returns at once when there is something, else at `until` at the latest.
    void Take(Clock::time_point until, std::vector<HttpEvent>& events);

    private:
    std::mutex m_lock;
    std::condition_variable m_came;
    std::vector<HttpEvent> m_events;
    bool m_isAwake = false;
};

struct HttpRange {
    uint64_t from;
    uint64_t end;

    bool operator==(const HttpRange&) const = default;
};

/** The head of an answer. What the server did not say, or said in another way than the standard does, is not there. */
struct HttpAnswer {
    uint32_t status = 0;
    std::optional<uint64_t> length;
    std::optional<HttpRange> range;
    /// Its connection takes many questions at once (HTTP/2).
    bool isShared = false;
};

/**
 * One question to a server and its answer. One thread uses it: each step ends with an event in the mailbox, and the next one is asked for
 * after it. Its end closes the connection when the answer is not whole, at once, whatever step it is at.
 */
class HttpExchange {
    public:
    /// What the threads of the system see of it.
    struct Shared;

    HttpExchange(void* request, uint64_t number, std::shared_ptr<Shared> shared);
    ~HttpExchange();
    HttpExchange(const HttpExchange&) = delete;
    HttpExchange& operator=(const HttpExchange&) = delete;

    uint64_t GetNumber() const { return this->m_number; }
    // False when the system refuses the step: no event follows.
    bool Receive();
    /// @param most  what Take takes at most
    bool Read(uint32_t most);
    /// @param ready  what the event told. A read of more would sleep until all of it came: on a slow line that looks like silence.
    bool Take(uint32_t ready);

    HttpAnswer GetAnswer() const;
    /// What the last read gave; until the next one.
    Bytes GetBytes(uint32_t count) const;

    private:
    void* m_request;
    uint64_t m_number;
    uint32_t m_most = 0;
    std::shared_ptr<Shared> m_shared;
};

/**
 * Asks web servers, through WinHTTP. It follows no server to another address, keeps no cookie and gives no name of a user. Connections are
 * kept for the next questions. HTTP/2 is offered to those that are asked with https, and HTTP/1.1 taken from who does not know it. Any
 * thread starts an exchange.
 */
class HttpSession {
    public:
    /// @param isLocal  only this computer is asked: no proxy
    explicit HttpSession(bool isLocal);
    /// Returns when the system has let go of every exchange, all of them ended before; after five seconds at the latest.
    ~HttpSession();
    HttpSession(const HttpSession&) = delete;
    HttpSession& operator=(const HttpSession&) = delete;

    /**
     * @param path   with its first slash
     * @param range  the bytes of the file that are wanted; without it, all
     * @return null when the system refuses
     */
    std::unique_ptr<HttpExchange> Start(const ServerAddress& server, const std::string& path, const std::optional<HttpRange>& range, const std::shared_ptr<Mailbox>& mailbox);

    /// A failure in words, for people.
    static std::string Describe(uint32_t error);

    private:
    void* m_session;
    uint64_t m_number;
    /// Of what follows.
    std::mutex m_lock;
    std::map<std::string, void*> m_servers;
};

} // namespace Casc
