#include <windows.h>
#include "engine/core/threads/Lock.h"

void Toundra::Lock::MutexCreate(Mutex& mutex) {
    InitializeCriticalSection(&mutex);
}

void Toundra::Lock::MutexEnter(Mutex& mutex) {
    EnterCriticalSection(&mutex);
}

void Toundra::Lock::MutexLeave(Mutex& mutex) {
    LeaveCriticalSection(&mutex);
}

void Toundra::Lock::MutexDestroy(Mutex& mutex) {
    DeleteCriticalSection(&mutex);
    mutex.DebugInfo = nullptr;
}

Toundra::Lock::ScopedMutex::ScopedMutex(Mutex& mutex) {
    this->m_mutex = &mutex;
    MutexEnter(mutex);
}

Toundra::Lock::ScopedMutex::~ScopedMutex() {
    MutexLeave(*this->m_mutex);
}

Toundra::Lock::RMutex::RMutex() {
    MutexCreate(this->m_mutex);
}

Toundra::Lock::RMutex::~RMutex() {
    MutexDestroy(this->m_mutex);
}
