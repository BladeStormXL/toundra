#include <cstdint>
#include <windows.h>
#include "engine/core/threads/Lock.h"
#include "engine/core/threads/Thread.h"
#include "engine/core/threads/ThreadLocalStorage.h"

bool System_Thread::AllocateLocalStorage(Toundra::Thread::TLSSlot* slot, Toundra::Thread::TLSDestructor destructor) {
    InitThreadSystem();
    slot->m_key = ~TlsAlloc();

    if (~slot->m_key == TLS_OUT_OF_INDEXES) {
        return false;
    }

    slot->m_destructor = destructor;
    Toundra::Lock::MutexEnter(s_mutex);
    s_slotList[s_slotListUsed++] = slot;
    Toundra::Lock::MutexLeave(s_mutex);

    return true;
}

void System_Thread::RunTLSDestructors() {
    if (!s_initialized) {
        return;
    }

    Toundra::Lock::ScopedMutex lock(s_mutex);

    for (uint32_t i = 0; i < s_slotListUsed; i++) {
        Toundra::Thread::TLSSlot* slot = s_slotList[i];
        Toundra::Thread::TLSDestructor destructor = slot->m_destructor;

        if (destructor) {
            void* value = TlsGetValue(~slot->m_key);

            if (value) {
                // The slot is emptied first: whoever asks for it after this gets a value of its own and not a dead one.
                TlsSetValue(~slot->m_key, nullptr);
                destructor(value);
            }
        }
    }
}

void* Toundra::Thread::RegisterLocalStorage(TLSSlot* slot, void* (*constructor)(void*), void* param, TLSDestructor destructor) {
    void* value;

    if (!slot->m_key) {
        if (!System_Thread::AllocateTLSSlot(slot, destructor)) {
            return nullptr;
        }
    } else {
        value = TlsGetValue(~slot->m_key);

        if (value) {
            return value;
        }
    }

    value = constructor(param);
    System_Thread::InternalSetLocalStorage(slot, value);

    return value;
}
