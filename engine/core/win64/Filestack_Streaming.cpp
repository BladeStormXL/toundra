#include <cstddef>
#include <cstdint>
#include <string>
#include <windows.h>
#include "engine/core/streaming/Manifests.h"
#include "engine/core/streaming/Storage.h"
#include "engine/core/streaming/Streaming.h"
#include "engine/core/files/File.h"
#include "engine/core/files/Filestack_Streaming.h"
#include "engine/core/memory/MemoryStorm.h"

static bool s_stackedClose = true;

Toundra::File::StreamRecord* FileStack_Streaming::StreamingOpen(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms) {
    m_key = Toundra::Streaming::ResolveFilePath(std::string(parms->m_path));
    m_file = Toundra::Streaming::ManifestInfo::GetFileItem(m_key);

    if (!m_file) {
        return nullptr;
    }

    Toundra::File::FileInfo info;

    if (System_File::Stacked::ExistsAt(fs->m_next, parms->m_path) && Toundra::File::GetFileInfo(fs->m_next, parms->m_path, &info) && info.m_size == m_file->m_size) {
        return nullptr;
    }

    if (m_file->m_flags & 4) {
        Toundra::File::StreamRecord* record = System_File::Stacked::AllocStreamingRecord(parms->m_path);
        record->m_fileHandle = nullptr;
        record->m_mode = parms->m_mode;
        return InitRecord(record);
    }

    m_entry = Toundra::Storage::Acquire(fs->m_next, m_key, parms->m_path, m_file->m_size, m_file->m_fileVersion.c_str(), m_file->m_flags);

    if (!m_entry) {
        return nullptr;
    }

    Toundra::File::StreamRecord* file = nullptr;

    EnterCriticalSection(&m_entry->m_lock);

    if (m_entry->m_openCount > 0) {
        m_entry->m_openCount++;
        Toundra::File::StreamRecord* shared = m_entry->m_file;
        LeaveCriticalSection(&m_entry->m_lock);
        return shared;
    }

    int32_t mode = parms->m_mode & 0xFFFFFFF0 | 3;
    Toundra::File::StreamRecord* record = System_File::Stacked::AllocStreamingRecord(parms->m_path);
    char name[260];

    if (Toundra::Storage::s_usePartFiles) {
        for (int32_t attempt = 0; !file;) {
            Toundra::Storage::BuildVariantFileName(name, sizeof(name), parms->m_path, "part");

            if ((!System_File::Stacked::ExistsAt(fs->m_next, name) && !System_File::Stacked::CreatePartFile(fs, parms)) || !(file = System_File::Stacked::OpenAt(fs->m_next, record, name, mode))) {
                Toundra::Storage::s_variantIndex++;
            }

            if (++attempt >= 25) {
                break;
            }
        }
    } else {
        Toundra::Storage::BuildVariantFileName(name, sizeof(name), parms->m_path, "part");

        if (System_File::Stacked::ExistsAt(fs->m_next, name) || System_File::Stacked::CreatePartFile(fs, parms)) {
            file = System_File::Stacked::OpenAt(fs->m_next, record, name, mode);
        }
    }

    if (!file) {
        Toundra::Memory::Free(record);
        Toundra::File::AddToLastErrorStack(0, "FileStack_Streaming::StreamingOpen - Unable to open a unique instance of the .part file", 20);
        LeaveCriticalSection(&m_entry->m_lock);
        return nullptr;
    }

    file = InitRecord(file);

    if (Toundra::Storage::s_usePartFiles && !Toundra::Storage::PartialFile::ParseFile(fs->m_next, file)) {
        Toundra::File::AddToLastErrorStack(0, "FileStack_Streaming::StreamingOpen - Failed to parse .part file", 20);
        System_File::Stacked::CloseAt(fs->m_next, file);
        LeaveCriticalSection(&m_entry->m_lock);
        return nullptr;
    }

    m_entry->m_openCount++;
    m_entry->m_file = file;
    LeaveCriticalSection(&m_entry->m_lock);

    return file;
}

bool System_File::Stacked::stream_close(Toundra::File::Filesystem* fs, FileParms* parms) {
    Toundra::File::StreamRecord* file = parms->m_stream;

    if (s_stackedClose) {
        FileParms flush;
        flush.m_verb = offsetof(Toundra::File::Filesystem, m_verbs.m_flush);
        flush.m_stream = file;

        if (s_manager) {
            s_manager->m_verbs.m_flush(s_manager, &flush);
        }
    }

    if (file->m_streaming && file->m_streaming->m_entry) {
        EnterCriticalSection(&file->m_streaming->m_entry->m_lock);
        file->m_streaming->m_entry->m_openCount--;

        if (file->m_streaming->m_entry->m_openCount > 0) {
            LeaveCriticalSection(&file->m_streaming->m_entry->m_lock);
            return true;
        }

        file->m_streaming->m_entry->m_file = nullptr;
        LeaveCriticalSection(&file->m_streaming->m_entry->m_lock);
    }

    bool result = !file->m_streaming || Toundra::Storage::Close(fs->m_next, file, file->m_streaming->m_entry);

    if (file->m_streaming) {
        file->m_streaming->~StreamingInfo();
    }

    bool passed = fs->m_next ? (*reinterpret_cast<FileFunc*>(reinterpret_cast<uintptr_t>(fs->m_next) + parms->m_verb))(fs->m_next, parms) : false;

    return result && passed;
}
