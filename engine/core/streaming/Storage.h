#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <string>

namespace Toundra {
namespace File {
using INODE = int32_t;
struct Filesystem;
struct StreamRecord;
}
}

namespace Toundra {
namespace Streaming {
struct LoadRange;
struct StorageEntry;
struct WriteRequest;
}
}

namespace Toundra {
namespace Storage {

class StorageEntryRef {
    public:
    Toundra::Streaming::StorageEntry* m_entry;

    StorageEntryRef(Toundra::Streaming::StorageEntry* entry);
};

class PartialFile {
    public:
    static Toundra::Streaming::StorageEntry* CreateShared(const std::string& key, const char* path, int64_t size, const char* version, int32_t flags);
    static bool ParseFile(Toundra::File::Filesystem* fs, Toundra::File::StreamRecord* file);
    static bool RebuildHeader(Toundra::File::Filesystem* fs, Toundra::File::StreamRecord* file);
};

extern int32_t s_variantIndex;
extern char s_variantName[260];
extern std::map<std::string, Toundra::Streaming::StorageEntry>* s_storage;
extern Toundra::File::StreamRecord* s_storageFile;
extern bool s_storageReady;
extern bool s_storageDirty;
extern volatile bool s_storageStop;
extern volatile bool s_storageStopped;
extern bool s_usePartFiles;
extern int32_t s_blockSize;
extern std::string s_storagePath;
extern std::deque<Toundra::Streaming::WriteRequest> s_writeQueue;

Toundra::Streaming::StorageEntry* Acquire(Toundra::File::Filesystem* fs, const std::string& key, const char* path, int64_t size, const char* version, int32_t flags);
void BuildVariantFileName(char* dest, uint32_t size, const char* name, const char* extension);
int32_t BuildRanges(Toundra::Streaming::StorageEntry* entry, int64_t offset, int32_t size, Toundra::Streaming::LoadRange* ranges);
int32_t BuildRangesFromStore(Toundra::Streaming::StorageEntry* entry, int64_t offset, int32_t size, Toundra::Streaming::LoadRange* ranges);
int32_t BuildRangesWithHeader(Toundra::Streaming::StorageEntry* entry, int64_t offset, int32_t size, Toundra::Streaming::LoadRange* ranges);
bool Close(Toundra::File::Filesystem* fs, Toundra::File::StreamRecord* file, Toundra::Streaming::StorageEntry* entry);
int32_t CountRanges(Toundra::Streaming::StorageEntry* entry, int64_t offset, int64_t size);
bool FlushFile(Toundra::File::Filesystem* fs, Toundra::File::StreamRecord* file);
int32_t GetBlockLength(Toundra::Streaming::StorageEntry* entry, int32_t block);
int64_t GetNextHeaderOffset();
Toundra::Streaming::LoadRange* GetRange(Toundra::Streaming::StorageEntry* entry, int64_t offset, int32_t size, int32_t* count, bool lock);
bool Initialize();
bool Initialize(const char* path, bool required);
bool IsComplete(Toundra::Streaming::StorageEntry* entry);
bool QueueWrite(Toundra::File::Filesystem* fs, Toundra::File::StreamRecord* file, uint8_t* data, int64_t offset, int32_t size, bool owned);
bool ReadAt(Toundra::File::Filesystem* fs, Toundra::File::StreamRecord* file, void* buffer, int64_t offset, int32_t size);
bool ReadLocal(Toundra::File::Filesystem* fs, Toundra::File::StreamRecord* file, Toundra::Streaming::StorageEntry* entry, uint8_t* buffer, int64_t offset, int32_t size);
bool ReadStorageFile(const uint8_t* data, int32_t size);
bool Remove(const std::string& path);
bool RequestRange(Toundra::Streaming::StorageEntry* entry, int64_t offset, int32_t size, int32_t state);
void Shutdown();
void SetRangeAs(Toundra::Streaming::StorageEntry* entry, int64_t offset, int32_t size, int32_t state);
uint32_t StorageThread(void* param);
bool WriteAt(Toundra::File::StreamRecord* file, const void* buffer, int64_t offset, int32_t size);
bool WriteBlock(Toundra::Streaming::WriteRequest* request);
bool WriteIndex();
bool WriteIndexEntry(Toundra::Streaming::StorageEntry* entry, int32_t block, bool header);
bool WritePartBlockInfo(Toundra::Streaming::StorageEntry* entry, Toundra::File::StreamRecord* file, int32_t block);

}
}
