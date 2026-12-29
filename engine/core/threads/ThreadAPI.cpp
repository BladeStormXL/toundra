#include <cstdint>
#include <cstdlib>
#include <windows.h>
#include "engine/core/threads/Thread.h"

static System_Thread::UsingThread s_usingThread;

bool Toundra::Thread::CreateDetached(uint32_t (*function)(void*), void* param, const char* name) {
    ThreadRecord* thread;
    bool result = Create(function, param, &thread, name, 0, 0);

    if (result) {
        Close(thread);
    }

    return result;
}

System_Thread::UsingThread::UsingThread() : Toundra::Using::Use("Toundra::Thread") {
    System_Using::Intern(this->m_name)->shutdownproc = System_Thread::ShutdownThreadSystem;
    Toundra::Using::DependsOn("Toundra::Thread", "Toundra::Memory");
    Toundra::Using::DependsOn("Toundra::ThreadLocalStorage", "Toundra::Thread");
    System_Thread::InitThreadSystem();
}
