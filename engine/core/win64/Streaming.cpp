#include <cctype>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <vector>
#include <windows.h>
#include "engine/core/util/MD5.h"
#include "engine/core/files/SFile2-Core.h"
#include "engine/core/streaming/Manifests.h"
#include "engine/core/streaming/Storage.h"
#include "engine/core/streaming/Streaming.h"
#include "engine/core/debug/ErrorStack.h"
#include "engine/core/files/File.h"
#include "engine/core/files/Filestack.h"
#include "engine/core/files/Filestack_Streaming.h"
#include "engine/core/debug/Log.h"
#include "engine/core/memory/MemoryStorm.h"
#include "engine/core/text/Path.h"
#include "engine/core/text/String.h"
#include "engine/core/threads/Thread.h"

static const int32_t s_queueOrder[6] = { 0, 1, 0, 2, 0, 1 };

static const int32_t s_queueGroupBase[2] = { 0, 4 };

static bool s_useBackgroundQueues = true;

static bool s_throttleProgress = true;

static HANDLE s_throttleEvent;

static CRITICAL_SECTION s_queueLock;

static HANDLE s_threadEvents[2];

static HANDLE s_pauseEvent;

static Toundra::Streaming::FILE_THREAD_CMD* s_currentCommands[2];

static std::deque<Toundra::Streaming::FILE_THREAD_CMD>* s_queues[7];

static CRITICAL_SECTION s_pauseLock;

static bool s_paused;

static HANDLE s_queueEvent;

static volatile bool s_stopThreads;

static volatile int32_t s_threadMask;

static int32_t s_busyMask;

static Toundra::Streaming::DigestStateMap* s_digestStates;

static Toundra::Streaming::PathMap* s_paths;

static int32_t s_commandsTaken;

static int32_t s_commandsFreed;

Toundra::Streaming::DownloadProgress Toundra::Streaming::s_progress;

static int32_t s_queueRotation[2];

int32_t Toundra::Streaming::GetIdleThread() {
    for (int32_t thread = 0; thread < 2; thread++) {
        if (((1 << thread) & s_threadMask) && !((1 << thread) & s_busyMask)) {
            return thread;
        }
    }

    return -1;
}

void Toundra::Streaming::DownloadProgress::Sample(uint32_t time) {
    if (++this->m_index >= 51) {
        this->m_index = 0;
    }

    this->m_samples[this->m_index].m_time = 0;
    this->m_samples[this->m_index].m_bytes = this->m_streamed;
    this->m_samples[this->m_index].m_time = time;
}

int32_t Toundra::Streaming::DownloadProgress::GetRate() {
    uint32_t last = this->m_index;
    uint32_t first;

    if (last == 50) {
        first = 0;
    } else {
        first = last + 1;

        if (!last) {
            last = 51;
        }
    }

    uint32_t end = last - 1;

    while (!this->m_samples[first].m_time) {
        if (first == end) {
            break;
        }

        if (++first > 50) {
            first = 0;
        }
    }

    for (; !this->m_samples[end].m_time; end--) {
        if (first == end) {
            break;
        }

        if (!end) {
            end = 51;
        }
    }

    int64_t bytes = this->m_samples[end].m_bytes - this->m_samples[first].m_bytes;
    int32_t time = this->m_samples[end].m_time - this->m_samples[first].m_time;

    if (first == end) {
        uint32_t next = end + 1;

        if (next == 51) {
            next = 0;
        }

        if (this->m_samples[next].m_time) {
            bytes = this->m_samples[next].m_bytes;
            time = this->m_samples[next].m_time - this->m_lastTime;
        }
    }

    if (bytes > 0) {
        return static_cast<int32_t>(1000 * (bytes / time));
    }

    return 0;
}

void Toundra::Streaming::HashFileName(Toundra::Util::Digest<16>* digest, const char* name) {
    char lower[260];
    memset(lower, 0, sizeof(lower));

    if (name) {
        char* dst = lower;

        do {
            char c = *name++;

            if (!c) {
                break;
            }

            *dst++ = c;
        } while (dst < &lower[259]);

        *dst = '\0';
    } else {
        lower[0] = '\0';
    }

    for (char* cursor = lower; *cursor; cursor++) {
        *cursor = tolower(*cursor);
    }

    Toundra::Util::HashString(digest->m_data, lower);
}

void Toundra::Streaming::WaitForLoads() {
    for (;;) {
        EnterCriticalSection(&s_queueLock);

        bool busy = false;

        for (int32_t i = 0; i < 2; i++) {
            if (s_currentCommands[i] && s_currentCommands[i]->m_type == FILE_THREAD_CMD_LOAD) {
                busy = true;
                break;
            }
        }

        LeaveCriticalSection(&s_queueLock);

        if (!busy) {
            return;
        }

        Sleep(1);
    }
}

bool Toundra::Streaming::CancelQueue(int32_t priority) {
    EnterCriticalSection(&s_queueLock);

    std::deque<FILE_THREAD_CMD>& queue = *s_queues[priority];

    for (std::deque<FILE_THREAD_CMD>::iterator it = queue.begin(); it != queue.end(); ++it) {
        if (it->m_completion && it->m_type == FILE_THREAD_CMD_COMPLETION) {
            it->m_completion->m_result = static_cast<int32_t>(s_queues[priority]->size());
            it->m_completion->m_done = true;
            SetEvent(*it->m_completion->m_event);
            it->m_completion = nullptr;
        }

        it->m_type = FILE_THREAD_CMD_NONE;
    }

    for (DigestStateMap::iterator it = s_digestStates->begin(); it != s_digestStates->end(); ++it) {
        if (it->second.m_state && it->second.m_priority == priority) {
            it->second.m_state = SFILE_LOCAL_NO;
        }
    }

    LeaveCriticalSection(&s_queueLock);
    return true;
}

bool Toundra::Streaming::PopCommand(FILE_THREAD_CMD* command, int32_t queue) {
    if (!s_queues[queue]->size()) {
        return false;
    }

    *command = s_queues[queue]->front();
    s_queues[queue]->pop_front();
    s_commandsTaken++;

    return true;
}

bool Toundra::Streaming::SelectQueue(FILE_THREAD_CMD* command, int32_t group, int32_t* queue) {
    if (group >= 1 && !s_useBackgroundQueues) {
        return false;
    }

    int32_t base = s_queueGroupBase[group];

    for (int32_t i = 0; i < 6; i++) {
        *queue = base + s_queueOrder[s_queueRotation[group]];
        s_queueRotation[group] = (s_queueRotation[group] + 1) % 6;

        if (PopCommand(command, *queue)) {
            return true;
        }
    }

    return false;
}

int32_t Toundra::Streaming::GetNextCommand(FILE_THREAD_CMD** command, int32_t thread) {
    FILE_THREAD_CMD* next = new FILE_THREAD_CMD();
    int32_t queue = 7;

    if (SelectQueue(next, 0, &queue) || (queue = 3, PopCommand(next, 3)) || SelectQueue(next, 1, &queue)) {
        s_currentCommands[thread] = next;
        *command = next;
        return queue;
    }

    delete next;
    s_commandsFreed++;
    return 7;
}

void Toundra::Streaming::DownloadProgress::FireCallback() {
    if (!this->m_enabled) {
        return;
    }

    if (s_throttleProgress && Toundra::Time::Milliseconds() - this->m_lastTime < 5000) {
        return;
    }

    PROGRESSCALLBACK callback = this->m_callback;

    if (callback) {
        callback(static_cast<uint32_t>(this->m_total), static_cast<uint32_t>(this->m_total >> 32), static_cast<uint32_t>(this->m_downloaded), static_cast<uint32_t>(this->m_downloaded >> 32), static_cast<uint32_t>(this->m_streamed), static_cast<uint32_t>(this->m_streamed >> 32), this->GetRate());
    }
}

void Toundra::Streaming::AddDownloaded(int32_t size) {
    s_progress.m_downloaded += size;
    s_progress.FireCallback();
}

void Toundra::Streaming::AddStreamed(int32_t size) {
    s_progress.m_streamed += size;

    uint32_t now = static_cast<uint32_t>(Toundra::Time::Milliseconds());

    if (now - s_progress.m_samples[s_progress.m_index].m_time > 100) {
        s_progress.Sample(now);
        s_progress.FireCallback();
    }
}

bool Toundra::Streaming::RemoveCompletion(Completion* completion, int32_t priority) {
    if (!s_queues[priority]->size()) {
        return false;
    }

    EnterCriticalSection(&s_queueLock);

    std::deque<FILE_THREAD_CMD>& queue = *s_queues[priority];

    for (std::deque<FILE_THREAD_CMD>::iterator it = queue.end(); it != queue.begin();) {
        --it;

        if (it->m_completion == completion) {
            it->m_completion = nullptr;
            LeaveCriticalSection(&s_queueLock);
            return true;
        }
    }

    LeaveCriticalSection(&s_queueLock);
    return false;
}

bool Toundra::Streaming::QueueLoad(Toundra::File::StreamRecord* file, int32_t priority, LoadRange* range, Completion* completion) {
    Toundra::File::Filesystem* fs = System_File::Stacked::s_manager;

    while (fs && fs->m_original != &System_File::Stacked::s_streamstack) {
        fs = fs->m_next;
    }

    FILE_THREAD_CMD command;
    command.m_fs = fs;
    command.m_type = FILE_THREAD_CMD_LOAD;
    command.m_file = file;
    command.m_range = static_cast<LoadRange*>(Toundra::Memory::Allocate(sizeof(LoadRange)));

    if (range) {
        memmove(command.m_range, range, sizeof(LoadRange));
    }

    command.m_completion = completion;

    EnterCriticalSection(&s_queueLock);
    s_queues[priority]->push_back(command);
    LeaveCriticalSection(&s_queueLock);

    return Toundra::Storage::RequestRange(file->m_streaming->m_entry, range->m_blockOffset, range->m_blockSize, 1);
}

bool Toundra::Streaming::RequestRanges(Toundra::File::StreamRecord* file, LoadRange* ranges, int32_t count) {
    int32_t state = 0;
    int32_t requests = 0;
    int32_t blocks = 0;
    std::vector<Completion*> completions;

    LoadRange current;
    current.m_offset = 0;
    current.m_size = 0;
    current.m_state = 0;

    for (int32_t i = 0; i < count; i++) {
        LoadRange& range = ranges[i];

        if (range.m_state > 4) {
            continue;
        }

        if (!state) {
            if (range.m_state < 2) {
                continue;
            }

            current.m_blockOffset = range.m_blockOffset;
            current.m_blockSize = range.m_blockSize;
            current.m_state = 2;
            blocks++;
            state = 2;
            continue;
        }

        if (current.m_blockOffset + current.m_blockSize != range.m_blockOffset) {
            Completion* completion = new Completion();
            Toundra::Lock::Event* event = new Toundra::Lock::Event();
            completion->m_event = event;
            *event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
            completions.push_back(completion);

            QueueLoad(file, 0, &current, completion);
            SetEvent(s_throttleEvent);
            SetEvent(s_queueEvent);
            requests++;

            if (range.m_state < 2) {
                state = 0;
            } else {
                current.m_blockOffset = range.m_blockOffset;
                current.m_blockSize = range.m_blockSize;
                state = range.m_state;
            }

            current.m_state = state;
        } else {
            current.m_blockSize += range.m_blockSize;
            blocks++;
        }
    }

    if (state) {
        if (requests || blocks < 4) {
            Completion* completion = new Completion();
            Toundra::Lock::Event* event = new Toundra::Lock::Event();
            completion->m_event = event;
            *event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
            completions.push_back(completion);
            QueueLoad(file, 0, &current, completion);
        } else {
            int32_t half = Toundra::Storage::s_blockSize * (blocks - blocks / 2);

            LoadRange second;
            second.m_offset = 0;
            second.m_size = 0;
            second.m_state = 2;
            second.m_blockOffset = current.m_blockOffset + half;
            second.m_blockSize = current.m_blockSize - half;
            current.m_blockSize = half;

            Completion* completion = new Completion();
            Toundra::Lock::Event* event = new Toundra::Lock::Event();
            completion->m_event = event;
            *event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
            completions.push_back(completion);
            QueueLoad(file, 0, &current, completion);

            completion = new Completion();
            event = new Toundra::Lock::Event();
            completion->m_event = event;
            *event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
            completions.push_back(completion);
            QueueLoad(file, 0, &second, completion);
        }
    }

    SetEvent(s_throttleEvent);
    SetEvent(s_queueEvent);

    bool success = true;

    for (std::vector<Completion*>::iterator it = completions.begin(); it != completions.end(); ++it) {
        WaitForSingleObject(*(*it)->m_event, INFINITE);
        CloseHandle(*(*it)->m_event);

        if (!(*it)->m_success) {
            success = false;
        }

        delete (*it)->m_event;
        (*it)->m_event = nullptr;
        delete *it;
        *it = nullptr;
    }

    completions.erase(completions.begin(), completions.end());

    return success;
}

bool Toundra::Streaming::QueueCompletion(Completion* completion, int32_t priority) {
    if (!s_queues[priority]->size()) {
        completion->m_result = 0;
        completion->m_done = false;
        completion->m_success = false;
        return false;
    }

    FILE_THREAD_CMD command;
    command.m_fs = nullptr;
    command.m_type = FILE_THREAD_CMD_COMPLETION;
    command.m_file = nullptr;
    command.m_range = nullptr;
    command.m_completion = completion;

    EnterCriticalSection(&s_queueLock);
    s_queues[priority]->push_back(command);
    LeaveCriticalSection(&s_queueLock);
    SetEvent(s_queueEvent);

    return true;
}

bool Toundra::Streaming::MakeLocalAsync(Toundra::File::StreamRecord* file, int64_t offset, int32_t size, int32_t priority, const char* name) {
    if (!file->m_streaming || !file->m_streaming->m_entry) {
        return false;
    }

    Toundra::Util::Digest<16> digest;
    HashFileName(&digest, name);

    DigestStateMap::iterator it = s_digestStates->find(digest);

    if (it != s_digestStates->end()) {
        if (it->second.m_state == SFILE_LOCAL_YES) {
            return true;
        }

        if (it->second.m_state == SFILE_LOCAL_PARTIAL && it->second.m_priority <= priority) {
            return true;
        }
    }

    StorageEntry* entry = file->m_streaming->m_entry;

    if (!entry) {
        return false;
    }

    int32_t count;
    LoadRange* ranges = Toundra::Storage::GetRange(entry, offset, size, &count, true);

    if (!ranges || !count) {
        return false;
    }

    bool queued = false;

    for (int32_t i = 0; i < count; i++) {
        if (static_cast<uint32_t>(ranges[i].m_state - 2) <= 2) {
            QueueLoad(file, priority, &ranges[i], nullptr);
            queued = true;
        }
    }

    if (queued) {
        (*s_digestStates)[digest].m_state = SFILE_LOCAL_PARTIAL;
        (*s_digestStates)[digest].m_priority = priority;

        if (s_useBackgroundQueues) {
            SetEvent(s_queueEvent);
        }
    } else {
        (*s_digestStates)[digest].m_state = SFILE_LOCAL_YES;
        AddDownloaded(size);
    }

    Toundra::Memory::Free(ranges);
    return true;
}

int32_t Toundra::Streaming::CheckFileRange(const char* path, int64_t offset, int32_t size, const char* name, int32_t flags) {
    Toundra::Util::Digest<16> digest;
    HashFileName(&digest, name);

    DigestStateMap::iterator it = s_digestStates->find(digest);
    int32_t previous = SFILE_LOCAL_NO;

    if (it != s_digestStates->end()) {
        previous = it->second.m_state;

        if (previous == SFILE_LOCAL_YES) {
            return SFILE_LOCAL_YES;
        }
    }

    if (!path) {
        return SFILE_LOCAL_UNKNOWN;
    }

    std::string key = ResolveFilePath(std::string(path));

    if (!Toundra::Storage::s_storage) {
        return SFILE_LOCAL_UNKNOWN;
    }

    std::map<std::string, StorageEntry>::iterator entry = Toundra::Storage::s_storage->find(key);

    if (entry == Toundra::Storage::s_storage->end()) {
        return SFILE_LOCAL_UNKNOWN;
    }

    int32_t count;
    LoadRange* ranges = Toundra::Storage::GetRange(&entry->second, offset, size, &count, false);

    if (!ranges || !count) {
        return SFILE_LOCAL_UNKNOWN;
    }

    int32_t result = SFILE_LOCAL_YES;

    for (LoadRange* range = ranges; count > 0 && result; range++, count--) {
        switch (range->m_state) {
            case 1:
            case 3:
                if (result == SFILE_LOCAL_YES) {
                    result = SFILE_LOCAL_PARTIAL;
                }

                break;

            case 2:
            case 4:
                result = SFILE_LOCAL_NO;
                break;
        }
    }

    Toundra::Memory::Free(ranges);

    if (previous != result) {
        (*s_digestStates)[digest].m_state = result;
    }

    return result;
}

int32_t Toundra::Streaming::GetIsLocalAmount(const char* path, int64_t offset, int32_t size, const char* name) {
    Toundra::Util::Digest<16> digest;
    HashFileName(&digest, name);

    DigestStateMap::iterator it = s_digestStates->find(digest);

    if (it != s_digestStates->end() && it->second.m_state == SFILE_LOCAL_YES) {
        return size;
    }

    std::string key = ResolveFilePath(std::string(path));

    if (!Toundra::Storage::s_storage) {
        return size;
    }

    std::map<std::string, StorageEntry>::iterator entry = Toundra::Storage::s_storage->find(key);

    if (entry == Toundra::Storage::s_storage->end()) {
        return size;
    }

    int32_t local = size;
    int32_t count;
    LoadRange* ranges = Toundra::Storage::GetRange(&entry->second, offset, size, &count, false);

    if (ranges && count) {
        local = 0;

        for (int32_t i = 0; i < count; i++) {
            if (!ranges[i].m_state) {
                local += ranges[i].m_size;
            }
        }

        Toundra::Memory::Free(ranges);
    }

    return local;
}

bool Toundra::Streaming::MakeLocalBlocking(Toundra::File::StreamRecord* file, int64_t offset, int32_t size, int32_t priority, const char* name) {
    Toundra::Util::Digest<16> digest;
    HashFileName(&digest, name);

    DigestStateMap::iterator it = s_digestStates->find(digest);

    if (it != s_digestStates->end() && it->second.m_state == SFILE_LOCAL_YES) {
        return true;
    }

    std::string key = ResolveFilePath(std::string(file->m_pathname));

    if (!Toundra::Storage::s_storage) {
        return false;
    }

    std::map<std::string, StorageEntry>::iterator entry = Toundra::Storage::s_storage->find(key);

    if (entry == Toundra::Storage::s_storage->end()) {
        return false;
    }

    int32_t count;
    LoadRange* ranges = Toundra::Storage::GetRange(&entry->second, offset, size, &count, true);

    if (!ranges || !count) {
        return false;
    }

    std::vector<Completion*> completions;
    bool queued = false;

    for (int32_t i = 0; i < count; i++) {
        LoadRange& range = ranges[i];

        if (static_cast<uint32_t>(range.m_state - 2) > 2) {
            continue;
        }

        if (range.m_blockSize <= 0) {
            Toundra::Memory::Free(ranges);
            return false;
        }

        LoadRange request;
        request.m_state = 2;
        request.m_blockOffset = range.m_blockOffset;
        request.m_blockSize = range.m_blockSize;
        queued = true;

        Completion* completion = new Completion();
        Toundra::Lock::Event* event = new Toundra::Lock::Event();
        completion->m_event = event;
        *event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
        completions.push_back(completion);

        QueueLoad(file, priority, &request, completion);
        SetEvent(s_throttleEvent);
        SetEvent(s_queueEvent);
    }

    if (!queued) {
        Toundra::Memory::Free(ranges);
        return true;
    }

    SetEvent(s_throttleEvent);
    SetEvent(s_queueEvent);

    bool success = true;

    for (std::vector<Completion*>::iterator it = completions.begin(); it != completions.end(); ++it) {
        WaitForSingleObject(*(*it)->m_event, INFINITE);
        CloseHandle(*(*it)->m_event);

        if (!(*it)->m_success) {
            success = false;
        }

        delete (*it)->m_event;
        (*it)->m_event = nullptr;
        delete *it;
        *it = nullptr;
    }

    completions.erase(completions.begin(), completions.end());
    Toundra::Memory::Free(ranges);

    return success;
}

bool System_File::Stacked::stream_flush(Toundra::File::Filesystem* fs, FileParms* parms) {
    Toundra::File::StreamRecord* file = parms->m_stream;

    if (file->m_streaming && file->m_streaming->m_entry) {
        EnterCriticalSection(&s_queueLock);

        for (int32_t i = 0; i < 7; i++) {
            std::deque<Toundra::Streaming::FILE_THREAD_CMD>* queue = s_queues[i];

            if (queue->size()) {
                for (std::deque<Toundra::Streaming::FILE_THREAD_CMD>::iterator it = queue->begin(); it != queue->end(); ++it) {
                    if (file == it->m_file && it->m_type == Toundra::Streaming::FILE_THREAD_CMD_LOAD) {
                        it->m_type = Toundra::Streaming::FILE_THREAD_CMD_NONE;
                    }
                }
            }
        }

        for (int32_t i = 0; i < 2; i++) {
            if (s_currentCommands[i] && file == s_currentCommands[i]->m_file && s_currentCommands[i]->m_type == Toundra::Streaming::FILE_THREAD_CMD_LOAD) {
                s_currentCommands[i]->m_type = Toundra::Streaming::FILE_THREAD_CMD_NONE;
            }
        }

        LeaveCriticalSection(&s_queueLock);

        if (!Toundra::Storage::FlushFile(fs->m_next, file)) {
            return false;
        }
    }

    if (!fs->m_next) {
        return false;
    }

    return (*reinterpret_cast<FileFunc*>(reinterpret_cast<uintptr_t>(fs->m_next) + parms->m_verb))(fs->m_next, parms);
}

bool Toundra::Streaming::LoadFile(Toundra::File::Filesystem* fs, Toundra::File::StreamRecord* file, LoadRange* range) {
    Toundra::Storage::StorageEntryRef ref(file->m_streaming->m_entry);
    StorageEntry* entry = ref.m_entry;

    if (!entry) {
        EnterCriticalSection(&Toundra::Storage::s_storageLock);
        LeaveCriticalSection(&Toundra::Storage::s_storageLock);
        return false;
    }

    int32_t count = 0;
    LoadRange* ranges = file->m_streaming ? Toundra::Storage::GetRange(entry, range->m_blockOffset, range->m_blockSize, &count, true) : nullptr;

    if (!ranges || !count) {
        EnterCriticalSection(&Toundra::Storage::s_storageLock);
        entry->m_refCount--;
        LeaveCriticalSection(&Toundra::Storage::s_storageLock);
        return false;
    }

    bool requested = false;
    int32_t failState = 3;

    EnterCriticalSection(&Toundra::Storage::s_storageLock);

    for (int32_t i = 0; i < count; i++) {
        LoadRange& loadRange = ranges[i];

        if (loadRange.m_state == 3) {
            failState = 1;
            Toundra::Storage::RequestRange(entry, loadRange.m_blockOffset, loadRange.m_blockSize, 4);
            requested = true;
        } else if (loadRange.m_state == 2 || loadRange.m_state == 4) {
            failState = 0;
            Toundra::Storage::RequestRange(entry, loadRange.m_blockOffset, loadRange.m_blockSize, 4);
            requested = true;
        }
    }

    LeaveCriticalSection(&Toundra::Storage::s_storageLock);
    Toundra::Memory::Free(ranges);

    if (!requested) {
        Toundra::Log::Printf(3, "Logs/Profiling_File_Defer_Cancelled.log", "%10lld, %10d - %s\n", range->m_blockOffset, range->m_blockSize, file->m_pathname);
        EnterCriticalSection(&Toundra::Storage::s_storageLock);
        entry->m_refCount--;
        LeaveCriticalSection(&Toundra::Storage::s_storageLock);
        return true;
    }

    Toundra::Log::Printf(3, "Logs/Profiling_File_Defer.log", "%10lld, %10d - %s\n", range->m_blockOffset, range->m_blockSize, file->m_pathname);
    s_statBytesDownloaded += range->m_blockSize;

    uint8_t* data = static_cast<uint8_t*>(Toundra::Memory::Allocate(range->m_blockSize));

    std::string url;
    url = ManifestInfo::GetRemotePath(file->m_streaming->m_path);

    Manifests::TransportItem* transport = ManifestInfo::GetTransportItem(file->m_streaming->m_path);
    int32_t maxRetry = ManifestInfo::GetServerItemMaxRetry(std::string(url), file->m_streaming->m_path);

    bool result = Transport::Read(transport, std::string(url), maxRetry, data, file->m_info.m_size, range->m_blockOffset, range->m_blockSize);

    if (!result) {
        ManifestInfo::DeactivateServer(std::string(url), file->m_streaming->m_path);
        Toundra::Memory::Free(data);
    } else if (range->m_blockSize > Toundra::Storage::s_blockSize) {
        int32_t written = 0;
        int32_t left = range->m_blockSize;

        while (left > 0) {
            int32_t chunk = Toundra::Storage::s_blockSize < left ? Toundra::Storage::s_blockSize : left;
            result &= Toundra::Storage::QueueWrite(fs, file, &data[written], range->m_blockOffset + written, chunk, false);
            written += chunk;
            left -= chunk;
        }

        Toundra::Memory::Free(data);
    } else {
        result = Toundra::Storage::QueueWrite(fs, file, data, range->m_blockOffset, range->m_blockSize, true);
    }

    if (!result) {
        Toundra::Storage::SetRangeAs(entry, range->m_blockOffset, range->m_blockSize, failState);
    }

    EnterCriticalSection(&Toundra::Storage::s_storageLock);
    entry->m_refCount--;
    LeaveCriticalSection(&Toundra::Storage::s_storageLock);

    return result;
}

uint32_t Toundra::Streaming::DownloadThread(void* param) {
    int32_t thread = *static_cast<int32_t*>(param);
    delete static_cast<int32_t*>(param);

    EnterCriticalSection(&s_queueLock);
    int32_t bit = 1 << thread;
    s_threadMask |= bit;
    LeaveCriticalSection(&s_queueLock);

    if (!s_stopThreads) {
        for (;;) {
            if (Toundra::Lock::EventWait(100, s_queueEvent) || Toundra::Lock::EventWait(5, s_threadEvents[thread])) {
                while (!s_stopThreads) {
                    if (s_paused) {
                        WaitForSingleObject(s_pauseEvent, INFINITE);
                        SetEvent(s_pauseEvent);
                    }

                    EnterCriticalSection(&s_queueLock);
                    s_busyMask |= bit;

                    FILE_THREAD_CMD* command = nullptr;
                    int32_t queue = GetNextCommand(&command, thread);

                    if (queue == 7) {
                        LeaveCriticalSection(&s_queueLock);
                        break;
                    }

                    int32_t pending = 0;

                    for (int32_t i = 0; i < 7; i++) {
                        pending += static_cast<int32_t>(s_queues[i]->size());
                    }

                    if (pending > 0) {
                        int32_t idle = GetIdleThread();

                        if (idle >= 0) {
                            SetEvent(s_threadEvents[idle]);
                        }
                    }

                    LeaveCriticalSection(&s_queueLock);

                    bool success = true;
                    bool requeue = false;

                    if (command->m_type == FILE_THREAD_CMD_NONE) {
                        success = false;
                    } else if (command->m_type == FILE_THREAD_CMD_LOAD) {
                        if (LoadFile(command->m_fs, command->m_file, command->m_range)) {
                            command->m_type = FILE_THREAD_CMD_NONE;
                        } else if (command->m_type && !command->m_completion) {
                            requeue = true;
                            success = false;
                        }
                    } else if (command->m_type == FILE_THREAD_CMD_COMPLETION) {
                        command->m_type = FILE_THREAD_CMD_NONE;

                        if (!pending) {
                            WaitForLoads();
                        }
                    }

                    if (command->m_completion) {
                        command->m_completion->m_result = static_cast<int32_t>(s_queues[queue]->size());
                        command->m_completion->m_done = false;
                        command->m_completion->m_success = success;
                        SetEvent(*command->m_completion->m_event);
                        command->m_completion = nullptr;
                    }

                    EnterCriticalSection(&s_queueLock);

                    if (requeue) {
                        s_queues[queue]->push_front(*command);
                        AddStreamed(0);
                    }

                    FILE_THREAD_CMD* current = s_currentCommands[thread];

                    if (current) {
                        s_currentCommands[thread] = nullptr;
                        Toundra::Memory::Free(current->m_range);
                        delete current;
                        s_commandsFreed++;
                    }

                    LeaveCriticalSection(&s_queueLock);

                    System_File::FileError& error = System_File::s_error;

                    if (error.m_errorStack) {
                        Toundra::Debug::FreeErrorStack(error.m_errorStack);
                    }

                    error.m_errorStack = nullptr;

                    if (queue > 2) {
                        WaitForSingleObject(s_throttleEvent, FileManifest::GetBGPreloadSleep());
                    }
                }
            }

            EnterCriticalSection(&s_queueLock);
            s_busyMask &= ~bit;
            LeaveCriticalSection(&s_queueLock);

            if (s_stopThreads) {
                break;
            }
        }
    }

    EnterCriticalSection(&s_queueLock);
    s_threadMask &= ~bit;
    LeaveCriticalSection(&s_queueLock);

    return 1;
}

bool Toundra::Streaming::InitializeStreaming(const char* manifest, const char* storagePath, const char* variant, const char* dataPath, bool required) {
    if (s_streamingReady) {
        return true;
    }

    char cwd[260];
    cwd[0] = '\0';

    if (!Toundra::File::GetWorkingDirectory(cwd, sizeof(cwd))) {
        Toundra::File::AddToLastErrorStack(0, "InitializeStreaming - Failed to get working directory", 20);
        return false;
    }

    char root[260];

    if (!manifest || Toundra::String::EqualI(manifest, s_httpPrefix, s_httpPrefix ? strlen(s_httpPrefix) : 0)) {
        Toundra::String::Copy(root, cwd, sizeof(root));
    } else {
        char absolute[260];

        if (!Toundra::File::MakeAbsolutePath(manifest, absolute, sizeof(absolute), false)) {
            Toundra::File::AddToLastErrorStack(0, "InitializeStreaming - Failed to make absolute manifest path", 20);
            return false;
        }

        int32_t length = static_cast<int32_t>(Toundra::String::FindFilename(absolute) - absolute + 1);
        Toundra::String::Copy(root, absolute, length <= 260 ? length : 260);
    }

    if (dataPath && (!Toundra::File::MakeAbsolutePath(dataPath, root, sizeof(root), false) || !Toundra::File::IsDirectory(dataPath))) {
        Toundra::File::AddToLastErrorStack(0, "InitializeStreaming - Invalid data path specified", 20);
    }

    if (variant && *variant) {
        Toundra::String::Copy(Toundra::Storage::s_variantName, variant, sizeof(Toundra::Storage::s_variantName));
    }

    if (!Toundra::File::SetWorkingDirectory(root)) {
        Toundra::File::AddToLastErrorStack(0, "InitializeStreaming - Failed to change working directory", 20);
        return false;
    }

    s_paths = new PathMap();

    bool manifestLoaded = ManifestInfo::Initialize(manifest);
    s_isStreamingTrial = FileManifest::GetIsStreamingTrial();

    if (!manifestLoaded) {
        Toundra::File::SetWorkingDirectory(cwd);
        Toundra::File::AddToLastErrorStack(0, "InitializeStreaming - Could not load manifest", 20);
        return false;
    }

    bool storage = true;

    if (storagePath && *storagePath) {
        if (!Toundra::Storage::Initialize(storagePath, required)) {
            if (required) {
                storage = false;
            } else {
                storage = Toundra::Storage::Initialize();
                Toundra::File::Delete(storagePath);
            }
        }
    } else {
        storage = Toundra::Storage::Initialize();
    }

    if (!storage) {
        Toundra::File::SetWorkingDirectory(cwd);
        Toundra::File::AddToLastErrorStack(0, "InitializeStreaming - Could not initialize storage", 20);
        return false;
    }

    s_digestStates = new DigestStateMap();

    for (int32_t i = 0; i < 7; i++) {
        s_queues[i] = new std::deque<FILE_THREAD_CMD>();
    }

    InitializeCriticalSection(&s_queueLock);
    s_queueEvent = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    s_throttleEvent = CreateEventA(nullptr, FALSE, FALSE, nullptr);

    for (int32_t i = 0; i < 2; i++) {
        s_currentCommands[i] = nullptr;
        s_threadEvents[i] = CreateEventA(nullptr, FALSE, FALSE, nullptr);

        int32_t* thread = new int32_t;
        *thread = i;
        Toundra::Thread::CreateDetached(DownloadThread, thread, Toundra::String::QuickFormat<1024>("Stream BG DL %d", i).m_buffer);
    }

    s_paused = false;
    InitializeCriticalSection(&s_pauseLock);
    s_pauseEvent = CreateEventA(nullptr, FALSE, FALSE, nullptr);

    System_File::Stacked::PushStreaming();
    s_streamingReady = true;

    if (Toundra::File::SetWorkingDirectory(cwd)) {
        return true;
    }

    Toundra::File::AddToLastErrorStack(0, "InitializeStreaming - Failed to restore working directory", 20);
    return false;
}

char* GetComponentVersionData(uint32_t* size) {
    *size = 0;

    HRSRC resource = FindResourceExA(nullptr, "BLIZZARDCOMPONENT", "BLIZZARDCOMPONENT", 0);

    if (!resource) {
        return nullptr;
    }

    HGLOBAL handle = LoadResource(nullptr, resource);

    if (!handle) {
        return nullptr;
    }

    const void* source = LockResource(handle);
    *size = SizeofResource(nullptr, resource);

    char* data = new char[*size + 1];
    data[*size] = '\0';
    memcpy(data, source, *size);

    return data;
}

std::string Toundra::Streaming::ResolveFilePath(const std::string& path) {
    if (!s_paths) {
        return std::string();
    }

    if ((*s_paths)[path].size()) {
        return (*s_paths)[path];
    }

    char absolute[260];

    if (!Toundra::File::MakeAbsolutePath(path.c_str(), absolute, 260, false)) {
        return std::string();
    }

    char normalized[260];
    char* dst = normalized;
    const char* src = absolute;
    uint32_t left = 260;

    while (true) {
        char c = *src++;
        left--;

        if (!c) {
            *dst = '\0';
            break;
        }

        *dst++ = c == '/' ? '\\' : c;

        if (!left) {
            dst[-1] = '\0';
            break;
        }
    }

    StringToLower(normalized);
    (*s_paths)[path].assign(normalized, strlen(normalized));
    return std::string((*s_paths)[path]);
}

bool Toundra::Streaming::IsStreamedFile(const char* path) {
    if (!Toundra::Streaming::s_streamingReady || !path) {
        return false;
    }

    std::string resolved = Toundra::Streaming::ResolveFilePath(std::string(path));

    if (!Toundra::Storage::s_storage) {
        return false;
    }

    return Toundra::Storage::s_storage->find(resolved) != Toundra::Storage::s_storage->end();
}

void StopStreaming() {
    if (Toundra::Streaming::s_streamingReady) {
        Toundra::Streaming::s_progress.FireCallback();
        s_stopThreads = true;
        SetEvent(s_queueEvent);
        SetEvent(s_throttleEvent);
        s_paused = false;
        SetEvent(s_pauseEvent);

        while (s_threadMask > 0) {
            Sleep(10);
        }

        CloseHandle(s_queueEvent);
        CloseHandle(s_throttleEvent);

        for (uint32_t i = 0; i < sizeof(s_threadEvents) / sizeof(s_threadEvents[0]); i++) {
            CloseHandle(s_threadEvents[i]);
            delete s_currentCommands[i];
        }

        DeleteCriticalSection(&s_queueLock);
        s_queueLock.DebugInfo = nullptr;
        CloseHandle(s_pauseEvent);
        DeleteCriticalSection(&s_pauseLock);
        s_pauseLock.DebugInfo = nullptr;

        delete s_digestStates;

        for (uint32_t i = 0; i < sizeof(s_queues) / sizeof(s_queues[0]); i++) {
            delete s_queues[i];
        }

        delete s_paths;
        s_paths = nullptr;
        Toundra::Streaming::s_streamingReady = false;
    }

    Toundra::Storage::Shutdown();

    delete Toundra::Streaming::ManifestInfo::s_instance;
    Toundra::Streaming::ManifestInfo::s_instance = nullptr;
}
