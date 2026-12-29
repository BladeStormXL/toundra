#include <cstdint>
#include <cstring>
#include "engine/core/mpq/SFileArchives.h"
#include "engine/core/mpq/MPQGlobals.h"
#include "engine/core/system/Process.h"

Toundra::Lock::ConstructOnce<System_MPQGlobals::Globals> System_MPQGlobals::s_globals;

static System_MPQGlobals::RegisterGlobalStorage s_registerGlobalStorage;

bool System_MPQGlobals::ArchiveLess::operator()(const System_SFile::ARCHIVEREC* a, const System_SFile::ARCHIVEREC* b) const {
    if (a->priority == b->priority) {
        return a->id > b->id;
    }

    return a->priority > b->priority;
}

System_MPQGlobals::Globals::Globals() {
    this->m_mopaq.m_directAccess = 0;

    if (!Toundra::Process::GetProcessDirectory(this->m_mopaq.m_basePath, sizeof(this->m_mopaq.m_basePath))) {
        this->m_mopaq.m_basePath[0] = '\0';
    }

    this->m_mopaq.m_openCallback = nullptr;
    this->m_mopaq.m_openCallbackParam = nullptr;
}

System_MPQGlobals::ArchiveList* System_MPQGlobals::GetArchiveList() {
    return &s_globals.Get()->m_archives;
}

Toundra::Lock::RMutex* System_MPQGlobals::GetArchiveLock() {
    return &s_globals.Get()->m_archiveLock;
}

System_MPQGlobals::MopaqGlobals* System_MPQGlobals::GetMopaqGlobals() {
    return &s_globals.Get()->m_mopaq;
}

Toundra::Lock::RMutex* System_MPQGlobals::GetMopaqGlobalsLock() {
    return &s_globals.Get()->m_mopaqLock;
}

System_MPQGlobals::WorkerPool* System_MPQGlobals::GetWorkerPool() {
    return &s_globals.Get()->m_workerPool;
}

uint32_t System_MPQGlobals::Worker::ThreadProc(void* param) {
    Worker* worker = static_cast<Worker*>(param);

    Toundra::Lock::EventWaitForever(worker->start.m_event);

    while (worker->m_proc) {
        worker->m_proc(worker->param);
        worker->m_proc = nullptr;
        worker->param = nullptr;
        Toundra::Lock::EventSet(worker->done.m_event);
        Toundra::Lock::EventWaitForever(worker->start.m_event);
    }

    return 0;
}

System_MPQGlobals::Worker::Worker() {
    this->m_proc = nullptr;
    this->param = nullptr;
    Toundra::Thread::Create(ThreadProc, this, &this->thread, "", 0, 0x40000);
}

void System_MPQGlobals::WorkerPool::Acquire(uint32_t count, Worker** workers) {
    uint32_t i = 0;

    if (!count) {
        return;
    }

    Toundra::Lock::MutexEnter(this->m_mutex.m_mutex);

    for (; i < count && !this->m_workers.empty(); i++) {
        workers[i] = this->m_workers.back();
        this->m_workers.pop_back();
    }

    for (; i < count; i++) {
        workers[i] = new Worker();
    }

    Toundra::Lock::MutexLeave(this->m_mutex.m_mutex);
}

void System_MPQGlobals::WorkerPool::Release(uint32_t count, Worker** workers) {
    if (!count) {
        return;
    }

    Toundra::Lock::MutexEnter(this->m_mutex.m_mutex);

    do {
        this->m_workers.push_back(*workers++);
    } while (--count);

    Toundra::Lock::MutexLeave(this->m_mutex.m_mutex);
}

System_SFile::ARCHIVEREC* System_MPQGlobals::FindArchiveByName(const char* name) {
    ArchiveList* archives = GetArchiveList();

    for (ArchiveList::iterator it = archives->begin(); it != archives->end(); ++it) {
        if (name && *it && !_stricmp(name, (*it)->name)) {
            return *it;
        }
    }

    return nullptr;
}

System_MPQGlobals::Globals::~Globals() = default;

System_MPQGlobals::WorkerPool::~WorkerPool() {
    for (std::vector<Worker*>::iterator it = this->m_workers.begin(); it != this->m_workers.end(); ++it) {
        delete *it;
    }
}

System_MPQGlobals::Worker::~Worker() {
    this->m_proc = nullptr;
    Toundra::Lock::EventSet(this->start.m_event);
    Toundra::Thread::WaitForever(this->thread);
    Toundra::Thread::Close(this->thread);
}

void System_MPQGlobals::RegisterGlobalStorage::Shutdown() {
    if (s_globals.m_constructed) {
        reinterpret_cast<Globals*>(s_globals.m_storage)->~Globals();
        s_globals.m_constructed = false;
        s_globals.m_count.m_value = 0;
    }
}

System_MPQGlobals::RegisterGlobalStorage::RegisterGlobalStorage() : Toundra::Using::Use("Toundra::Mopaq") {
    System_Using::Intern(this->m_name)->shutdownproc = System_MPQGlobals::RegisterGlobalStorage::Shutdown;
    Toundra::Using::DependsOn("Toundra::Mopaq", "Toundra::Memory");
    Toundra::Using::DependsOn("Toundra::Mopaq", "Toundra::File");
    Toundra::Using::DependsOn("Toundra::Mopaq", "Toundra::ThreadLocalStorage");
    Toundra::Using::DependsOn("Toundra::ThreadLocalStorage", "Toundra::Memory");
}
