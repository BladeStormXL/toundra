#include "engine/casc/download/Http.h"
#include "ClientVersion.h"
#include <algorithm>
#include <charconv>
#include <windows.h>
#include <winhttp.h>
#include "engine/casc/LargeVector.h"

namespace Casc {

namespace {

/// With the build, so that who runs a file server sees which one asks.
constexpr wchar_t AGENT[] = L"Toundra/" CLIENT_BUILD_STRING;
/// How long the end of a session waits for the system: it lets go of a closed exchange within milliseconds.
constexpr std::chrono::seconds LONGEST_CLOSE(5);
/// The steps of the system have an end of their own, above those of who asks.
constexpr int LONGEST_STEP_MS = 60000;

} // namespace

struct HttpExchange::Shared {
    std::shared_ptr<Mailbox> mailbox;
    /// Written by the system between a Read and its event.
    LargeVector<uint8_t> bytes;
    /// The session it is of.
    uint64_t session = 0;
};

namespace {

/**
 * The exchanges the system may still speak of, by number. The system is given the number, not an address: it may call for an exchange
 * whose owner is gone, and writes in its bytes until it says that it closed it.
 */
class OpenExchanges {
    public:
    uint64_t Add(const std::shared_ptr<HttpExchange::Shared>& one) {
        const std::scoped_lock lock(this->m_lock);
        this->m_open.emplace(++this->m_last, one);
        return this->m_last;
    }

    std::shared_ptr<HttpExchange::Shared> Find(uint64_t number) {
        const std::scoped_lock lock(this->m_lock);
        const auto found = this->m_open.find(number);
        return found == this->m_open.end() ? nullptr : found->second;
    }

    void Remove(uint64_t number) {
        const std::scoped_lock lock(this->m_lock);
        this->m_open.erase(number);
        this->m_removed.notify_all();
    }

    uint64_t AddSession() {
        const std::scoped_lock lock(this->m_lock);
        return ++this->m_last;
    }

    /// Until none of a session is open.
    void WaitUntilGone(uint64_t session) {
        std::unique_lock lock(this->m_lock);
        this->m_removed.wait_for(lock, LONGEST_CLOSE, [&] { return std::ranges::none_of(this->m_open, [&](const auto& one) { return one.second->session == session; }); });
    }

    private:
    std::mutex m_lock;
    std::condition_variable m_removed;
    std::map<uint64_t, std::shared_ptr<HttpExchange::Shared>> m_open;
    uint64_t m_last = 0;
};

/// Of the process, and never taken down: the threads of the system may call until its end.
OpenExchanges& Open() {
    static OpenExchanges* const s_open = new OpenExchanges;
    return *s_open;
}

void CALLBACK OnStep(HINTERNET, DWORD_PTR number, DWORD step, void* information, DWORD size) {
    if (step == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) {
        Open().Remove(number);
        return;
    }

    const std::shared_ptr<HttpExchange::Shared> shared = Open().Find(number);

    if (!shared) {
        return;
    }

    using What = HttpEvent::What;

    switch (step) {
        case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
            shared->mailbox->Post({ number, What::Sent, 0 });
            break;
        case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
            shared->mailbox->Post({ number, What::Answered, 0 });
            break;
        case WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE: {
            // Nothing more is the end.
            const DWORD ready = *static_cast<const DWORD*>(information);
            shared->mailbox->Post({ number, ready ? What::Ready : What::Received, ready });
            break;
        }
        case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
            shared->mailbox->Post({ number, What::Received, size });
            break;
        case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
            shared->mailbox->Post({ number, What::Failed, static_cast<const WINHTTP_ASYNC_RESULT*>(information)->dwError });
            break;
        default:
            break;
    }
}

/// The text of a header in ASCII, empty when it is not there or is longer than any number.
std::string HeaderText(HINTERNET request, DWORD header) {
    wchar_t wide[128];
    DWORD size = sizeof(wide);

    if (!WinHttpQueryHeaders(request, header, WINHTTP_HEADER_NAME_BY_INDEX, wide, &size, WINHTTP_NO_HEADER_INDEX)) {
        return {};
    }

    std::string text;

    for (size_t i = 0; i < size / sizeof(wchar_t); i++) {
        text += wide[i] > 0 && wide[i] < 128 ? static_cast<char>(wide[i]) : '?';
    }

    return text;
}

/// Takes a number off the front of the text, and `after` with it.
bool TakeNumber(std::string_view& text, std::string_view after, uint64_t& number) {
    const auto [end, failed] = std::from_chars(text.data(), text.data() + text.size(), number);

    if (failed != std::errc()) {
        return false;
    }

    text.remove_prefix(static_cast<size_t>(end - text.data()));

    if (!text.starts_with(after)) {
        return false;
    }

    text.remove_prefix(after.size());
    return true;
}

bool SetNumber(HINTERNET handle, DWORD option, DWORD value) {
    return WinHttpSetOption(handle, option, &value, sizeof(value));
}

} // namespace

// ---- Mailbox

void Mailbox::Post(const HttpEvent& event) {
    {
        const std::scoped_lock lock(this->m_lock);
        this->m_events.push_back(event);
    }

    this->m_came.notify_one();
}

void Mailbox::Wake() {
    {
        const std::scoped_lock lock(this->m_lock);
        this->m_isAwake = true;
    }

    this->m_came.notify_one();
}

void Mailbox::Take(Clock::time_point until, std::vector<HttpEvent>& events) {
    events.clear();
    std::unique_lock lock(this->m_lock);
    const auto came = [&] { return this->m_isAwake || !this->m_events.empty(); };

    if (until == Clock::time_point::max()) {
        this->m_came.wait(lock, came);
    } else {
        this->m_came.wait_until(lock, until, came);
    }

    this->m_isAwake = false;
    events.swap(this->m_events);
}

// ---- HttpExchange

HttpExchange::HttpExchange(void* request, uint64_t number, std::shared_ptr<Shared> shared) : m_request(request), m_number(number), m_shared(std::move(shared)) {
}

HttpExchange::~HttpExchange() {
    WinHttpCloseHandle(this->m_request);
}

bool HttpExchange::Receive() {
    return WinHttpReceiveResponse(this->m_request, nullptr);
}

bool HttpExchange::Read(uint32_t most) {
    this->m_most = most;
    return WinHttpQueryDataAvailable(this->m_request, nullptr);
}

bool HttpExchange::Take(uint32_t ready) {
    const uint32_t count = std::min(ready, this->m_most);

    if (this->m_shared->bytes.size() < count) {
        try {
            this->m_shared->bytes.resize(count);
        } catch (const std::bad_alloc&) {
            return false;
        }
    }

    return WinHttpReadData(this->m_request, this->m_shared->bytes.data(), count, nullptr);
}

HttpAnswer HttpExchange::GetAnswer() const {
    HttpAnswer answer;
    DWORD status = 0;
    DWORD size = sizeof(status);

    if (WinHttpQueryHeaders(this->m_request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)) {
        answer.status = status;
    }

    DWORD version = 0;
    size = sizeof(version);
    // A system that does not know the option speaks HTTP/1.1.
    answer.isShared = WinHttpQueryOption(this->m_request, WINHTTP_OPTION_HTTP_PROTOCOL_USED, &version, &size) && (version & WINHTTP_PROTOCOL_FLAG_HTTP2);

    const std::string length = HeaderText(this->m_request, WINHTTP_QUERY_CONTENT_LENGTH);
    std::string_view rest = length;

    if (uint64_t bytes = 0; TakeNumber(rest, "", bytes) && rest.empty()) {
        answer.length = bytes;
    }

    const std::string range = HeaderText(this->m_request, WINHTTP_QUERY_CONTENT_RANGE);
    constexpr std::string_view UNIT = "bytes ";
    rest = range;

    if (rest.starts_with(UNIT)) {
        rest.remove_prefix(UNIT.size());
        uint64_t first = 0;
        uint64_t last = 0;

        if (TakeNumber(rest, "-", first) && TakeNumber(rest, "/", last) && first <= last && last < UINT64_MAX) {
            answer.range = HttpRange{ first, last + 1 };
        }
    }

    return answer;
}

Bytes HttpExchange::GetBytes(uint32_t count) const {
    return Bytes(this->m_shared->bytes).first(std::min<size_t>(count, this->m_shared->bytes.size()));
}

// ---- HttpSession

HttpSession::HttpSession(bool isLocal) : m_number(Open().AddSession()) {
    this->m_session = WinHttpOpen(AGENT, isLocal ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);

    if (!this->m_session) {
        return;
    }

    // An older system does not know TLS 1.3 and refuses the two together.
    if (!SetNumber(this->m_session, WINHTTP_OPTION_SECURE_PROTOCOLS, WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3)) {
        SetNumber(this->m_session, WINHTTP_OPTION_SECURE_PROTOCOLS, WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2);
    }

    // Refused by a system that does not know it, which goes on with HTTP/1.1.
    SetNumber(this->m_session, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, WINHTTP_PROTOCOL_FLAG_HTTP2);
    WinHttpSetTimeouts(this->m_session, LONGEST_STEP_MS, LONGEST_STEP_MS, LONGEST_STEP_MS, LONGEST_STEP_MS);

    if (WinHttpSetStatusCallback(this->m_session, OnStep, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0) == WINHTTP_INVALID_STATUS_CALLBACK) {
        WinHttpCloseHandle(this->m_session);
        this->m_session = nullptr;
    }
}

HttpSession::~HttpSession() {
    if (!this->m_session) {
        return;
    }

    Open().WaitUntilGone(this->m_number);

    for (const auto& [name, server] : this->m_servers) {
        WinHttpCloseHandle(server);
    }

    WinHttpCloseHandle(this->m_session);
}

std::unique_ptr<HttpExchange> HttpSession::Start(const ServerAddress& server, const std::string& path, const std::optional<HttpRange>& range, const std::shared_ptr<Mailbox>& mailbox) {
    if (!this->m_session) {
        return nullptr;
    }

    HINTERNET connect = nullptr;
    {
        const std::scoped_lock lock(this->m_lock);
        void*& known = this->m_servers[server.Text()];

        if (!known) {
            known = WinHttpConnect(this->m_session, std::wstring(server.host.begin(), server.host.end()).c_str(), server.port, 0);
        }

        connect = known;
    }

    const HINTERNET request = connect ? WinHttpOpenRequest(connect, L"GET", std::wstring(path.begin(), path.end()).c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, server.isPlain ? 0 : WINHTTP_FLAG_SECURE) : nullptr;

    if (!request) {
        return nullptr;
    }

    auto shared = std::make_shared<HttpExchange::Shared>();
    shared->mailbox = mailbox;
    shared->session = this->m_number;
    const uint64_t number = Open().Add(shared);
    DWORD_PTR context = number;

    if (!WinHttpSetOption(request, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context))) {
        Open().Remove(number);
        WinHttpCloseHandle(request);
        return nullptr;
    }

    auto exchange = std::make_unique<HttpExchange>(request, number, std::move(shared));
    std::wstring headers;

    if (range) {
        headers = L"Range: bytes=" + std::to_wstring(range->from) + L"-" + std::to_wstring(range->end - 1) + L"\r\n";
    }

    const bool isStarted = SetNumber(request, WINHTTP_OPTION_DISABLE_FEATURE, WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_AUTHENTICATION) &&
        WinHttpSendRequest(request, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(), static_cast<DWORD>(headers.size()), WINHTTP_NO_REQUEST_DATA, 0, 0, number);
    return isStarted ? std::move(exchange) : nullptr;
}

std::string HttpSession::Describe(uint32_t error) {
    switch (error) {
        case ERROR_WINHTTP_NAME_NOT_RESOLVED:
            return "the name of the server is not known, or there is no network";
        case ERROR_WINHTTP_CANNOT_CONNECT:
            return "the server does not take the connection";
        case ERROR_WINHTTP_TIMEOUT:
            return "the server does not answer";
        case ERROR_WINHTTP_CONNECTION_ERROR:
            return "the connection was cut";
        case ERROR_WINHTTP_SECURE_FAILURE:
            return "the certificate of the server is not valid";
        default:
            return "the connection failed (error " + std::to_string(error) + ")";
    }
}

} // namespace Casc
