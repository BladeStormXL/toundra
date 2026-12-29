#pragma once

#include <cstdint>
#include <functional>
#include <set>
#include <vector>
#include <windows.h>
#include "engine/core/threads/Lock.h"
#include "engine/core/memory/AllocSTL.h"
#include "engine/core/threads/ThreadLocalStorage.h"
#include "engine/core/system/Using.h"

namespace System_Thread {

class ThreadWorker;

}

namespace Toundra {
namespace Thread {

class ThreadPoolRecord;

// ThreadRecord::m_state (names inferred). A thread created with flag 1 starts
// SUSPENDED and its entry point waits until the state leaves 0; IsRunning is
// any state >= 0.
enum THREAD_STATE : int32_t {
    THREAD_STATE_FINISHED = -1,
    THREAD_STATE_SUSPENDED = 0,
    THREAD_STATE_RUNNING = 1,
};

struct ThreadRecord {
    HANDLE m_handle;
    uint32_t m_threadId;
    void* m_param;
    uint32_t (*m_function)(void*);
    volatile int32_t m_state; // THREAD_STATE
    Toundra::Lock::Atomic m_refCount;
    uint32_t m_result;
    System_Thread::ThreadWorker* m_worker;
    uint8_t unused_0020[16];
    char m_name[8];
};

class ThreadPoolRecord {
    public:
    uint32_t m_count;
    uint32_t m_maxWorkers;
    Toundra::Lock::RMutex m_mutex;
    std::vector<System_Thread::ThreadWorker*> m_idle;
    std::vector<System_Thread::ThreadWorker*> m_workers;

    ThreadPoolRecord(uint32_t count, uint32_t maxWorkers, int64_t unk);
    ~ThreadPoolRecord();
    System_Thread::ThreadWorker* GetWorker(int32_t flags, int32_t stackSize);
};

bool Close(ThreadRecord* thread);
bool Create(uint32_t (*function)(void*), void* param, ThreadRecord** thread, const char* name, int32_t flags, int32_t stackSize);
bool CreateDetached(uint32_t (*function)(void*), void* param, const char* name);
bool CreateDetachedFromPool(ThreadPoolRecord* pool, uint32_t (*function)(void*), void* param, int32_t flags, int32_t stackSize);
bool CreateFromPool(ThreadPoolRecord* pool, uint32_t (*function)(void*), void* param, ThreadRecord** thread, int32_t flags, int32_t stackSize);
bool IsRunning(ThreadRecord* thread);
bool Sleep(uint32_t milliseconds);
bool WaitForever(ThreadRecord* thread);

}
}

namespace System_Thread {

class ThreadWorker {
    public:
    static uint32_t Executive(void* param);

    Toundra::Thread::ThreadRecord* m_thread;
    Toundra::Thread::ThreadPoolRecord* m_pool;
    Toundra::Lock::EventObject m_wakeEvent;
    Toundra::Lock::EventObject m_readyEvent;
    Toundra::Thread::ThreadRecord* m_task;
    uint32_t (*m_taskFunction)(void*);
    void* m_taskParam;
    int32_t m_priority;
    int32_t m_affinity;

    ThreadWorker();
    ~ThreadWorker();
    bool Start(Toundra::Thread::ThreadPoolRecord* pool, int32_t flags, int32_t stackSize);
};

class UsingThread : public Toundra::Using::Use {
    public:
    UsingThread();
};

class UsingThreadLocalStorage : public Toundra::Using::Use {
    public:
    UsingThreadLocalStorage();
};

extern bool s_initialized;
extern Toundra::Lock::Mutex s_mutex;
extern Toundra::Lock::Mutex s_registryMutex;
extern Toundra::Thread::TLSSlot s_threadRecordTLS;
extern Toundra::Thread::TLSSlot s_stackTraceEntryPointTLS;
extern Toundra::Thread::ThreadRecord* s_mainThread;
extern std::set<Toundra::Thread::ThreadRecord*, std::less<Toundra::Thread::ThreadRecord*>, Toundra::Memory::AllocSTL_raw<Toundra::Thread::ThreadRecord*>>* s_ThreadRegistry;
extern int32_t s_DefaultStackSize;
extern Toundra::Thread::ThreadPoolRecord* s_defaultPool;

void AddToRegistry(Toundra::Thread::ThreadRecord* thread);
bool CreateDefaultPool();
bool GetPriorityLevel(Toundra::Thread::ThreadRecord* thread, int32_t* level);
Toundra::Thread::ThreadRecord* GetThreadRecord();
void InitMainThread();
void InitStackTraceEntryPoint();
void InitThreadSystem();
Toundra::Thread::ThreadRecord* NewThread(uint32_t (*function)(void*), void* param, const char* name);
void RemoveFromRegistry(Toundra::Thread::ThreadRecord* thread);
void RunForeignTLSDestructors();
bool SetPriorityLevel(Toundra::Thread::ThreadRecord* thread, int32_t level);
void SetStackTraceEntryPoint(void* entryPoint);
void ShutdownThreadLocalStorage();
void ShutdownThreadSystem();
uint32_t __stdcall ThreadStarter(void* param);

}
