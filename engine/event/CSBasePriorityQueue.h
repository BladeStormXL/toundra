#pragma once

#include <cstddef>
#include <cstdint>
#include "engine/storm/stpl.h"

class CSBasePriority;

// An element of a queue and its priority, which is one of its members.
struct PriorityQueueEntry {
    void* m_val;
    CSBasePriority* m_priority;
};

class CSBasePriorityQueue : public TSGrowableArray<PriorityQueueEntry> {
    public:
    ~CSBasePriorityQueue();
    void Enqueue(const PriorityQueueEntry& entry);
    void Remove(uint32_t index);

    private:
    void Place(uint32_t index, const PriorityQueueEntry& entry);
};

class CSBasePriority {
    public:
    CSBasePriorityQueue* m_queue;
    uint32_t m_index;

    CSBasePriority();
    ~CSBasePriority();
    virtual int32_t Compare(CSBasePriority* a) const = 0;
};

// priority: the member of T that holds its priority, &T::m_priority.
template <class T, auto priority>
class TSPriorityQueue : public CSBasePriorityQueue {
    public:
    void Enqueue(T* val);
    T* Dequeue();
    T* Head();
};

template <class T>
class TSTimerPriority : public CSBasePriority {
    public:
    T m_val;

    TSTimerPriority();
    int32_t Compare(CSBasePriority* a) const override;
    void SetVal(const T& val);
};

inline CSBasePriority::CSBasePriority() {
    this->m_queue = nullptr;
    this->m_index = 0;
}

inline CSBasePriority::~CSBasePriority() {
    if (this->m_queue) {
        this->m_queue->Remove(this->m_index);
    }
}

template <class T, auto priority>
void TSPriorityQueue<T, priority>::Enqueue(T* val) {
    CSBasePriorityQueue::Enqueue({ val, &(val->*priority) });
}

template <class T, auto priority>
T* TSPriorityQueue<T, priority>::Dequeue() {
    if (!this->Count()) {
        return nullptr;
    }

    T* ptr = static_cast<T*>(this->m_data[0].m_val);
    this->Remove(0);

    return ptr;
}

template <class T, auto priority>
T* TSPriorityQueue<T, priority>::Head() {
    return this->Count() ? static_cast<T*>(this->m_data[0].m_val) : nullptr;
}

template <class T>
TSTimerPriority<T>::TSTimerPriority() : m_val(0) {
}

template <class T>
int32_t TSTimerPriority<T>::Compare(CSBasePriority* a) const {
    return static_cast<int32_t>(this->m_val - static_cast<TSTimerPriority<T>*>(a)->m_val) <= 0;
}

template <class T>
void TSTimerPriority<T>::SetVal(const T& val) {
    if (val == this->m_val) {
        return;
    }

    CSBasePriorityQueue* queue = this->m_queue;
    this->m_val = val;

    if (queue) {
        const PriorityQueueEntry entry = queue->m_data[this->m_index];
        queue->Remove(this->m_index);
        queue->Enqueue(entry);
    }
}
