#include <cstdint>
#include <cstdlib>
#include <windows.h>
#include "engine/core/system/Hardware.h"
#include "engine/core/threads/Lock.h"
#include "engine/core/threads/Thread.h"
#include "engine/core/threads/ThreadLocalStorage.h"

Toundra::Thread::ThreadPoolRecord* System_Thread::s_defaultPool;

System_Thread::ThreadWorker::ThreadWorker() {
    this->m_thread = nullptr;
    this->m_pool = nullptr;
    this->m_task = nullptr;
    this->m_taskFunction = nullptr;
    this->m_taskParam = nullptr;
}

Toundra::Thread::ThreadPoolRecord::ThreadPoolRecord(uint32_t count, uint32_t maxWorkers, int64_t unk) {
    Toundra::Lock::ScopedMutex lock(this->m_mutex.m_mutex);
    this->m_count = count;
    this->m_maxWorkers = maxWorkers;

    for (uint32_t i = 0; i < count; i++) {
        System_Thread::ThreadWorker* worker = new System_Thread::ThreadWorker();

        if (!worker) {
            break;
        }

        worker->Start(this, 0, 0);
        this->m_workers.push_back(worker);
        this->m_idle.push_back(worker);
    }
}

Toundra::Thread::ThreadPoolRecord::~ThreadPoolRecord() {
    {
        Toundra::Lock::ScopedMutex lock(this->m_mutex.m_mutex);
        this->m_idle.erase(this->m_idle.begin(), this->m_idle.end());
        this->m_count = 0;
    }

    for (std::vector<System_Thread::ThreadWorker*>::iterator it = this->m_workers.begin(); it != this->m_workers.end(); ++it) {
        if (*it) {
            delete *it;
        }
    }

    {
        Toundra::Lock::ScopedMutex lock(this->m_mutex.m_mutex);
        this->m_workers.erase(this->m_workers.begin(), this->m_workers.end());
    }
}

System_Thread::ThreadWorker* Toundra::Thread::ThreadPoolRecord::GetWorker(int32_t flags, int32_t stackSize) {
    Toundra::Lock::ScopedMutex lock(this->m_mutex.m_mutex);

    if (!this->m_count) {
        return nullptr;
    }

    if (!this->m_idle.empty()) {
        System_Thread::ThreadWorker* worker = this->m_idle.back();
        this->m_idle.pop_back();

        if (worker) {
            return worker;
        }
    }

    if (this->m_maxWorkers && this->m_workers.size() >= this->m_maxWorkers) {
        return nullptr;
    }

    System_Thread::ThreadWorker* worker = new System_Thread::ThreadWorker();

    if (worker->Start(this, 0, stackSize)) {
        this->m_workers.push_back(worker);
    } else {
        delete worker;
        worker = nullptr;
    }

    return worker;
}

bool System_Thread::CreateDefaultPool() {
    s_defaultPool = new Toundra::Thread::ThreadPoolRecord(1, 0, 0);

    return s_defaultPool != nullptr;
}

bool Toundra::Thread::CreateFromPool(ThreadPoolRecord* pool, uint32_t (*function)(void*), void* param, ThreadRecord** thread, int32_t flags, int32_t stackSize) {
    if (!pool) {
        if (!System_Thread::s_defaultPool && !System_Thread::CreateDefaultPool()) {
            return false;
        }

        pool = System_Thread::s_defaultPool;
    }

    System_Thread::ThreadWorker* worker = pool->GetWorker(flags, stackSize);

    if (!worker) {
        return false;
    }

    Toundra::Lock::EventWaitForever(worker->m_readyEvent.m_event);
    worker->m_task = System_Thread::NewThread(function, param, nullptr);
    worker->m_task->m_state = (flags & 1) == 0;
    worker->m_task->m_worker = worker;
    worker->m_thread->m_worker = worker;
    worker->m_taskFunction = function;
    worker->m_taskParam = param;
    *thread = worker->m_task;

    if (worker->m_task->m_state == Toundra::Thread::THREAD_STATE_RUNNING) {
        Toundra::Lock::EventSet(worker->m_wakeEvent.m_event);
    }

    return true;
}

bool Toundra::Thread::CreateDetachedFromPool(ThreadPoolRecord* pool, uint32_t (*function)(void*), void* param, int32_t flags, int32_t stackSize) {
    ThreadRecord* thread;
    bool result = CreateFromPool(pool, function, param, &thread, flags, stackSize);

    if (result) {
        Close(thread);
    }

    return result;
}

void System_Thread::ShutdownThreadSystem() {
    if (s_mainThread) {
        RunTLSDestructors();
        Toundra::Thread::ThreadRecord* thread = s_mainThread;
        RemoveFromRegistry(thread);
        free(thread);
        s_mainThread = nullptr;
    }

    if (s_defaultPool) {
        delete s_defaultPool;
        s_defaultPool = nullptr;
    }
}
