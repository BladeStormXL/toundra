#include "engine/casc/DiskHandle.h"
#include <algorithm>
#include <windows.h>
#include <winioctl.h>

namespace Casc {

namespace {

/// What a read or a write waits on when the system does not answer at once: one for each thread, for all of its own.
class DoneEvent {
    public:
    DoneEvent() : m_event(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~DoneEvent() { CloseHandle(this->m_event); }
    DoneEvent(const DoneEvent&) = delete;
    DoneEvent& operator=(const DoneEvent&) = delete;
    HANDLE Get() const { return this->m_event; }

    private:
    HANDLE m_event;
};

/// Runs one read or write after the other until `size` bytes are done. Each is `start(done, count, place)`, as the system's own.
template <class Start>
bool Transfer(HANDLE file, uint64_t at, size_t size, const Start& start) {
    thread_local const DoneEvent s_event;

    for (size_t done = 0; done < size;) {
        OVERLAPPED place = {};
        place.Offset = static_cast<DWORD>(at + done);
        place.OffsetHigh = static_cast<DWORD>((at + done) >> 32);
        place.hEvent = s_event.Get();
        DWORD moved = 0;

        if (!start(done, static_cast<DWORD>(std::min<size_t>(size - done, 1u << 30)), &place) && GetLastError() != ERROR_IO_PENDING) {
            return false;
        }

        if (!GetOverlappedResult(file, &place, &moved, TRUE) || !moved) {
            return false;
        }

        done += moved;
    }

    return true;
}

} // namespace

DiskHandle::DiskHandle(const std::filesystem::path& path, DiskMode mode) {
    const bool writes = mode == DiskMode::WriteAlone || mode == DiskMode::WriteNew;
    const bool isAlone = mode == DiskMode::ReadAlone;
    const DWORD share = isAlone ? 0u : FILE_SHARE_READ | FILE_SHARE_DELETE | (mode == DiskMode::ReadShared ? FILE_SHARE_WRITE : 0u);
    const DWORD how = mode == DiskMode::WriteNew ? CREATE_NEW : mode == DiskMode::WriteAlone ? OPEN_ALWAYS : OPEN_EXISTING;
    // Overlapped: the system runs the reads of a file opened without it one after the other, whatever threads ask.
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ | (writes ? GENERIC_WRITE : 0u) | (isAlone ? DELETE : 0u), share, nullptr, how, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED | (isAlone ? FILE_FLAG_OPEN_REPARSE_POINT : 0u), nullptr);

    if (file != INVALID_HANDLE_VALUE) {
        this->m_file = file;
    }
}

DiskHandle::~DiskHandle() {
    if (this->m_file) {
        CloseHandle(this->m_file);
    }
}

DiskHandle& DiskHandle::operator=(DiskHandle&& other) noexcept {
    std::swap(this->m_file, other.m_file);
    return *this;
}

bool DiskHandle::GetSize(uint64_t& size) const {
    LARGE_INTEGER bytes;

    if (!GetFileSizeEx(this->m_file, &bytes)) {
        return false;
    }

    size = static_cast<uint64_t>(bytes.QuadPart);
    return true;
}

bool DiskHandle::ReadAt(uint64_t at, std::span<uint8_t> out) const {
    return Transfer(this->m_file, at, out.size(), [&](size_t done, DWORD count, OVERLAPPED* place) { return ReadFile(this->m_file, out.data() + done, count, nullptr, place); });
}

bool DiskHandle::WriteAt(uint64_t at, Bytes bytes) const {
    return Transfer(this->m_file, at, bytes.size(), [&](size_t done, DWORD count, OVERLAPPED* place) { return WriteFile(this->m_file, bytes.data() + done, count, nullptr, place); });
}

bool DiskHandle::SetSize(uint64_t size) const {
    FILE_END_OF_FILE_INFO end;
    end.EndOfFile.QuadPart = static_cast<LONGLONG>(size);
    return SetFileInformationByHandle(this->m_file, FileEndOfFileInfo, &end, sizeof(end));
}

void DiskHandle::AllowHoles() const {
    const HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    OVERLAPPED place = {};
    place.hEvent = done;
    DWORD bytes = 0;

    if (DeviceIoControl(this->m_file, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, nullptr, &place) || GetLastError() == ERROR_IO_PENDING) {
        GetOverlappedResult(this->m_file, &place, &bytes, TRUE);
    }

    CloseHandle(done);
}

bool DiskHandle::Flush() const {
    return FlushFileBuffers(this->m_file);
}

bool DiskHandle::IsPlain() const {
    BY_HANDLE_FILE_INFORMATION about;
    return GetFileInformationByHandle(this->m_file, &about) && !(about.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) && about.nNumberOfLinks == 1;
}

bool DiskHandle::Delete() const {
    FILE_DISPOSITION_INFO gone = { TRUE };
    return SetFileInformationByHandle(this->m_file, FileDispositionInfo, &gone, sizeof(gone));
}

} // namespace Casc
