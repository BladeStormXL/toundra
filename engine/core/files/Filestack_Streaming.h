#pragma once

#include <cstdint>
#include <map>
#include <string>
#include "engine/core/files/Filestack.h"
#include "engine/core/files/Types.h"
#include "engine/storm/Types.h"

namespace Toundra {
namespace Streaming {
namespace Manifests {
class FileItem;
}
}
}

class FileStack_Streaming {
    public:
    std::string m_key;
    Toundra::Streaming::Manifests::FileItem* m_file;
    Toundra::Streaming::StorageEntry* m_entry;

    Toundra::File::StreamRecord* InitRecord(Toundra::File::StreamRecord* record);
    Toundra::File::StreamRecord* StreamingOpen(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
};

class StreamDirWalk {
    public:
    static bool Callback(const Toundra::File::ProcessDirParms& parms);

    std::map<std::string, bool> m_files;

    bool Walk(Toundra::File::Filesystem* fs, System_File::Stacked::FileParms* parms);
};

namespace System_File {
namespace Stacked {

extern Toundra::File::Filesystem s_streamstack;

Toundra::File::StreamRecord* STORMAPI AllocStreamingRecord(const char* path);
bool STORMAPI CloseAt(Toundra::File::Filesystem* fs, Toundra::File::StreamRecord* file);
bool STORMAPI CreatePartFile(Toundra::File::Filesystem* fs, FileParms* parms);
int32_t STORMAPI ExistsAt(Toundra::File::Filesystem* fs, const char* path);
Toundra::File::StreamRecord* STORMAPI OpenAt(Toundra::File::Filesystem* fs, Toundra::File::StreamRecord* file, const char* path, int32_t mode);
void PushStreaming();
bool stream_close(Toundra::File::Filesystem* fs, FileParms* parms);
bool stream_dirwalk(Toundra::File::Filesystem* fs, FileParms* parms);
bool stream_exists(Toundra::File::Filesystem* fs, FileParms* parms);
bool stream_flush(Toundra::File::Filesystem* fs, FileParms* parms);
bool stream_getfileinfo(Toundra::File::Filesystem* fs, FileParms* parms);
bool stream_open(Toundra::File::Filesystem* fs, FileParms* parms);
bool stream_readp(Toundra::File::Filesystem* fs, FileParms* parms);
bool stream_shutdown(Toundra::File::Filesystem* fs, FileParms* parms);

}
}
