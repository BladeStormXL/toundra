#include <cstdint>
#include "engine/core/memory/MemoryStorm.h"
#include "engine/storm/storm.h"
#include "engine/core/system/Using.h"

static System_Memory::UsingMemory s_usingMemory;

void* Toundra::Memory::Allocate(uint32_t bytes) {
    return SMemAlloc(bytes, __FILE__, __LINE__, 0);
}

void* operator new(size_t bytes, uint32_t flags, const char* fileName, int32_t lineNumber) {
    return SMemAlloc(static_cast<uint32_t>(bytes), fileName, lineNumber, (flags & 1) ? SMEM_FLAG_ZEROMEMORY : 0);
}

void operator delete(void* ptr, uint32_t flags, const char* fileName, int32_t lineNumber) {
    if (ptr) {
        SMemFree(ptr, fileName, lineNumber, (flags & 1) ? SMEM_FLAG_ZEROMEMORY : 0);
    }
}

void* Toundra::Memory::Allocate(uint32_t bytes, uint32_t flags, const char* fileName, int32_t lineNumber) {
    return SMemAlloc(bytes, fileName, lineNumber, (flags & 1) ? SMEM_FLAG_ZEROMEMORY : 0);
}

void Toundra::Memory::Free(void* ptr) {
    SMemFree(ptr, __FILE__, __LINE__, 0);
}

void Toundra::Memory::Free(void* ptr, uint32_t flags, const char* fileName, int32_t lineNumber) {
    SMemFree(ptr, fileName, lineNumber, (flags & 1) ? SMEM_FLAG_ZEROMEMORY : 0);
}

void System_Memory::ShutdownProc() {
}

System_Memory::UsingMemory::UsingMemory() {
    Toundra::Using::StartUsing("Toundra::Memory");
    System_Using::Intern("Toundra::Memory")->shutdownproc = System_Memory::ShutdownProc;
}

System_Memory::UsingMemory::~UsingMemory() {
    Toundra::Using::StopUsing("Toundra::Memory");
}
