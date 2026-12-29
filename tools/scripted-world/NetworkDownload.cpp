#include "tools/scripted-world/ScriptedWorld.h"

#include <windows.h>
#include <winhttp.h>

// The ways out of the download of the game's files (engine/casc/download), closed as those of Network.cpp are: here because the
// headers of the two libraries of the system do not go together. Without a connection and a request the others reach nobody. A server of this
// computer, for the scene "arrival", is no way out.

extern "C" {
// The imports, as the import library names them.
extern void* __real___imp_WinHttpConnect;
extern void* __real___imp_WinHttpSendRequest;
HINTERNET WINAPI __real_WinHttpConnect(HINTERNET session, LPCWSTR server, INTERNET_PORT port, DWORD reserved);
BOOL WINAPI __real_WinHttpSendRequest(HINTERNET request, LPCWSTR headers, DWORD headersLength, LPVOID optional, DWORD optionalLength, DWORD totalLength, DWORD_PTR context);

HINTERNET WINAPI __wrap_WinHttpConnect(HINTERNET session, LPCWSTR server, INTERNET_PORT port, DWORD reserved) {
    if (server && !wcscmp(server, L"127.0.0.1")) {
        return __real_WinHttpConnect(session, server, port, reserved);
    }

    char text[512] = {};
    WideCharToMultiByte(CP_UTF8, 0, server ? server : L"", -1, text, sizeof(text) - 1, nullptr, nullptr);
    NoteWayOut("WinHttpConnect", text);
    SetLastError(ERROR_WINHTTP_CANNOT_CONNECT);
    return nullptr;
}

// Only a connection made above has a request.
BOOL WINAPI __wrap_WinHttpSendRequest(HINTERNET request, LPCWSTR headers, DWORD headersLength, LPVOID optional, DWORD optionalLength, DWORD totalLength, DWORD_PTR context) {
    return __real_WinHttpSendRequest(request, headers, headersLength, optional, optionalLength, totalLength, context);
}

// The same functions for the code that calls them through their import.
decltype(&WinHttpConnect) __wrap___imp_WinHttpConnect = __wrap_WinHttpConnect;
decltype(&WinHttpSendRequest) __wrap___imp_WinHttpSendRequest = __wrap_WinHttpSendRequest;
}

/// As g_networkReal: the link fails when a wrapped name is not there any more.
void* const g_downloadReal[] = { &__real___imp_WinHttpConnect, &__real___imp_WinHttpSendRequest };
