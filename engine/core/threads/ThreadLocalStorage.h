#pragma once

#include <cstdint>

namespace Toundra {
namespace Thread {

using TLSDestructor = void (*)(void*);

struct TLSSlot {
    uint32_t m_key;
    TLSDestructor m_destructor;
};

template <class T>
class LocalObject {
    public:
    static void Delete(void* ptr);
    static void* New(void* param);

    TLSSlot m_slot;

    operator T&();
};

void* RegisterLocalStorage(TLSSlot* slot, void* (*constructor)(void*), void* param, TLSDestructor destructor);

}
}

namespace System_Thread {

extern Toundra::Thread::TLSSlot* s_slotList[128];
extern uint32_t s_slotListUsed;

bool AllocateLocalStorage(Toundra::Thread::TLSSlot* slot, Toundra::Thread::TLSDestructor destructor);
bool AllocateTLSSlot(Toundra::Thread::TLSSlot* slot, Toundra::Thread::TLSDestructor destructor);
void InternalSetLocalStorage(const Toundra::Thread::TLSSlot* slot, const void* value);
void RunTLSDestructors();

}

template <class T>
void Toundra::Thread::LocalObject<T>::Delete(void* ptr) {
    delete static_cast<T*>(ptr);
}

template <class T>
void* Toundra::Thread::LocalObject<T>::New(void* /*param*/) {
    return new T;
}

template <class T>
Toundra::Thread::LocalObject<T>::operator T&() {
    return *static_cast<T*>(RegisterLocalStorage(&this->m_slot, New, nullptr, Delete));
}
