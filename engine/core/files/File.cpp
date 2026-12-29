#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <windows.h>
#include "engine/core/streaming/Streaming.h"
#include "engine/core/debug/ErrorStack.h"
#include "engine/core/files/File.h"
#include "engine/core/memory/MemoryStorm.h"
#include "engine/core/text/Path.h"
#include "engine/core/text/String.h"
#include "engine/core/system/Time.h"
#include "engine/core/threads/ThreadLocalStorage.h"

static System_File::UsingFile s_usingFile;

Toundra::File::Filesystem System_File::Stacked::s_initstack = {
    &System_File::Stacked::s_initstack,
    nullptr,
    {
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init,
        System_File::Stacked::file_init
    }
};

Toundra::File::Filesystem* System_File::Stacked::s_manager = &System_File::Stacked::s_initstack;

Toundra::File::Filesystem System_File::Stacked::s_nullstack = {
    &System_File::Stacked::s_nullstack,
    nullptr,
    {
        System_File::Stacked::null_cd,
        System_File::Stacked::null_close,
        System_File::Stacked::null_create,
        System_File::Stacked::null_cwd,
        System_File::Stacked::null_dirwalk,
        System_File::Stacked::null_exists,
        System_File::Stacked::null_flush,
        System_File::Stacked::null_getfileinfo,
        System_File::Stacked::null_getfreespace,
        System_File::Stacked::null_getpos,
        System_File::Stacked::null_getrootchars,
        System_File::Stacked::null_isabspath,
        System_File::Stacked::null_isreadonly,
        System_File::Stacked::null_makeabspath,
        System_File::Stacked::null_mkdir,
        System_File::Stacked::null_move,
        System_File::Stacked::null_copy,
        System_File::Stacked::null_open,
        System_File::Stacked::null_read,
        System_File::Stacked::null_readp,
        System_File::Stacked::null_rmdir,
        System_File::Stacked::null_setcachemode,
        System_File::Stacked::null_seteof,
        System_File::Stacked::null_setfileinfo,
        System_File::Stacked::null_setpos,
        System_File::Stacked::null_unlink,
        System_File::Stacked::null_write,
        System_File::Stacked::null_writep,
        System_File::Stacked::null_shutdown
    }
};

Toundra::File::Filesystem System_File::Stacked::s_basestack = {
    &System_File::Stacked::s_basestack,
    nullptr,
    {
        System_File::SetWorkingDirectory,
        System_File::Close,
        System_File::Create,
        System_File::GetWorkingDirectory,
        System_File::ProcessDirFast,
        System_File::Exists,
        System_File::Flush,
        System_File::GetFileInfo,
        System_File::GetFreeSpace,
        System_File::GetPos,
        System_File::GetRootChars,
        System_File::IsAbsolutePath,
        System_File::IsReadOnly,
        System_File::MakeAbsolutePath,
        System_File::CreateDirectory,
        System_File::Move,
        System_File::Copy,
        System_File::Open,
        System_File::Read,
        System_File::ReadP,
        System_File::RemoveDirectory,
        System_File::SetCacheMode,
        System_File::SetEOF,
        System_File::SetAttributes,
        System_File::SetPos,
        System_File::Delete,
        System_File::Write,
        System_File::WriteP,
        System_File::Shutdown
    }
};

const Toundra::File::FileInfo System_File::s_noinfo = { nullptr, 0, -1 };

Toundra::Thread::LocalObject<System_File::FileError> System_File::s_error;

int64_t System_File::Stacked::s_throttleRate = 56888;

int64_t System_File::Stacked::s_throttleDebt;

int32_t System_File::Stacked::s_throttleDelay;

Toundra::File::Filesystem System_File::Stacked::s_throttlestack = {
    &System_File::Stacked::s_throttlestack,
    nullptr,
    {
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::throttle_read,
        System_File::Stacked::throttle_read,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::null_shutdown
    }
};

bool System_File::Stacked::null_cd(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_close(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_create(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_cwd(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_dirwalk(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_exists(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_flush(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_getfileinfo(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_getfreespace(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_getpos(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_getrootchars(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_isabspath(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_isreadonly(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_makeabspath(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_mkdir(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_move(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_copy(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_open(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_read(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_readp(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_rmdir(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_setcachemode(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_seteof(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_setfileinfo(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_setpos(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_unlink(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_write(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_writep(Toundra::File::Filesystem* fs, FileParms* parms) {
    return false;
}

bool System_File::Stacked::null_shutdown(Toundra::File::Filesystem* fs, FileParms* parms) {
    return true;
}

bool System_File::Shutdown(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms) {
    return true;
}

System_File::FileError::FileError() {
    this->m_errorStack = nullptr;
    this->m_lastError = 0;
    this->unused_0004 = 0;
}

System_File::FileError::~FileError() {
    Toundra::Debug::FreeErrorStack(this->m_errorStack);
    this->m_errorStack = nullptr;
}

bool Toundra::File::Close(StreamRecord* file) {
    System_File::Stacked::FileParms parms;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_close);
    parms.m_stream = file;

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    return System_File::Stacked::s_manager->m_verbs.m_close(System_File::Stacked::s_manager, &parms);
}

bool Toundra::File::Delete(const char* path) {
    System_File::Stacked::FileParms parms;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_unlink);
    parms.m_path = const_cast<char*>(path);

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    return System_File::Stacked::s_manager->m_verbs.m_unlink(System_File::Stacked::s_manager, &parms);
}

int32_t Toundra::File::Exists(const char* path) {
    System_File::Stacked::FileParms parms;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_exists);
    parms.m_path = const_cast<char*>(path);
    parms.m_info = &parms.m_info2;

    if (path && System_File::Stacked::s_manager && System_File::Stacked::s_manager->m_verbs.m_exists(System_File::Stacked::s_manager, &parms)) {
        return parms.m_info->m_existence;
    }

    return 0;
}

bool Toundra::File::GetFileInfo(const char* path, FileInfo* info) {
    System_File::Stacked::FileParms parms;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_getfileinfo);
    parms.m_path = const_cast<char*>(path);
    parms.m_stream = nullptr;
    parms.m_has.m_all = 0;
    parms.m_want.m_all = 0xFFFFFFFF;
    parms.m_info = &parms.m_info2;

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    bool result = System_File::Stacked::s_manager->m_verbs.m_getfileinfo(System_File::Stacked::s_manager, &parms);

    if (result) {
        *info = *parms.m_info;
    }

    return result;
}

Toundra::File::FileInfo* Toundra::File::GetFileInfo(StreamRecord* file) {
    System_File::Stacked::FileParms parms;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_getfileinfo);
    parms.m_path = nullptr;
    parms.m_stream = file;
    parms.m_has.m_all = 0;
    parms.m_want.m_all = 0xFFFFFFFF;
    parms.m_info = nullptr;

    if (System_File::Stacked::s_manager && System_File::Stacked::s_manager->m_verbs.m_getfileinfo(System_File::Stacked::s_manager, &parms)) {
        return parms.m_info;
    }

    return const_cast<FileInfo*>(&System_File::s_noinfo);
}

bool Toundra::File::GetFileInfo(StreamRecord* file, FileInfo* info) {
    System_File::Stacked::FileParms parms;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_getfileinfo);
    parms.m_path = nullptr;
    parms.m_stream = file;
    parms.m_info = nullptr;

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    bool result = System_File::Stacked::s_manager->m_verbs.m_getfileinfo(System_File::Stacked::s_manager, &parms);

    if (result) {
        *info = *parms.m_info;
    }

    return result;
}

bool Toundra::File::GetFileInfo(Filesystem* fs, const char* path, FileInfo* info) {
    System_File::Stacked::FileParms parms;
    parms.m_path = const_cast<char*>(path);
    parms.m_verb = offsetof(Filesystem, m_verbs.m_getfileinfo);
    parms.m_stream = nullptr;
    parms.m_has.m_all = 0;
    parms.m_want.m_all = 0xFFFFFFFF;
    parms.m_info = &parms.m_info2;

    if (!fs) {
        return false;
    }

    bool result = fs->m_verbs.m_getfileinfo(fs, &parms);

    if (result) {
        *info = *parms.m_info;
    }

    return result;
}

bool Toundra::File::GetPos(StreamRecord* file, int64_t* offset) {
    System_File::Stacked::FileParms parms;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_getpos);
    parms.m_stream = file;
    parms.m_pos = 0;
    parms.m_posMode = 1;

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    bool result = System_File::Stacked::s_manager->m_verbs.m_getpos(System_File::Stacked::s_manager, &parms);

    if (result) {
        *offset = parms.m_pos;
    }

    return result;
}

int32_t Toundra::File::GetRootChars(const char* path) {
    System_File::Stacked::FileParms parms;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_getrootchars);
    parms.m_path = const_cast<char*>(path);
    parms.m_pos = 0;

    bool result = System_File::Stacked::s_manager ? System_File::Stacked::s_manager->m_verbs.m_getrootchars(System_File::Stacked::s_manager, &parms) : false;

    return result ? static_cast<int32_t>(parms.m_pos) : 0;
}

bool Toundra::File::GetWorkingDirectory(char* buffer, int32_t buffersize) {
    System_File::Stacked::FileParms parms;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_cwd);
    parms.m_cwdbuf = buffer;
    parms.m_cwdbuflen = buffersize;
    *buffer = '\0';

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    return System_File::Stacked::s_manager->m_verbs.m_cwd(System_File::Stacked::s_manager, &parms);
}

bool Toundra::File::IsAbsolutePath(const char* path) {
    System_File::Stacked::FileParms parms;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_isabspath);
    parms.m_path = const_cast<char*>(path);

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    return System_File::Stacked::s_manager->m_verbs.m_isabspath(System_File::Stacked::s_manager, &parms);
}

bool Toundra::File::MakeAbsolutePath(const char* rel, char* result, int32_t resultsize, bool canonicalize) {
    System_File::Stacked::FileParms parms;
    parms.m_path = const_cast<char*>(rel);
    parms.m_cwdbuf = result;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_makeabspath);
    parms.m_cwdbuflen = resultsize;
    parms.m_makeCanonical = canonicalize;

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    return System_File::Stacked::s_manager->m_verbs.m_makeabspath(System_File::Stacked::s_manager, &parms);
}

bool Toundra::File::Move(const char* src, const char* dst) {
    System_File::Stacked::FileParms parms;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_move);
    parms.m_path = const_cast<char*>(src);
    parms.m_newpath = const_cast<char*>(dst);

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    return System_File::Stacked::s_manager->m_verbs.m_move(System_File::Stacked::s_manager, &parms);
}

bool Toundra::File::Copy(const char* src, const char* dst, bool overwrite) {
    System_File::Stacked::FileParms parms;
    parms.m_path = const_cast<char*>(src);
    parms.m_verb = offsetof(Filesystem, m_verbs.m_copy);
    parms.m_newpath = const_cast<char*>(dst);
    parms.m_overwrite = overwrite;

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    return System_File::Stacked::s_manager->m_verbs.m_copy(System_File::Stacked::s_manager, &parms);
}

bool Toundra::File::Open(const char* filename, int32_t flags, StreamRecord*& file) {
    System_File::Stacked::FileParms parms;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_open);
    parms.m_stream = nullptr;
    parms.m_path = const_cast<char*>(filename);
    parms.m_mode = flags;

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    bool result = System_File::Stacked::s_manager->m_verbs.m_open(System_File::Stacked::s_manager, &parms);

    if (result) {
        file = parms.m_stream;
    }

    return result;
}

bool Toundra::File::ProcessDirFast(const char* path, void* cookie, ProcessDirCallback callback, bool treatSymlinksAsFiles) {
    System_File::Stacked::FileParms parms;
    parms.m_cookie = cookie;
    parms.m_path = const_cast<char*>(path);
    parms.m_verb = offsetof(Filesystem, m_verbs.m_dirwalk);
    parms.m_dircallback = callback;
    parms.m_sorted = false;
    parms.m_mode = treatSymlinksAsFiles;

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    return System_File::Stacked::s_manager->m_verbs.m_dirwalk(System_File::Stacked::s_manager, &parms);
}

bool Toundra::File::Read(StreamRecord* file, void* data, int32_t* count) {
    System_File::Stacked::FileParms parms;
    parms.m_stream = file;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_read);
    parms.m_buffer = data;
    parms.m_amount = *count;
    *count = 0;

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    bool result = System_File::Stacked::s_manager->m_verbs.m_read(System_File::Stacked::s_manager, &parms);

    if (result) {
        *count = parms.m_amount;
    }

    return result;
}

bool Toundra::File::Read(StreamRecord* file, void* data, int64_t offset, int32_t* count) {
    System_File::Stacked::FileParms parms;
    parms.m_stream = file;
    parms.m_buffer = data;
    parms.m_pos = offset;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_readp);
    parms.m_amount = *count;
    *count = 0;

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    bool result = System_File::Stacked::s_manager->m_verbs.m_readp(System_File::Stacked::s_manager, &parms);

    if (result) {
        *count = parms.m_amount;
    }

    return result;
}

bool Toundra::File::Read(Filesystem* fs, StreamRecord* file, void* data, int64_t offset, int32_t* count) {
    System_File::Stacked::FileParms parms;
    parms.m_stream = file;
    parms.m_buffer = data;
    parms.m_pos = offset;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_readp);
    parms.m_amount = *count;

    if (!fs) {
        return false;
    }

    bool result = fs->m_verbs.m_readp(fs, &parms);

    if (result) {
        *count = parms.m_amount;
    }

    return result;
}

bool Toundra::File::RemoveDirectory(const char* path) {
    System_File::Stacked::FileParms parms;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_rmdir);
    parms.m_path = const_cast<char*>(path);
    parms.m_recursive = false;

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    return System_File::Stacked::s_manager->m_verbs.m_rmdir(System_File::Stacked::s_manager, &parms);
}

bool Toundra::File::SetAttributes(const char* path, int32_t attributes) {
    System_File::Stacked::FileParms parms;
    parms.m_path = const_cast<char*>(path);
    parms.m_verb = offsetof(Filesystem, m_verbs.m_setfileinfo);
    parms.m_has.m_all = 4;
    parms.m_info2.m_attributes = attributes;
    parms.m_info = &parms.m_info2;

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    return System_File::Stacked::s_manager->m_verbs.m_setfileinfo(System_File::Stacked::s_manager, &parms);
}

bool Toundra::File::SetEOF(StreamRecord* file, int64_t offset, int32_t whence) {
    System_File::Stacked::FileParms parms;
    parms.m_stream = file;
    parms.m_pos = offset;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_seteof);
    parms.m_posMode = whence;

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    return System_File::Stacked::s_manager->m_verbs.m_seteof(System_File::Stacked::s_manager, &parms);
}

bool Toundra::File::SetPos(StreamRecord* file, int64_t offset, int32_t whence) {
    System_File::Stacked::FileParms parms;
    parms.m_stream = file;
    parms.m_pos = offset;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_setpos);
    parms.m_posMode = whence;

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    return System_File::Stacked::s_manager->m_verbs.m_setpos(System_File::Stacked::s_manager, &parms);
}

bool Toundra::File::SetWorkingDirectory(const char* path) {
    System_File::Stacked::FileParms parms;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_cd);
    parms.m_path = const_cast<char*>(path);

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    return System_File::Stacked::s_manager->m_verbs.m_cd(System_File::Stacked::s_manager, &parms);
}

bool Toundra::File::Write(StreamRecord* file, const void* data, int32_t* count) {
    System_File::Stacked::FileParms parms;
    parms.m_stream = file;
    parms.m_amount = *count;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_write);
    parms.m_buffer = const_cast<void*>(data);
    parms.m_pos = -1;

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    bool result = System_File::Stacked::s_manager->m_verbs.m_write(System_File::Stacked::s_manager, &parms);

    if (result) {
        *count = parms.m_amount;
    }

    return result;
}

bool Toundra::File::Write(StreamRecord* file, const void* data, int64_t offset, int32_t* count) {
    System_File::Stacked::FileParms parms;
    parms.m_stream = file;
    parms.m_buffer = const_cast<void*>(data);
    parms.m_pos = offset;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_writep);
    parms.m_amount = *count;

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    bool result = System_File::Stacked::s_manager->m_verbs.m_writep(System_File::Stacked::s_manager, &parms);

    if (result) {
        *count = parms.m_amount;
    }

    return result;
}

bool Toundra::File::IsDirectory(const char* path) {
    return Exists(path) == 2;
}

bool Toundra::File::IsFile(const char* path) {
    return Exists(path) == 1;
}

bool Toundra::File::SimpleGlob(const char* name, const char* pattern) {
    char p = *pattern;

    if (!p) {
        return !*name;
    }

    for (;;) {
        char c = *name;

        if (!c && p != '*') {
            return false;
        }

        char pc = p;
        pattern++;

        if (p == '*') {
            break;
        }

        if (p == '?') {
            if (!c) {
                return false;
            }
        } else {
            if (p == '\\' && *pattern) {
                pc = *pattern++;
            }

            if (pc != c && tolower(c) != tolower(pc)) {
                return false;
            }
        }

        p = *pattern;
        name++;

        if (!p) {
            return !*name;
        }
    }

    while (*pattern == '*') {
        pattern++;
    }

    char next = *pattern;

    if (!next) {
        return true;
    }

    if (next != '?' && next != '\\') {
        if (!*name) {
            return false;
        }

        while (next != *name) {
            if (!*++name) {
                return false;
            }
        }
    }

    if (!*name) {
        return false;
    }

    for (;;) {
        if (SimpleGlob(name, pattern)) {
            return true;
        }

        if (!*++name) {
            return false;
        }
    }
}

bool Toundra::File::CreateDirectory(const char* path, bool recursive) {
    System_File::Stacked::FileParms parms;
    parms.m_verb = offsetof(Filesystem, m_verbs.m_mkdir);
    parms.m_path = const_cast<char*>(path);
    parms.m_recursive = recursive;
    parms.m_grantEveryone = false;

    if (!System_File::Stacked::s_manager) {
        return false;
    }

    return System_File::Stacked::s_manager->m_verbs.m_mkdir(System_File::Stacked::s_manager, &parms);
}

void System_File::Shutdown() {
    System_File::Stacked::FileParms parms;
    parms.m_verb = offsetof(Toundra::File::Filesystem, m_verbs.m_shutdown);

    if (!System_File::Stacked::s_manager) {
        return;
    }

    System_File::Stacked::s_manager->m_verbs.m_shutdown(System_File::Stacked::s_manager, &parms);

    while (System_File::Stacked::s_manager) {
        Toundra::File::Filesystem* next = System_File::Stacked::s_manager->m_next;
        free(System_File::Stacked::s_manager);
        System_File::Stacked::s_manager = next;
    }
}

#define HOIST(verb) \
    if (!s_manager->m_verbs.verb) { \
        Toundra::File::Filesystem* fs = s_manager; \
        while (fs->m_next) { \
            fs->m_verbs.verb = fs->m_next->m_verbs.verb; \
            fs = fs->m_next; \
        } \
        fs->m_verbs.verb = nullptr; \
    }

void System_File::Stacked::HoistAll() {
    HOIST(m_cd);
    HOIST(m_close);
    HOIST(m_create);
    HOIST(m_cwd);
    HOIST(m_dirwalk);
    HOIST(m_exists);
    HOIST(m_flush);
    HOIST(m_getfileinfo);
    HOIST(m_getfreespace);
    HOIST(m_getpos);
    HOIST(m_getrootchars);
    HOIST(m_isabspath);
    HOIST(m_isreadonly);
    HOIST(m_makeabspath);
    HOIST(m_mkdir);
    HOIST(m_move);
    HOIST(m_copy);
    HOIST(m_open);
    HOIST(m_read);
    HOIST(m_readp);
    HOIST(m_rmdir);
    HOIST(m_setcachemode);
    HOIST(m_seteof);
    HOIST(m_setfileinfo);
    HOIST(m_setpos);
    HOIST(m_unlink);
    HOIST(m_write);
    HOIST(m_writep);
    HOIST(m_shutdown);
}

#undef HOIST

bool System_File::Stacked::file_init(Toundra::File::Filesystem* fs, FileParms* parms) {
    s_manager = static_cast<Toundra::File::Filesystem*>(malloc(sizeof(Toundra::File::Filesystem)));
    Toundra::String::MemCopy(s_manager, &s_nullstack, sizeof(Toundra::File::Filesystem));

    Toundra::File::Filesystem* base = static_cast<Toundra::File::Filesystem*>(malloc(sizeof(Toundra::File::Filesystem)));
    Toundra::String::MemCopy(base, &s_basestack, sizeof(Toundra::File::Filesystem));
    base->m_next = s_manager;
    s_manager = base;
    HoistAll();

    if (!s_manager) {
        return false;
    }

    return (*reinterpret_cast<FileFunc*>(reinterpret_cast<uintptr_t>(s_manager) + parms->m_verb))(s_manager, parms);
}

Toundra::Debug::ErrorStackRecord* Toundra::File::GetLastErrorStack() {
    System_File::FileError& error = System_File::s_error;

    return error.m_errorStack;
}

void Toundra::File::SetLastErrorStack(Toundra::Debug::ErrorStackRecord* stack) {
    System_File::FileError& error = System_File::s_error;

    if (error.m_errorStack != stack) {
        Toundra::Debug::FreeErrorStack(error.m_errorStack);
    }

    error.m_errorStack = stack;
}

void Toundra::File::AddToLastErrorStack(int32_t errCode, const char* errStr, int32_t category) {
    System_File::FileError& error = System_File::s_error;
    Toundra::Debug::ErrorStackRecord* stack = Toundra::Debug::AddErrorToStack(error.m_errorStack, errCode, errStr ? errStr : "", category);

    if (stack) {
        SetLastErrorStack(stack);
    }
}

void Toundra::File::SetLastError(int32_t errorCode) {
    System_File::FileError& error = System_File::s_error;
    error.m_lastError = errorCode;
}

bool System_File::LoadFile(Toundra::File::StreamRecord* file, void** data, uint32_t* bytes) {
    Toundra::File::FileInfo info;

    if (!Toundra::File::GetFileInfo(file, &info)) {
        return false;
    }

    if (info.m_size < 0) {
        return false;
    }

    uint32_t size = static_cast<uint32_t>(info.m_size);

    if (info.m_size <= 0) {
        return false;
    }

    *data = Toundra::Memory::Allocate(size + 1);
    int32_t count = size;

    if (Toundra::File::Read(file, *data, 0, &count) && count == size) {
        static_cast<char*>(*data)[size] = '\0';

        if (bytes) {
            *bytes = size;
        }

        return true;
    }

    Toundra::Memory::Free(*data);

    return false;
}

bool System_File::LoadFile(const char* filename, void** data, uint32_t* bytes, int32_t flags) {
    Toundra::File::StreamRecord* file;

    if (!Toundra::File::Open(filename, flags | 0x1001, file)) {
        return false;
    }

    bool result = LoadFile(file, data, bytes);
    Toundra::File::Close(file);

    return result;
}

bool System_File::Stacked::PassThrough(Toundra::File::Filesystem* fs, FileParms* parms) {
    if (!fs->m_next) {
        return false;
    }

    return (*reinterpret_cast<FileFunc*>(reinterpret_cast<uintptr_t>(fs->m_next) + parms->m_verb))(fs->m_next, parms);
}

bool System_File::Stacked::throttle_read(Toundra::File::Filesystem* fs, FileParms* parms) {
    Toundra::Time::Timestamp start = Toundra::Time::GetTimestamp();
    bool result = fs->m_next ? (*reinterpret_cast<FileFunc*>(reinterpret_cast<uintptr_t>(fs->m_next) + parms->m_verb))(fs->m_next, parms) : false;
    Toundra::Time::Timestamp end = Toundra::Time::GetTimestamp();
    Throttle(parms->m_amount, end - start);

    return result;
}

bool Toundra::File::RemoveDirectoryAndContents_Internal::Callback(const ProcessDirParms& parms) {
    State* state = static_cast<State*>(parms.m_cookie);
    char path[1024];

    if (parms.m_isDir) {
        Toundra::String::Format(path, sizeof(path), "%s%s/", parms.m_pathRoot, parms.m_filename);
        Toundra::File::ProcessDirFast(path, state, Callback, true);

        if (!Toundra::File::RemoveDirectory(path)) {
            state->m_success = false;
        }

        return true;
    }

    Toundra::String::Format(path, sizeof(path), "%s%s", parms.m_pathRoot, parms.m_filename);

    if (state->m_removeReadOnly) {
        Toundra::File::SetAttributes(path, Toundra::File::ATTRIBUTE_NORMAL);
    }

    if (Toundra::Streaming::IsStreamedFile(path)) {
        return true;
    }

    if (!Toundra::File::Delete(path)) {
        state->m_success = false;
    }

    return true;
}

bool Toundra::File::RemoveDirectoryAndContents_Internal::State::Remove(const char* path, bool removeReadOnly) {
    this->m_removeReadOnly = removeReadOnly;
    this->m_success = true;

    return Toundra::File::ProcessDirFast(path, this, Callback, true) && this->m_success;
}

bool Toundra::File::RemoveDirectoryAndContents(const char* path, bool removeReadOnly) {
    if (Exists(path) != 2) {
        return false;
    }

    char buffer[1024];
    Toundra::String::Copy(buffer, path, sizeof(buffer));
    Toundra::String::ForceTrailingSeparator(buffer, sizeof(buffer), Toundra::String::FirstPathSeparator(buffer));

    RemoveDirectoryAndContents_Internal::State state = {};

    if (!state.Remove(buffer, removeReadOnly)) {
        return false;
    }

    return RemoveDirectory(buffer);
}

System_File::UsingFile::UsingFile() : Toundra::Using::Use("Toundra::File") {
    System_Using::Intern(this->m_name)->shutdownproc = System_File::Shutdown;
    Toundra::Using::DependsOn("Toundra::File", "Toundra::Memory");
    Toundra::Using::DependsOn("Toundra::File", "Toundra::ThreadLocalStorage");
}
