#include <cstdint>
#include <cctype>
#include <cstring>
#include <string>
#include "engine/core/files/SFile2-Core.h"
#include "engine/core/files/File.h"
#include "engine/core/memory/MemoryStorm.h"
#include "engine/core/text/Path.h"
#include "engine/core/streaming/Storage.h"
#include "engine/core/streaming/Streaming.h"
#include "engine/core/text/String.h"
#include "engine/core/system/Time.h"
#include "engine/core/system/Using.h"

static Toundra::Using::Use s_useFile("Toundra::File");

static uint8_t s_clientInitialized = 1;

Toundra::Time::Timestamp Toundra::Streaming::s_elapsedSinceStart;

int64_t Toundra::Streaming::s_statBytesRead;

int64_t Toundra::Streaming::s_statBytesDownloaded;

int64_t Toundra::Streaming::s_statBytesLocal;

int32_t Toundra::Streaming::s_statRetries;

char Toundra::Streaming::s_statFrameTimes[260];

bool Toundra::Streaming::s_streamingReady;

bool Toundra::Streaming::s_isStreamingTrial;

bool Toundra::Streaming::ScanDirectoryForManifest(const Toundra::File::ProcessDirParms& parms) {
    System_SFile2::ScanDirCookie* cookie = static_cast<System_SFile2::ScanDirCookie*>(parms.m_cookie);

    char path[512];
    Toundra::String::Format(path, sizeof(path), "%s%s%s", cookie->m_root, cookie->m_prefix, parms.m_filename);
    char* relative = &path[cookie->m_rootLength];

    if (parms.m_isDir) {
        if (Toundra::String::EqualI(parms.m_filename, ".svn")) {
            return true;
        }

        Toundra::String::ForceTrailingSeparator(path, sizeof(path), '\\');

        if (System_SFile2::s_dataPath[0] && Toundra::String::Equal(&path[cookie->m_rootLength], System_SFile2::s_dataPath)) {
            return true;
        }

        const char* prefix = cookie->m_prefix;
        cookie->m_prefix = &path[cookie->m_rootLength];
        Toundra::File::ProcessDirFast(path, cookie, Toundra::Streaming::ScanDirectoryForManifest, false);
        cookie->m_prefix = prefix;

        return true;
    }

    char* extension = const_cast<char*>(Toundra::String::FindExtensionWithLeadingDot(path));
    char* fullPath = Toundra::String::Duplicate(path);

    if (*extension) {
        SFILE_TYPE type = SFILE_PLAIN;

        if (Toundra::String::EqualI(extension, ".bz")) {
            type = SFILE_COMPRESSED;
        } else if (Toundra::String::EqualI(extension, ".MPQ")) {
            type = SFILE_PAQ;
        }

        if (type) {
            *extension = 0;

            if (System_SFile2::s_fileHash.find(std::string(relative)) == System_SFile2::s_fileHash.end()) {
                System_SFile2::FileHashEntry entry;
                entry.m_path = fullPath;
                entry.m_type = type;
                System_SFile2::s_fileHash.insert(System_SFile2::FileHash::value_type(std::string(relative), entry));

                Toundra::Memory::Free(fullPath);

                return true;
            }
        }
    }

    if (System_SFile2::s_fileHash.find(std::string(relative)) == System_SFile2::s_fileHash.end()) {
        System_SFile2::FileHashEntry entry;
        entry.m_path = fullPath;
        entry.m_type = SFILE_PLAIN;
        System_SFile2::s_fileHash.insert(System_SFile2::FileHash::value_type(std::string(relative), entry));
    }

    Toundra::Memory::Free(fullPath);

    return true;
}

bool Toundra::Streaming::IsStreamingMode() {
    return Toundra::Streaming::s_streamingReady;
}

bool CheckIfStreamingAndTrial() {
    return Toundra::Streaming::s_streamingReady && Toundra::Streaming::s_isStreamingTrial;
}

void StringToLower(char* str) {
    if (!str) {
        return;
    }

    for (; *str; str++) {
        *str = tolower(*str);
    }
}

void Toundra::Streaming::MakePartFileName(char* name, uint32_t size) {
    if (!IsStreamedFile(name)) {
        return;
    }

    char part[260];
    Toundra::Storage::BuildVariantFileName(part, sizeof(part), name, "part");
    Toundra::String::Copy(name, part, size);
}

void Toundra::Time::GetElapsedSinceStart(bool start) {
    static Toundra::Time::Timestamp s_startTime = Toundra::Time::GetTimestamp();

    if (!start) {
        Toundra::Streaming::s_elapsedSinceStart = Toundra::Time::GetTimestamp() - s_startTime;
    }
}

Toundra::Streaming::DownloadProgress::DownloadProgress() {
    this->ResetTime();
}

Toundra::Streaming::DownloadProgress::~DownloadProgress() {
    this->m_lastTime = 0;
    this->m_callback = nullptr;
    memset(this->m_samples, 0, sizeof(this->m_samples));
}

void Toundra::Streaming::DownloadProgress::ResetTime() {
    this->m_lastTime = static_cast<uint32_t>(Toundra::Time::Milliseconds());
}

void ShutdownStreamingIfTrial() {
    if (CheckIfStreamingAndTrial()) {
        GetStreamingManagerSingleton()->Shutdown();
    }
}

void SetClientInitialized(uint8_t initialized) {
    s_clientInitialized = initialized;
}
