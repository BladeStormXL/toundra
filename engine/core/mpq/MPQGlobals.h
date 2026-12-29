#pragma once

#include <cstdint>
#include <functional>
#include <set>
#include <vector>
#include "engine/core/mpq/SFileArchives.h"
#include "engine/core/threads/Lock.h"
#include "engine/core/memory/AllocSTL.h"
#include "engine/core/threads/Thread.h"
#include "engine/core/system/Using.h"

namespace System_MPQGlobals {

struct ArchiveLess {
    bool operator()(const System_SFile::ARCHIVEREC* a, const System_SFile::ARCHIVEREC* b) const;
};

using ArchiveList = std::set<System_SFile::ARCHIVEREC*, ArchiveLess, Toundra::Memory::AllocSTL_raw<System_SFile::ARCHIVEREC*>>;

struct MopaqGlobals {
    uint32_t m_directAccess;
    char m_basePath[260];
    void (*m_openCallback)(const char* name, void* param);
    void* m_openCallbackParam;
    // The original ends with the mode (0110) and the callback (0114) of a per-file MD5 check, which this client does not do.
};

class Worker {
    public:
    static uint32_t ThreadProc(void* param);

    Toundra::Thread::ThreadRecord* thread;
    Toundra::Lock::EventObject start;
    Toundra::Lock::EventObject done;
    void (*m_proc)(void* param);
    void* param;

    Worker();
    ~Worker();
};

class WorkerPool {
    public:
    Toundra::Lock::RMutex m_mutex;
    std::vector<Worker*> m_workers;

    ~WorkerPool();
    void Acquire(uint32_t count, Worker** workers);
    void Release(uint32_t count, Worker** workers);
};

class Globals {
    public:
    ArchiveList m_archives;
    Toundra::Lock::RMutex m_archiveLock;
    MopaqGlobals m_mopaq;
    Toundra::Lock::RMutex m_mopaqLock;
    WorkerPool m_workerPool;

    Globals();
    ~Globals();
};

class RegisterGlobalStorage : public Toundra::Using::Use {
    public:
    static void Shutdown();

    RegisterGlobalStorage();
};

extern Toundra::Lock::ConstructOnce<Globals> s_globals;

System_SFile::ARCHIVEREC* FindArchiveByName(const char* name);
ArchiveList* GetArchiveList();
Toundra::Lock::RMutex* GetArchiveLock();
MopaqGlobals* GetMopaqGlobals();
Toundra::Lock::RMutex* GetMopaqGlobalsLock();
WorkerPool* GetWorkerPool();

}
