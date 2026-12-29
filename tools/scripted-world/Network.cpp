#include "tools/scripted-world/ScriptedWorld.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wininet.h>
#include <shellapi.h>

// The ways out of the computer, closed.
//
// A scene must never reach a real server. The function of the client that opens a page in a browser comes here (the
// linker's --wrap, CMakeLists.txt): the address is written in the log and the answer is "no", as on a computer without
// a network. It is known and expected, and does not fail a scene.
//
// Below them, the functions of the system that open a connection, look a name up, send without a connection, listen,
// start a program or open a document are wrapped too, by their own name and by the name of their import. Nothing in
// the client should get that far: a call is refused, written in the log, and fails the scene. After the link,
// CheckImports.cmake reads the imports of the program and fails the build when one of them is a way out that is not
// in the list of this file.
//
// A DLL has imports of its own, which the wrapping of this program does not reach: those the program links are system
// libraries, and one loaded while it runs (a decoder, an extension given to run.sh with --copy) is not looked at. A
// scene that loads one must be watched from outside, with the connections of the process.

static void Describe(const sockaddr* address, int length, char* text, size_t size) {
    if (address && length >= static_cast<int>(sizeof(sockaddr_in)) && address->sa_family == AF_INET) {
        const sockaddr_in* in = reinterpret_cast<const sockaddr_in*>(address);
        uint32_t host = ntohl(in->sin_addr.s_addr);
        snprintf(text, size, "%u.%u.%u.%u:%u", host >> 24, (host >> 16) & 255, (host >> 8) & 255, host & 255, ntohs(in->sin_port));
    } else {
        snprintf(text, size, "an address of family %d", address ? address->sa_family : -1);
    }
}

extern "C" {
int32_t __real__Z11OsLaunchURLPKc(const char* url);

// The imports, as the import library names them.
extern void* __real___imp_connect;
extern void* __real___imp_sendto;
extern void* __real___imp_bind;
extern void* __real___imp_listen;
extern void* __real___imp_gethostbyname;
extern void* __real___imp_WSAAsyncGetHostByName;
extern void* __real___imp_InternetOpenA;
extern void* __real___imp_InternetConnectA;
extern void* __real___imp_HttpSendRequestA;
extern void* __real___imp_ShellExecuteA;
extern void* __real___imp_CreateProcessA;
extern void* __real___imp_CreateProcessW;

// ---- What the client asks for by itself: answered "no", and the scene goes on.

int32_t __wrap__Z11OsLaunchURLPKc(const char* url) {
    NoteUrl("open in a browser", url);
    return 0;
}

// ---- The system. A call here is a way out nobody knew: refused, and the scene fails.

int WSAAPI __wrap_connect(SOCKET s, const sockaddr* name, int namelen) {
    char text[128];
    Describe(name, namelen, text, sizeof(text));

    NoteWayOut("connect", text);
    WSASetLastError(WSAENETUNREACH);
    return SOCKET_ERROR;
}

int WSAAPI __wrap_sendto(SOCKET s, const char* buf, int len, int flags, const sockaddr* to, int tolen) {
    char text[128];
    Describe(to, tolen, text, sizeof(text));

    NoteWayOut("sendto", text);
    WSASetLastError(WSAENETUNREACH);
    return SOCKET_ERROR;
}

int WSAAPI __wrap_bind(SOCKET s, const sockaddr* name, int namelen) {
    char text[128];
    Describe(name, namelen, text, sizeof(text));
    NoteWayOut("bind", text);
    WSASetLastError(WSAEACCES);
    return SOCKET_ERROR;
}

int WSAAPI __wrap_listen(SOCKET s, int backlog) {
    NoteWayOut("listen", "");
    WSASetLastError(WSAEACCES);
    return SOCKET_ERROR;
}

hostent* WSAAPI __wrap_gethostbyname(const char* name) {
    NoteWayOut("gethostbyname", name ? name : "");
    WSASetLastError(WSAHOST_NOT_FOUND);
    return nullptr;
}

HANDLE WSAAPI __wrap_WSAAsyncGetHostByName(HWND window, u_int message, const char* name, char* buf, int buflen) {
    NoteWayOut("WSAAsyncGetHostByName", name ? name : "");
    WSASetLastError(WSAHOST_NOT_FOUND);
    return nullptr;
}

HINTERNET WINAPI __wrap_InternetOpenA(LPCSTR agent, DWORD accessType, LPCSTR proxy, LPCSTR proxyBypass, DWORD flags) {
    NoteWayOut("InternetOpenA", agent ? agent : "");
    SetLastError(ERROR_INTERNET_DISCONNECTED);
    return nullptr;
}

HINTERNET WINAPI __wrap_InternetConnectA(HINTERNET internet, LPCSTR server, INTERNET_PORT port, LPCSTR user, LPCSTR password, DWORD service, DWORD flags, DWORD_PTR context) {
    NoteWayOut("InternetConnectA", server ? server : "");
    SetLastError(ERROR_INTERNET_DISCONNECTED);
    return nullptr;
}

BOOL WINAPI __wrap_HttpSendRequestA(HINTERNET request, LPCSTR headers, DWORD headersLength, LPVOID optional, DWORD optionalLength) {
    NoteWayOut("HttpSendRequestA", "");
    SetLastError(ERROR_INTERNET_DISCONNECTED);
    return FALSE;
}

HINSTANCE WINAPI __wrap_ShellExecuteA(HWND window, LPCSTR operation, LPCSTR file, LPCSTR parameters, LPCSTR directory, INT show) {
    NoteWayOut("ShellExecuteA", file ? file : "");
    return reinterpret_cast<HINSTANCE>(static_cast<INT_PTR>(SE_ERR_ACCESSDENIED));
}

BOOL WINAPI __wrap_CreateProcessA(LPCSTR application, LPSTR commandLine, LPSECURITY_ATTRIBUTES processAttributes, LPSECURITY_ATTRIBUTES threadAttributes, BOOL inherit, DWORD flags, LPVOID environment, LPCSTR directory, LPSTARTUPINFOA startup, LPPROCESS_INFORMATION information) {
    NoteWayOut("CreateProcessA", application ? application : (commandLine ? commandLine : ""));
    SetLastError(ERROR_ACCESS_DENIED);
    return FALSE;
}

BOOL WINAPI __wrap_CreateProcessW(LPCWSTR application, LPWSTR commandLine, LPSECURITY_ATTRIBUTES processAttributes, LPSECURITY_ATTRIBUTES threadAttributes, BOOL inherit, DWORD flags, LPVOID environment, LPCWSTR directory, LPSTARTUPINFOW startup, LPPROCESS_INFORMATION information) {
    char text[512];
    WideCharToMultiByte(CP_UTF8, 0, application ? application : (commandLine ? commandLine : L""), -1, text, sizeof(text), nullptr, nullptr);
    text[sizeof(text) - 1] = '\0';
    NoteWayOut("CreateProcessW", text);
    SetLastError(ERROR_ACCESS_DENIED);
    return FALSE;
}

// The same functions for the code that calls them through their import.
void* __wrap___imp_connect = reinterpret_cast<void*>(__wrap_connect);
void* __wrap___imp_sendto = reinterpret_cast<void*>(__wrap_sendto);
void* __wrap___imp_bind = reinterpret_cast<void*>(__wrap_bind);
void* __wrap___imp_listen = reinterpret_cast<void*>(__wrap_listen);
void* __wrap___imp_gethostbyname = reinterpret_cast<void*>(__wrap_gethostbyname);
void* __wrap___imp_WSAAsyncGetHostByName = reinterpret_cast<void*>(__wrap_WSAAsyncGetHostByName);
void* __wrap___imp_InternetOpenA = reinterpret_cast<void*>(__wrap_InternetOpenA);
void* __wrap___imp_InternetConnectA = reinterpret_cast<void*>(__wrap_InternetConnectA);
void* __wrap___imp_HttpSendRequestA = reinterpret_cast<void*>(__wrap_HttpSendRequestA);
void* __wrap___imp_ShellExecuteA = reinterpret_cast<void*>(__wrap_ShellExecuteA);
void* __wrap___imp_CreateProcessA = reinterpret_cast<void*>(__wrap_CreateProcessA);
void* __wrap___imp_CreateProcessW = reinterpret_cast<void*>(__wrap_CreateProcessW);
}

// Every wrapped name is named here by the name the linker gives to the real one. A function whose name or parameters
// change no longer matches its --wrap: the real one would run again and nobody would see it. With this table the link
// fails on the name that is not there any more.
void* const g_networkReal[] = {
    reinterpret_cast<void*>(__real__Z11OsLaunchURLPKc),
    &__real___imp_connect, &__real___imp_sendto, &__real___imp_bind, &__real___imp_listen, &__real___imp_gethostbyname,
    &__real___imp_WSAAsyncGetHostByName, &__real___imp_InternetOpenA, &__real___imp_InternetConnectA,
    &__real___imp_HttpSendRequestA, &__real___imp_ShellExecuteA, &__real___imp_CreateProcessA, &__real___imp_CreateProcessW,
};
