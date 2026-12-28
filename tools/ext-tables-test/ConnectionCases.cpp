// The end of a login and of the connection to a realm in the middle of them, and the next one right after. The server is a
// socket of this test, on this computer alone: it takes the connection, and reads what the client says first.
#include <winsock2.h>
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include "engine/base/CDataStore.h"
#include "game/network/client-services/ClientServices.h"
#include "game/network/connection/NetClient.h"
#include "game/network/login/GruntLogin.h"
#include "game/network/login/LoginResponse.h"
#include "tools/ext-tables-test/Checks.h"

static constexpr uint32_t PATIENCE = 5000;

/// A server that listens on a free port of this computer.
struct Listener {
    SOCKET m_socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    uint16_t m_port = 0;

    Listener() {
        SOCKADDR_IN address = {};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        SOCKADDR raw;
        memcpy(&raw, &address, sizeof(raw));
        CHECK(this->m_socket != INVALID_SOCKET && !bind(this->m_socket, &raw, sizeof(raw)) && !listen(this->m_socket, SOMAXCONN));
        int size = sizeof(raw);
        CHECK(!getsockname(this->m_socket, &raw, &size));
        memcpy(&address, &raw, sizeof(raw));
        this->m_port = ntohs(address.sin_port);
    }

    ~Listener() {
        closesocket(this->m_socket);
    }
};

static bool CanRead(SOCKET from, uint32_t ms) {
    fd_set set;
    FD_ZERO(&set);
    FD_SET(from, &set);
    const timeval time = { static_cast<long>(ms / 1000), static_cast<long>(ms % 1000 * 1000) };
    return select(0, &set, nullptr, nullptr, &time) == 1;
}

/// The next client that connects, or none in time.
static SOCKET Accept(const Listener& listener) {
    return CanRead(listener.m_socket, PATIENCE) ? accept(listener.m_socket, nullptr, nullptr) : INVALID_SOCKET;
}

/// The first byte the client says: the number of its command, -1 when it closed the connection, -2 when nothing came.
static int FirstByte(SOCKET from) {
    if (from == INVALID_SOCKET || !CanRead(from, PATIENCE)) {
        return -2;
    }

    char bytes[1024];
    return recv(from, bytes, sizeof(bytes), 0) > 0 ? static_cast<uint8_t>(bytes[0]) : -1;
}

/// The other end is closed, whatever it had said before.
static bool IsClosed(SOCKET from) {
    int byte;

    while ((byte = FirstByte(from)) >= 0) {
    }

    return byte == -1;
}

/// What the client is told of its login, from the thread of the network; it says who it is once it is connected, as the
/// login screens do.
struct Told : LoginResponse {
    std::atomic<uint32_t> m_count = 0;
    std::atomic<uint32_t> m_ends = 0;
    std::atomic<bool> m_isTellingEnd = false;
    /// How long it takes to hear of an end, in milliseconds.
    uint32_t m_slowness = 0;
    GruntLogin* m_login = nullptr;

    const char* GetLoginServer() override {
        return "";
    }

    LOGIN_SERVER_TYPE GetLoginServerType() override {
        return LOGIN_SERVER_TYPE_GRUNT;
    }

    void JoinRealmResult(uint32_t, int32_t, int32_t, int32_t, int32_t) override {
    }

    void LoginServerStatus(LOGIN_STATE state, LOGIN_RESULT, const char*, const char*, const char*, uint16_t) override {
        this->m_count++;

        if (state == LOGIN_STATE_RESPONSE_CONNECTED) {
            this->m_login->GetLogonMethod();
        } else if (state == LOGIN_STATE_DISCONNECTED || state == LOGIN_STATE_FAILED) {
            this->m_isTellingEnd = true;
            this->m_ends++;
            Sleep(this->m_slowness);
            this->m_isTellingEnd = false;
        }
    }

    void RealmEnumCallback(uint32_t) override {
    }
};

static constexpr int LOGON_CHALLENGE = 0;

static void LoginAgain() {
    Case("a login that is given up, and the next one in the next line");
    Listener listener;
    const std::string server = "127.0.0.1:" + std::to_string(listener.m_port);
    Told told;
    GruntLogin login;
    told.m_login = &login;
    login.Init(&told);
    CHECK(!login.IsInUse());

    const auto logon = [&login, &server] {
        login.SetLogonCreds("ACCOUNT", "secret");
        login.Logon(server.c_str(), "");
    };

    logon();
    CHECK(login.IsInUse());
    const SOCKET first = Accept(listener);
    CHECK(FirstByte(first) == LOGON_CHALLENGE);

    // Connected and in the middle of its proof.
    login.Abandon();
    CHECK(!login.IsInUse() && !login.IsLoggedOn() && !login.m_password);
    const uint32_t count = told.m_count;
    CHECK(IsClosed(first));
    CHECK(told.m_count == count);

    logon();
    const SOCKET second = Accept(listener);
    CHECK(FirstByte(second) == LOGON_CHALLENGE);
    login.Abandon();
    logon();
    const SOCKET third = Accept(listener);
    CHECK(FirstByte(third) == LOGON_CHALLENGE && IsClosed(second));
    login.Abandon();
    CHECK(IsClosed(third));

    // While it connects, at any moment of the other thread: the password is wiped, and nothing is told after.
    for (uint32_t i = 0; i < 40; i++) {
        logon();
        Sleep(i % 4);
        login.Abandon();
        const uint32_t before = told.m_count;
        CHECK(!login.IsInUse() && !login.m_password);
        Sleep(i % 3);
        CHECK(told.m_count == before);
    }

    logon();
    SOCKET last = INVALID_SOCKET;
    uint32_t taken = 0;

    // Those given up may still wait at the door.
    do {
        if (last != INVALID_SOCKET) {
            closesocket(last);
        }

        last = Accept(listener);
        taken++;
    } while (last != INVALID_SOCKET && (FirstByte(last) != LOGON_CHALLENGE || CanRead(last, 100)) && taken < 60);

    CHECK(last != INVALID_SOCKET && login.IsLoggedOn());
    printf("    the last one is the connection %u after those given up\n", taken);
    login.Abandon();
    CHECK(IsClosed(last));

    for (const SOCKET socket : { first, second, third, last }) {
        closesocket(socket);
    }
}

/// The login ends by itself while it is given up, and the next one is another one: nothing of the old end reaches it.
static void LoginEndsByItself() {
    Case("a login that the server ends or refuses while it is given up, and the next one");
    Listener listener;
    const std::string server = "127.0.0.1:" + std::to_string(listener.m_port);
    std::string nobody;

    {
        const Listener gone;
        nobody = "127.0.0.1:" + std::to_string(gone.m_port);
    }

    Told told;
    GruntLogin login;
    told.m_login = &login;
    login.Init(&told);
    told.m_slowness = 20;
    static constexpr uint32_t ROUNDS = 24;
    static constexpr uint32_t REFUSED = 3;
    uint32_t inside = 0;
    uint32_t failed = 0;

    for (uint32_t i = 0; i < ROUNDS; i++) {
        const uint32_t before = told.m_ends;
        const bool isRefused = i < REFUSED;
        login.SetLogonCreds("ACCOUNT", "secret");
        login.Logon(isRefused ? nobody.c_str() : server.c_str(), "");

        if (!isRefused) {
            const SOCKET closes = Accept(listener);
            CHECK(FirstByte(closes) == LOGON_CHALLENGE);
            closesocket(closes);
        }

        // In the middle of being told, and one time in three at any moment around it.
        if (i % 3 == 2 && !isRefused) {
            Sleep(i % 4);
        } else {
            for (uint32_t waited = 0; waited < PATIENCE && told.m_ends == before; waited++) {
                Sleep(1);
            }

            inside += told.m_isTellingEnd;
        }

        login.Abandon();
        const uint32_t ends = told.m_ends;
        bool isGood = !told.m_isTellingEnd && !login.IsInUse();
        login.SetLogonCreds("ACCOUNT", "secret");
        login.Logon(server.c_str(), "");
        const SOCKET next = Accept(listener);
        isGood = FirstByte(next) == LOGON_CHALLENGE && isGood;
        Sleep(told.m_slowness * 2 + 10);
        isGood = isGood && login.IsLoggedOn() && login.m_logonStatus == GruntLogin::LOGON_STATUS_PENDING && told.m_ends == ends && !CanRead(next, 0);
        failed += !isGood;
        login.Abandon();
        CHECK(IsClosed(next) && told.m_ends == ends);
        closesocket(next);
    }

    printf("    %u of %u given up while the end was told, %u gone wrong\n", inside, ROUNDS, failed);
    CHECK(inside > REFUSED && !failed);
}

/// The client handles what came until it is joined to the server, or for this long.
static bool Joined(uint32_t ms) {
    for (uint32_t waited = 0; waited < ms; waited += 5) {
        g_clientConnection->PollEventQueue();

        if (g_clientConnection->GetNetState() == NS_CONNECTED) {
            return true;
        }

        Sleep(5);
    }

    return false;
}

static void RealmAgain() {
    Case("a connection to a realm that is given up, and the next one in the next line");
    Listener listener;

    // Joined, and before that.
    for (const bool waits : { true, false }) {
        g_clientConnection->ConnectInternal("127.0.0.1", listener.m_port);
        const SOCKET first = Accept(listener);
        CHECK(first != INVALID_SOCKET && (!waits || Joined(PATIENCE)));
        g_clientConnection->Abandon();
        CHECK(g_clientConnection->GetNetState() == NS_INITIALIZED);
        g_clientConnection->ConnectInternal("127.0.0.1", listener.m_port);
        const SOCKET second = Accept(listener);
        CHECK(second != INVALID_SOCKET && IsClosed(first) && Joined(PATIENCE));

        // The end of the first one does not end the second.
        for (uint32_t i = 0; i < 20; i++) {
            Sleep(5);
            g_clientConnection->PollEventQueue();
        }

        CHECK(g_clientConnection->GetNetState() == NS_CONNECTED && !CanRead(second, 0));
        g_clientConnection->Abandon();
        CHECK(IsClosed(second));
        closesocket(first);
        closesocket(second);
    }
}

void ConnectionCases() {
    LoginAgain();
    LoginEndsByItself();
    RealmAgain();
}
