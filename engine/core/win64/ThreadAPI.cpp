#include <cstdint>
#include <cstdlib>
#include <windows.h>
#include "engine/core/threads/Thread.h"

bool Toundra::Thread::Close(ThreadRecord* thread) {
    if (thread->m_refCount.Decrement() > 0) {
        return true;
    }

    if (thread->m_handle) {
        CloseHandle(thread->m_handle);
        thread->m_handle = nullptr;
    }

    System_Thread::RemoveFromRegistry(thread);
    free(thread);

    return true;
}

bool Toundra::Thread::WaitForever(ThreadRecord* thread) {
    if (thread->m_state < 0) {
        return true;
    }

    System_Thread::ThreadWorker* worker = thread->m_worker;

    if (worker && thread != worker->m_thread) {
        if (thread == worker->m_task) {
            Toundra::Lock::EventWaitForever(worker->m_readyEvent.m_event);
            Toundra::Lock::EventSet(worker->m_readyEvent.m_event);
        }

        return true;
    }

    return WaitForSingleObject(thread->m_handle, INFINITE) == WAIT_OBJECT_0;
}
