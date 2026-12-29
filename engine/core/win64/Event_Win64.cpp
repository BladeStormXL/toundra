#include <cstdint>
#include <windows.h>
#include "engine/core/threads/Lock.h"

void Toundra::Lock::EventCreate(Event& event) {
    event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
}

void Toundra::Lock::EventDestroy(Event& event) {
    CloseHandle(event);
}

void Toundra::Lock::EventSet(Event& event) {
    SetEvent(event);
}

void Toundra::Lock::EventWaitForever(Event& event) {
    WaitForSingleObject(event, INFINITE);
}

Toundra::Lock::Event* Toundra::Lock::EventWait(uint32_t timeout, Event& event) {
    return WaitForSingleObject(event, timeout) == WAIT_OBJECT_0 ? &event : nullptr;
}

Toundra::Lock::EventObject::EventObject() {
    this->m_event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
}

Toundra::Lock::EventObject::~EventObject() {
    EventDestroy(this->m_event);
}
