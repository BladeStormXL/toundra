#include "tools/scripted-world/ScriptedWorld.h"

#include <windows.h>
#include <winhttp.h>

// The ways out of the download of the game's files (engine/casc/download), closed as those of Network.cpp are: here because the
// headers of the two libraries of the system do not go together. Without a connection and a request the others reach nobody.

extern "C" {
// The imports, as the import library names them.
extern void* __real___imp_WinHttpConnect;
extern void* __real___imp_WinHttpSendRequest;

HINTERNET WINAPI __wrap_WinHttpConnect(HINTERNET session, LPCWSTR server, INTERNET_PORT port, DWORD reserved) {
    char text[512] = {};
    WideCharToMultiByte(CP_UTF8, 0, server ? server : L"", -1, text, sizeof(text) - 1, nullptr, nullptr);
    NoteWayOut("WinHttpConnect", text);
    SetLastError(ERROR_WINHTTP_CANNOT_CONNECT);
    return nullptr;
}

BOOL WINAPI __wrap_WinHttpSendRequest(HINTERNET request, LPCWSTR headers, DWORD headersLength, LPVOID optional, DWORD optionalLength, DWORD totalLength, DWORD_PTR context) {
    NoteWayOut("WinHttpSendRequest", "");
    SetLastError(ERROR_WINHTTP_CANNOT_CONNECT);
    return FALSE;
}

// The same functions for the code that calls them through their import.
decltype(&WinHttpConnect) __wrap___imp_WinHttpConnect = __wrap_WinHttpConnect;
decltype(&WinHttpSendRequest) __wrap___imp_WinHttpSendRequest = __wrap_WinHttpSendRequest;
}

/// As g_networkReal: the link fails when a wrapped name is not there any more.
void* const g_downloadReal[] = { &__real___imp_WinHttpConnect, &__real___imp_WinHttpSendRequest };
