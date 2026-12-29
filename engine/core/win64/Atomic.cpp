#include <cstdint>
#include <windows.h>
#include "engine/core/threads/Lock.h"

int32_t Toundra::Lock::Atomic::Increment() {
    return InterlockedIncrement(reinterpret_cast<volatile LONG*>(&this->m_value));
}

int32_t Toundra::Lock::Atomic::Decrement() {
    return InterlockedDecrement(reinterpret_cast<volatile LONG*>(&this->m_value));
}
