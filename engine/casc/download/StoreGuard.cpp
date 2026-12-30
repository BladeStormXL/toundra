#include "engine/casc/download/StoreGuard.h"
#include <climits>
#include <windows.h>

namespace Casc {

StoreGuard::~StoreGuard() {
    this->Leave();

    if (this->m_users) {
        CloseHandle(this->m_users);
    }

    if (this->m_door) {
        CloseHandle(this->m_door);
    }
}

void StoreGuard::Leave() {
    if (this->m_isCounted.exchange(false)) {
        WaitForSingleObject(this->m_users, 0);
    }
}

void StoreGuard::Enter(const std::filesystem::path& folder) {
    const HANDLE opened = CreateFileW(folder.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);

    if (opened == INVALID_HANDLE_VALUE) {
        return;
    }

    // The same folder has the same number, whatever way leads to it.
    BY_HANDLE_FILE_INFORMATION about;
    const bool isKnown = GetFileInformationByHandle(opened, &about);
    CloseHandle(opened);

    if (!isKnown) {
        return;
    }

    const std::wstring name = L"Global\\ToundraStore-" + std::to_wstring(about.dwVolumeSerialNumber) + L"-" + std::to_wstring(about.nFileIndexHigh) + L"-" + std::to_wstring(about.nFileIndexLow);
    // For every user of this computer: they may share a game.
    SECURITY_DESCRIPTOR forAll;
    SECURITY_ATTRIBUTES rights = { sizeof(rights), &forAll, FALSE };

    if (!InitializeSecurityDescriptor(&forAll, SECURITY_DESCRIPTOR_REVISION) || !SetSecurityDescriptorDacl(&forAll, TRUE, nullptr, FALSE)) {
        return;
    }

    this->m_door = CreateMutexW(&rights, FALSE, (name + L"-door").c_str());
    this->m_users = CreateSemaphoreW(&rights, 0, LONG_MAX, (name + L"-users").c_str());
    this->m_isCounted = this->m_users && ReleaseSemaphore(this->m_users, 1, nullptr);
}

bool StoreGuard::IsAlone() const {
    LONG users = 0;

    // The only way to ask is to count one more for a moment.
    if (!this->m_isCounted || !this->m_door || !ReleaseSemaphore(this->m_users, 1, &users)) {
        return false;
    }

    WaitForSingleObject(this->m_users, 0);
    return users == 1;
}

StoreGuard::Door::Door(const StoreGuard& guard, uint32_t wait) : m_guard(guard) {
    const DWORD answer = guard.m_door ? WaitForSingleObject(guard.m_door, wait) : WAIT_FAILED;
    this->m_isOpen = answer == WAIT_OBJECT_0 || answer == WAIT_ABANDONED;
}

StoreGuard::Door::~Door() {
    if (this->m_isOpen) {
        ReleaseMutex(this->m_guard.m_door);
    }
}

bool IsPlainFolder(const std::filesystem::path& folder) {
    std::error_code failed;
    std::filesystem::path place = std::filesystem::absolute(folder, failed).lexically_normal();

    if (failed) {
        return false;
    }

    if (!place.has_filename()) {
        place = place.parent_path();
    }

    for (; place.has_relative_path(); place = place.parent_path()) {
        const DWORD about = GetFileAttributesW(place.c_str());

        if (about == INVALID_FILE_ATTRIBUTES || !(about & FILE_ATTRIBUTE_DIRECTORY) || (about & FILE_ATTRIBUTE_REPARSE_POINT)) {
            return false;
        }
    }

    return true;
}

} // namespace Casc
