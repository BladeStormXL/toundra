#pragma once

#include <cstddef>
#include <cstdint>
#include "engine/base/Signal.h"
#include "engine/core/files/FileKey.h"
#include "engine/services/Types.h"
#include "engine/storm/stpl.h"
#include "engine/storm/SThread.h"

namespace Casc {

enum class Priority : uint8_t;

}

class CAsyncQueue : public TSLinkedNode<CAsyncQueue> {
    public:
    TSExplicitList<CAsyncObject, &CAsyncObject::link> readList;
    TSExplicitList<CAsyncObject, &CAsyncObject::link> m_staleList;
    int32_t m_frameLimited;
    /// Raised when an object joins one of the lists, and to stop the thread.
    Signal m_work;

    ~CAsyncQueue();
};

class CAsyncThread : public TSLinkedNode<CAsyncThread> {
    public:
    SThread thread;
    CAsyncQueue* queue;
    CAsyncObject* currentObject;
};

class AsyncFile {
    public:
    static int32_t Cancel(CAsyncObject* object, void (*callback)(CAsyncObject*));
    static void EnterQueueLock();
    static void LeaveQueueLock();
};

void AsyncFileReadAddPollHandler(void (*handler)());
void AsyncFileReadAddStatusHandler(int32_t (*handler)());
CAsyncObject* AsyncFileReadAllocObject();
void AsyncFileReadDestroy();
void AsyncFileReadDestroyObject(CAsyncObject* object);
void AsyncFileReadIncreasePriority(CAsyncObject* object);
void AsyncFileReadIngameProgressCallback(void (*startCallback)(), void (*progressCallback)(float, int32_t));
void AsyncFileReadInitialize(uint32_t threadSleep, uint32_t handlerTimeout);
bool AsyncFileReadIsReading();
void AsyncFileReadLinkObject(CAsyncObject* object, int32_t urgent);
void AsyncFileReadObject(CAsyncObject* object, int32_t urgent);
int32_t AsyncFileReadPollHandler(const void* data, void* param);
void AsyncFileReadSetProgressCallback(void (*callback)(float, void*), void* param);
/**
 * Reads a file at once and calls its owner back before it returns. False when its bytes are not on this computer yet: the owner is called
 * once they came, and does without the file until then.
 */
bool AsyncFileReadWait(CAsyncObject* object);
/**
 * Has the bytes of a file come that are not on this computer yet. The object, which nobody reads yet and whose buffer may still be
 * missing, waits for them without a place in the queue. AsyncFileReadObject does the same by itself.
 *
 * @param here  called on the main thread once they came, or could not be had: the read is asked for then
 * @return false when they are here: `here` is not called
 */
bool AsyncFileReadBring(CAsyncObject* object, void (*here)(CAsyncObject* object));
/// Whether an object waits for bytes that are not on this computer yet.
bool AsyncFileReadIsComing(CAsyncObject* object);
/// How many do.
uint32_t AsyncFileReadComingCount();
/// What has come of the bytes that were asked for since nothing was on its way, and how many they are.
struct ComingBytes {
    uint64_t done;
    uint64_t all;
};
ComingBytes AsyncFileReadGetComingBytes();
/// Which bytes come first; Soon without it. For an object that waits for none, nothing.
void AsyncFileReadRank(CAsyncObject* object, Casc::Priority priority);
/**
 * For a userParseCallback that reads another file than its own. False when that one is not on this computer yet: the callback leaves what it
 * was given as it was and returns, and is called again once the file came. True when it is here, could not be had, or nothing knows it.
 */
bool AsyncFileReadHas(FileKey file);
/**
 * Whether the main thread waits for a file, in AsyncFileReadWait or to destroy one that is being read or parsed: a job
 * that can do with less then ends soon, as the file may need its thread. From any thread.
 */
bool AsyncFileReadIsWaiting();
/// Called again and again by a thread that waits for a file another one reads.
void AsyncFileReadSetWaitCallback(void (*callback)());
/**
 * Waits until the disk thread has read one more file, for as long as timeoutMs at most. Returns at once when a read file
 * still waits for its callback.
 */
void AsyncFileReadWaitForRead(uint32_t timeoutMs);
/// Until everything asked for is read, or some of it has to come to this computer first.
void AsyncFileReadWaitAll();
