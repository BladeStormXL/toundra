#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <new>
#include <string>
#include <vector>
#include "engine/core/streaming/Manifests.h"
#include "engine/core/streaming/Storage.h"
#include "engine/core/streaming/Streaming.h"
#include "engine/core/files/File.h"
#include "engine/core/files/Filestack_Streaming.h"
#include "engine/core/debug/Log.h"
#include "engine/core/memory/MemoryStorm.h"
#include "engine/core/text/String.h"
#include "engine/core/text/Unicode.h"

Toundra::File::Filesystem System_File::Stacked::s_streamstack = {
    &System_File::Stacked::s_streamstack,
    nullptr,
    {
        System_File::Stacked::PassThrough,
        System_File::Stacked::stream_close,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::stream_dirwalk,
        System_File::Stacked::stream_exists,
        System_File::Stacked::stream_flush,
        System_File::Stacked::stream_getfileinfo,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::stream_open,
        System_File::Stacked::stream_read,
        System_File::Stacked::stream_readp,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::PassThrough,
        System_File::Stacked::stream_shutdown
    }
};

int32_t STORMAPI System_File::Stacked::ExistsAt(Toundra::File::Filesystem* fs, const char* path) {
    FileParms parms;
    parms.m_path = const_cast<char*>(path);
    parms.m_verb = offsetof(Toundra::File::Filesystem, m_verbs.m_exists);
    parms.m_info = &parms.m_info2;

    if (!fs || !fs->m_verbs.m_exists(fs, &parms)) {
        return 0;
    }

    return parms.m_info->m_existence;
}

Toundra::File::StreamRecord* STORMAPI System_File::Stacked::OpenAt(Toundra::File::Filesystem* fs, Toundra::File::StreamRecord* file, const char* path, int32_t mode) {
    FileParms parms;
    parms.m_stream = file;
    parms.m_verb = offsetof(Toundra::File::Filesystem, m_verbs.m_open);
    parms.m_path = const_cast<char*>(path);
    parms.m_mode = mode;

    if (!fs || !fs->m_verbs.m_open(fs, &parms)) {
        return nullptr;
    }

    return parms.m_stream;
}

bool STORMAPI System_File::Stacked::CloseAt(Toundra::File::Filesystem* fs, Toundra::File::StreamRecord* file) {
    FileParms parms;
    parms.m_stream = file;
    parms.m_verb = offsetof(Toundra::File::Filesystem, m_verbs.m_close);

    if (!fs) {
        return false;
    }

    return fs->m_verbs.m_close(fs, &parms);
}

bool System_File::Stacked::stream_read(Toundra::File::Filesystem* fs, FileParms* parms) {
    Toundra::File::StreamingInfo* streaming = parms->m_stream->m_streaming;

    if ((streaming && streaming->m_entry) || !fs->m_next) {
        return false;
    }

    return (*reinterpret_cast<FileFunc*>(reinterpret_cast<uintptr_t>(fs->m_next) + parms->m_verb))(fs->m_next, parms);
}

void System_File::Stacked::PushStreaming() {
    Toundra::File::Filesystem* fs = static_cast<Toundra::File::Filesystem*>(malloc(sizeof(Toundra::File::Filesystem)));
    Toundra::String::MemCopy(fs, &s_streamstack, sizeof(Toundra::File::Filesystem));
    fs->m_next = s_manager;
    s_manager = fs;
    HoistAll();
}

bool STORMAPI System_File::Stacked::CreatePartFile(Toundra::File::Filesystem* fs, FileParms* parms) {
    char name[260];
    Toundra::Storage::BuildVariantFileName(name, sizeof(name), parms->m_path, "part");

    FileParms create;
    create.m_verb = offsetof(Toundra::File::Filesystem, m_verbs.m_open);
    create.m_stream = nullptr;
    create.m_path = name;
    create.m_mode = 0x403;

    if (!fs->m_next || !fs->m_next->m_verbs.m_open(fs->m_next, &create) || !create.m_stream) {
        return false;
    }

    create.m_verb = offsetof(Toundra::File::Filesystem, m_verbs.m_close);

    if (fs->m_next) {
        fs->m_next->m_verbs.m_close(fs->m_next, &create);
    }

    return true;
}

Toundra::File::StreamRecord* STORMAPI System_File::Stacked::AllocStreamingRecord(const char* path) {
    uint32_t length = path ? strlen(path) : 0;

    Toundra::File::StreamRecord* record = static_cast<Toundra::File::StreamRecord*>(Toundra::Memory::Allocate(sizeof(Toundra::File::StreamRecord) + sizeof(Toundra::File::StreamingInfo) + length + 1, 8, __FILE__, __LINE__));
    record->m_streaming = reinterpret_cast<Toundra::File::StreamingInfo*>(record + 1);
    record->m_pathname = reinterpret_cast<char*>(record->m_streaming + 1);
    new (record->m_streaming) Toundra::File::StreamingInfo;
    Toundra::String::Copy(record->m_pathname, path, length + 1);

    return record;
}

Toundra::File::StreamRecord* FileStack_Streaming::InitRecord(Toundra::File::StreamRecord* record) {
    Toundra::String::MemCopy(&record->m_streaming->m_info, &record->m_info, sizeof(Toundra::File::FileInfo));
    record->m_info.m_path = record->m_pathname;
    record->m_info.m_size = m_file->m_size;
    record->m_info.m_regularFile = true;
    record->m_infoValid = true;
    record->m_info.m_createTime = 0;
    record->m_info.m_modTime = 0;
    record->m_info.m_accessTime = 0;
    record->m_info.m_attributes = Toundra::File::ATTRIBUTE_NORMAL;
    record->m_streaming->m_entry = m_entry;
    record->m_streaming->m_path = m_key;

    return record;
}

bool StreamDirWalk::Callback(const Toundra::File::ProcessDirParms& parms) {
    static_cast<StreamDirWalk*>(parms.m_cookie)->m_files[std::string(parms.m_filename)] = parms.m_isDir;
    return true;
}

bool System_File::Stacked::stream_readp(Toundra::File::Filesystem* fs, FileParms* parms) {
    Toundra::File::StreamRecord* file = parms->m_stream;

    if (!file->m_streaming || !file->m_streaming->m_entry) {
        if (!fs->m_next) {
            return false;
        }

        return (*reinterpret_cast<FileFunc*>(reinterpret_cast<uintptr_t>(fs->m_next) + parms->m_verb))(fs->m_next, parms);
    }

    uint8_t* start = static_cast<uint8_t*>(parms->m_buffer);
    int32_t count;
    Toundra::Streaming::LoadRange* ranges = Toundra::Storage::GetRange(file->m_streaming->m_entry, parms->m_pos, parms->m_amount, &count, true);

    if (!ranges || !count) {
        parms->m_amount = 0;
        return false;
    }

    for (int32_t i = 0; i < count; i++) {
        if (static_cast<uint32_t>(ranges[i].m_state) >= 2) {
            if (!Toundra::Streaming::RequestRanges(file, ranges, count)) {
                Toundra::Memory::Free(ranges);
                parms->m_amount = 0;
                return false;
            }

            break;
        }
    }

    uint8_t* buffer = start;
    bool result = true;

    for (Toundra::Streaming::LoadRange* range = ranges; count > 0 && result; count--, range++) {
        if (Toundra::Storage::ReadLocal(fs->m_next, file, file->m_streaming->m_entry, buffer, range->m_offset, range->m_size)) {
            buffer += range->m_size;
        } else {
            result = false;
        }

        if (!range->m_state) {
            Toundra::Log::Printf(3, "Logs/Profiling_File_Local.log", "%10lld, %10d - %s\n", range->m_offset, range->m_size, file->m_pathname);
            Toundra::Streaming::s_statBytesLocal += range->m_size;
        }
    }

    parms->m_amount = static_cast<int32_t>(buffer - start);
    Toundra::Memory::Free(ranges);

    return result;
}

bool StreamDirWalk::Walk(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms) {
    char buffer[1024];

    System_File::Stacked::FileParms walk = *parms;
    walk.m_cookie = this;
    walk.m_dircallback = Callback;

    if (!fs->m_next || !(*reinterpret_cast<System_File::Stacked::FileFunc*>(reinterpret_cast<uintptr_t>(fs->m_next) + walk.m_verb))(fs->m_next, &walk)) {
        return false;
    }

    std::vector<std::string> files = Toundra::Streaming::FileManifest::GetFileList(parms->m_path);

    for (std::vector<std::string>::iterator it = files.begin(); it != files.end(); ++it) {
        if (m_files.find(*it) == m_files.end()) {
            m_files[*it] = false;
        }
    }

    Toundra::File::ProcessDirParms dir;
    dir.m_pathRoot = parms->m_path;
    dir.m_cookie = parms->m_cookie;

    for (std::map<std::string, bool>::iterator it = m_files.begin(); it != m_files.end(); ++it) {
        System_File::FromNativeName(buffer, sizeof(buffer), Toundra::StringConversion_CodepageToUTF8::ToNative(it->first.c_str()).m_data);
        dir.m_filename = buffer;
        dir.m_isDir = it->second;

        if (!parms->m_dircallback(dir)) {
            return false;
        }
    }

    return true;
}

bool System_File::Stacked::stream_exists(Toundra::File::Filesystem* fs, FileParms* parms) {
    if (!parms->m_path) {
        parms->m_info->m_existence = Toundra::File::EXISTENCE_NONE;
        return true;
    }

    std::string key = Toundra::Streaming::ResolveFilePath(std::string(parms->m_path));
    Toundra::Streaming::Manifests::FileItem* item = Toundra::Streaming::ManifestInfo::GetFileItem(key);

    if (item) {
        parms->m_info->m_existence = item->m_size ? Toundra::File::EXISTENCE_FILE : Toundra::File::EXISTENCE_DIRECTORY;
        return true;
    }

    if (!fs->m_next) {
        return false;
    }

    return (*reinterpret_cast<FileFunc*>(reinterpret_cast<uintptr_t>(fs->m_next) + parms->m_verb))(fs->m_next, parms);
}

bool System_File::Stacked::stream_getfileinfo(Toundra::File::Filesystem* fs, FileParms* parms) {
    if (!parms->m_path) {
        if (parms->m_stream) {
            Toundra::Streaming::Manifests::FileItem* item = nullptr;

            if (parms->m_stream->m_streaming) {
                item = Toundra::Streaming::ManifestInfo::GetFileItem(parms->m_stream->m_streaming->m_path);
            }

            if (!fs->m_next || !(*reinterpret_cast<FileFunc*>(reinterpret_cast<uintptr_t>(fs->m_next) + parms->m_verb))(fs->m_next, parms)) {
                return false;
            }

            if (item) {
                parms->m_info->m_size = item->m_size;
            }
        }

        return true;
    }

    std::string key = Toundra::Streaming::ResolveFilePath(std::string(parms->m_path));
    Toundra::Streaming::Manifests::FileItem* item = Toundra::Streaming::ManifestInfo::GetFileItem(key);

    if (item) {
        parms->m_info->m_size = item->m_size;
        parms->m_info->m_path = parms->m_path;
        parms->m_info->m_createTime = 0;
        parms->m_info->m_modTime = 0;
        parms->m_info->m_accessTime = 0;
        parms->m_info->m_regularFile = true;
        parms->m_info->m_existence = item->m_size > 0 ? Toundra::File::EXISTENCE_FILE : Toundra::File::EXISTENCE_DIRECTORY;
        parms->m_info->m_attributes = Toundra::File::ATTRIBUTE_NORMAL;
        return true;
    }

    if (!fs->m_next) {
        return false;
    }

    return (*reinterpret_cast<FileFunc*>(reinterpret_cast<uintptr_t>(fs->m_next) + parms->m_verb))(fs->m_next, parms);
}

bool System_File::Stacked::stream_dirwalk(Toundra::File::Filesystem* fs, FileParms* parms) {
    StreamDirWalk walk;
    return walk.Walk(fs, parms);
}

bool System_File::Stacked::stream_shutdown(Toundra::File::Filesystem* fs, FileParms* parms) {
    StopStreaming();

    if (!fs->m_next) {
        return false;
    }

    return (*reinterpret_cast<FileFunc*>(reinterpret_cast<uintptr_t>(fs->m_next) + parms->m_verb))(fs->m_next, parms);
}

bool System_File::Stacked::stream_open(Toundra::File::Filesystem* fs, FileParms* parms) {
    FileStack_Streaming stack;
    Toundra::File::StreamRecord* file = stack.StreamingOpen(fs, parms);

    if (file) {
        parms->m_stream = file;
        return true;
    }

    if (!fs->m_next) {
        return false;
    }

    return (*reinterpret_cast<FileFunc*>(reinterpret_cast<uintptr_t>(fs->m_next) + parms->m_verb))(fs->m_next, parms);
}
