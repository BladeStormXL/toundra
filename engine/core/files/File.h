#pragma once

#include "engine/core/system/Using.h"
#include <cstdint>
#include <windows.h>
#include "engine/core/debug/ErrorStack.h"
#include "engine/core/files/Filestack.h"
#include "engine/core/files/Types.h"
#include "engine/core/threads/Lock.h"
#include "engine/core/threads/ThreadLocalStorage.h"

#undef CreateDirectory
#undef GetFreeSpace
#undef RemoveDirectory

namespace Toundra {
namespace File {

void AddToLastErrorStack(int32_t errCode, const char* errStr, int32_t category);
bool Close(StreamRecord* file);
bool Copy(const char* src, const char* dst, bool overwrite);
bool CreateDirectory(const char* path, bool recursive);
bool Delete(const char* path);
int32_t Exists(const char* path);
FileInfo* GetFileInfo(StreamRecord* file);
bool GetFileInfo(const char* path, FileInfo* info);
bool GetFileInfo(StreamRecord* file, FileInfo* info);
bool GetFileInfo(Filesystem* fs, const char* path, FileInfo* info);
Toundra::Debug::ErrorStackRecord* GetLastErrorStack();
bool GetPos(StreamRecord* file, int64_t* offset);
int32_t GetRootChars(const char* path);
bool GetWorkingDirectory(char* buffer, int32_t buffersize);
bool IsAbsolutePath(const char* path);
bool IsDirectory(const char* path);
bool IsFile(const char* path);
bool MakeAbsolutePath(const char* rel, char* result, int32_t resultsize, bool canonicalize);
bool Move(const char* src, const char* dst);
bool Open(const char* filename, int32_t flags, StreamRecord*& file);
bool ProcessDirFast(const char* path, void* cookie, ProcessDirCallback callback, bool treatSymlinksAsFiles);
bool Read(StreamRecord* file, void* data, int32_t* count);
bool Read(StreamRecord* file, void* data, int64_t offset, int32_t* count);
bool Read(Filesystem* fs, StreamRecord* file, void* data, int64_t offset, int32_t* count);
bool RemoveDirectory(const char* path);
bool RemoveDirectoryAndContents(const char* path, bool removeReadOnly);
bool SetAttributes(const char* path, int32_t attributes);
bool SetEOF(StreamRecord* file, int64_t offset, int32_t whence);
void SetLastError(int32_t errorCode);
void SetLastErrorStack(Toundra::Debug::ErrorStackRecord* stack);
bool SetPos(StreamRecord* file, int64_t offset, int32_t whence);
bool SetWorkingDirectory(const char* path);
bool SimpleGlob(const char* name, const char* pattern);
bool Write(StreamRecord* file, const void* data, int32_t* count);
bool Write(StreamRecord* file, const void* data, int64_t offset, int32_t* count);

}
}

namespace Toundra {
namespace File {
namespace RemoveDirectoryAndContents_Internal {

struct State {
    bool m_success;
    bool m_removeReadOnly;

    bool Remove(const char* path, bool removeReadOnly);
};

bool Callback(const ProcessDirParms& parms);

}
}
}

namespace System_File {

class UsingFile : public Toundra::Using::Use {
    public:
    UsingFile();
};

struct FileError {
    int32_t m_lastError;
    uint32_t unused_0004;
    Toundra::Debug::ErrorStackRecord* m_errorStack;

    FileError();
    ~FileError();
};

using IOFunc = bool (*)(Toundra::File::StreamRecord* file, void* buffer, OVERLAPPED* overlapped, int32_t* count);

extern Toundra::Thread::LocalObject<FileError> s_error;
extern const Toundra::File::FileInfo s_noinfo;
extern IOFunc read_func;
extern IOFunc write_func;
extern bool s_read_init;
extern bool s_write_init;
extern Toundra::Lock::Atomic s_readInitCount;
extern Toundra::Lock::Atomic s_writeInitCount;
extern Toundra::Lock::Mutex s_ioMutex;
extern Toundra::Lock::Mutex* s_ioLock;

bool Close(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool Copy(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
void detect_io_mode();
bool Create(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool CreateDirectory(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool Delete(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool Exists(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool Flush(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
int32_t FromNativeAttributes(int32_t attributes);
void FromNativeName(char* buffer, uint32_t buffersize, const char* str);
bool GetFileInfo(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
void GetFileInfoByFile(Toundra::File::StreamRecord* file);
bool GetFreeSpace(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool GetPos(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool GetRootChars(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool GetWorkingDirectory(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool IsAbsolutePath(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool IsReadOnly(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool LoadFile(Toundra::File::StreamRecord* file, void** data, uint32_t* bytes);
bool LoadFile(const char* filename, void** data, uint32_t* bytes, int32_t flags);
bool MakeAbsolutePath(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool Move(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool Open(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool ProcessDirFast(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool Read(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool read_first(Toundra::File::StreamRecord* file, void* buffer, OVERLAPPED* overlapped, int32_t* count);
bool read_locked(Toundra::File::StreamRecord* file, void* buffer, OVERLAPPED* overlapped, int32_t* count);
bool read_overlapped(Toundra::File::StreamRecord* file, void* buffer, OVERLAPPED* overlapped, int32_t* count);
bool ReadP(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool RemoveDirectory(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool SetAttributes(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool SetCacheMode(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool SetEOF(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool SetPos(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool SetWorkingDirectory(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool ToCreateFlags(uint32_t flags, DWORD* sharemode, DWORD* desiredaccess, DWORD* creationdisposition, DWORD* flagsandattributes);
int32_t ToNativeAttributes(int32_t attributes);
void Shutdown();
bool Shutdown(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool Write(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
bool write_first(Toundra::File::StreamRecord* file, void* buffer, OVERLAPPED* overlapped, int32_t* count);
bool write_locked(Toundra::File::StreamRecord* file, void* buffer, OVERLAPPED* overlapped, int32_t* count);
bool write_overlapped(Toundra::File::StreamRecord* file, void* buffer, OVERLAPPED* overlapped, int32_t* count);
bool WriteP(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);

}

namespace System_File {
namespace Stacked {

extern Toundra::File::Filesystem* s_manager;
extern Toundra::File::Filesystem s_initstack;
extern Toundra::File::Filesystem s_nullstack;
extern Toundra::File::Filesystem s_basestack;
extern Toundra::File::Filesystem s_throttlestack;
extern int64_t s_throttleRate;
extern int64_t s_throttleDebt;
extern int32_t s_throttleDelay;

bool file_init(Toundra::File::Filesystem* fs, FileParms* parms);
void HoistAll();
bool PassThrough(Toundra::File::Filesystem* fs, FileParms* parms);
bool stream_read(Toundra::File::Filesystem* fs, FileParms* parms);
void Throttle(int64_t bytes, int64_t elapsed);
bool throttle_read(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_cd(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_close(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_copy(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_create(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_cwd(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_dirwalk(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_exists(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_flush(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_getfileinfo(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_getfreespace(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_getpos(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_getrootchars(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_isabspath(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_isreadonly(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_makeabspath(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_mkdir(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_move(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_open(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_read(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_readp(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_rmdir(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_setcachemode(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_seteof(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_setfileinfo(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_setpos(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_shutdown(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_unlink(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_write(Toundra::File::Filesystem* fs, FileParms* parms);
bool null_writep(Toundra::File::Filesystem* fs, FileParms* parms);

}
}
