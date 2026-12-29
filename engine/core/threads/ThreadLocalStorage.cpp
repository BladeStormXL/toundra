#include <cstdint>
#include <windows.h>
#include "engine/core/threads/Lock.h"
#include "engine/core/threads/Thread.h"
#include "engine/core/threads/ThreadLocalStorage.h"

static System_Thread::UsingThreadLocalStorage s_usingThreadLocalStorage;

Toundra::Thread::TLSSlot* System_Thread::s_slotList[128];

uint32_t System_Thread::s_slotListUsed;

System_Thread::UsingThreadLocalStorage::UsingThreadLocalStorage() : Toundra::Using::Use("Toundra::ThreadLocalStorage") {
    System_Using::Intern(this->m_name)->shutdownproc = System_Thread::ShutdownThreadLocalStorage;
}
