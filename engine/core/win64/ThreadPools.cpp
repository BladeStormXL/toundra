#include <cstdint>
#include <cstdlib>
#include <windows.h>
#include "engine/core/threads/Lock.h"
#include "engine/core/threads/Thread.h"
#include "engine/core/threads/ThreadLocalStorage.h"

System_Thread::ThreadWorker::~ThreadWorker() {
    Toundra::Lock::EventSet(this->m_wakeEvent.m_event);
    Toundra::Lock::EventWaitForever(this->m_readyEvent.m_event);

    if (this->m_thread) {
        Toundra::Lock::EventSet(this->m_wakeEvent.m_event);
        WaitForSingleObject(this->m_thread->m_handle, INFINITE);
        Toundra::Thread::Close(this->m_thread);
        this->m_thread = nullptr;
    }
}

uint32_t System_Thread::ThreadWorker::Executive(void* param) {
    ThreadWorker* worker = static_cast<ThreadWorker*>(param);

    Toundra::Lock::EventSet(worker->m_readyEvent.m_event);
    Toundra::Lock::EventWaitForever(worker->m_wakeEvent.m_event);

    while (worker->m_taskFunction) {
        worker->m_task->m_state = Toundra::Thread::THREAD_STATE_RUNNING;
        worker->m_task->m_result = worker->m_taskFunction(worker->m_taskParam);

        if (worker->m_thread) {
            SetPriorityLevel(worker->m_thread, worker->m_priority);
        }

        if (worker->m_thread) {
            // A task may have tied the thread to some processors: the next one starts with all those of the process.
            // A process that spans processor groups has no single mask, and its threads are left where they are.
            DWORD_PTR processMask = 0;
            DWORD_PTR systemMask = 0;

            if (GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask) && processMask) {
                SetThreadAffinityMask(worker->m_thread->m_handle, processMask);
            }
        }

        worker->m_task->m_state = Toundra::Thread::THREAD_STATE_FINISHED;
        Toundra::Thread::Close(worker->m_task);
        worker->m_task = nullptr;
        worker->m_taskFunction = nullptr;
        worker->m_taskParam = nullptr;

        {
            Toundra::Lock::ScopedMutex lock(worker->m_pool->m_mutex.m_mutex);
            worker->m_pool->m_idle.push_back(worker);
        }

        Toundra::Lock::EventSet(worker->m_readyEvent.m_event);
        Toundra::Lock::EventWaitForever(worker->m_wakeEvent.m_event);
    }

    Toundra::Lock::EventSet(worker->m_readyEvent.m_event);

    return 0;
}

bool System_Thread::ThreadWorker::Start(Toundra::Thread::ThreadPoolRecord* pool, int32_t flags, int32_t stackSize) {
    if (!Toundra::Thread::Create(Executive, this, &this->m_thread, "Blizzard Thread Pool Worker", flags, stackSize)) {
        return false;
    }

    if (this->m_thread) {
        GetPriorityLevel(this->m_thread, &this->m_priority);
    }

    this->m_pool = pool;

    return true;
}
