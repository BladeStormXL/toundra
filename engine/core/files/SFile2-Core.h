#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <span>
#include <string>
#include "engine/core/files/FileKey.h"
#include "engine/core/files/Types.h"
#include "engine/core/threads/Lock.h"
#include "engine/core/memory/TempBuffer.h"
#include "engine/core/threads/ThreadLocalStorage.h"
#include "engine/storm/Types.h"

class IOMopaqUnit;
class SEvent;

// SFile::FileIsLocal result (Toundra::Streaming::CheckFileRange); names inferred from its body.
enum SFILE_LOCAL_STATUS : int32_t {
    SFILE_LOCAL_UNKNOWN = -1, // No streaming storage entry or range data for the file.
    SFILE_LOCAL_NO = 0, // Some range is not local.
    SFILE_LOCAL_YES = 1,
    SFILE_LOCAL_PARTIAL = 2, // Some range is still being made local (range state 1 or 3).
};

/** Where the bytes of a file are. */
enum class Whereabouts : uint8_t {
    Unknown, ///< nothing has such a file
    NotHere, ///< the storage has it and this computer not yet: it comes when it is asked for
    Here,
};

enum SARCHIVE_TYPE : uint32_t {
    SARCHIVE_MPQ = 0,
    SARCHIVE_ZIP = 1,
};

enum SFILE_TYPE : uint32_t {
    SFILE_PLAIN = 0,
    SFILE_COMPRESSED = 1,
    SFILE_PAQ = 2,
    SFILE_OLD_SFILE = 3,
    SFILE_ZIP_FILE = 4,
    SFILE_MEMORY = 5,
    SFILE_STORAGE = 6, // of StorageFiles
};

namespace System_SFile {

class ARCHIVEREC;

}

namespace Casc {

class PackedFile;

}

namespace StorageFiles {

struct Place;
class Arrival;

}

namespace Casc {

enum class Priority : uint8_t;

}

struct SOVERLAPPED {
    uint32_t Offset;
    SEvent* hEvent;
};

class SArchive {
    public:
    SARCHIVE_TYPE m_type;
    System_SFile::ARCHIVEREC* m_archive;
};

struct SFileLock {
    Toundra::Lock::Mutex m_mutex;
    uint32_t unused_0018;
    uint8_t unused_001C[16];

    SFileLock();
    ~SFileLock();
};

struct SFileStreamingStatus {
    bool m_enabled;
    bool m_initialized;
    bool m_flag2;
    bool m_flag3;
    uint32_t m_build;
};

class SFileImpl {
    public:
    SFILE_TYPE m_type;
    Toundra::File::StreamRecord* m_stream;
    SArchive* m_archive;
    char* m_name;
    void* m_actualName;
    uint32_t m_size;
    /// As StorageFiles::Place says it, 0 for a file that does not come from there: two that have the same are one file.
    uint32_t m_number;
    uint8_t* m_data;
    uint32_t m_position;
    IOMopaqUnit* m_file;
    std::unique_ptr<Casc::PackedFile> m_packed;
    /// A read waits for the bytes of m_packed that are not here yet.
    bool m_waits;
    uint32_t unused_0024;
    uint32_t unused_0028;
    SFileLock* m_lock;

    SFileImpl(SFILE_TYPE type);
    ~SFileImpl();
};

/** All the client can say of which file one is. Both are empty when it was asked for no file. */
struct FileIdentity {
    /// Null when only its number is known.
    const char* name = nullptr;
    /// 0 when only its name is known.
    uint32_t number = 0;
};

class SFile {
    public:
    static uint32_t s_locale;

    /// Asks neither the network nor for the bytes. Any thread.
    ///
    /// @param number  given the one the storage has it under, when it is there
    static Whereabouts WhereIs(FileKey file, uint32_t* number = nullptr);
    /// Whether a read of an open file gets its bytes without a wait for the server. Any thread.
    static bool IsHere(const SFileImpl* file);
    /// Has a file come that is not here yet, for as long as what it gives is held; empty when there is nothing to wait for. Any thread.
    static StorageFiles::Arrival Bring(FileKey file, Casc::Priority priority);
    /// From here on a read of this file fails with STORM_ERROR_NOT_READY in place of a wait for the server. Not while another thread reads it.
    static void DoNotWait(SFileImpl* file);
    /**
     * Whether what the calling thread opens is waited for when it is not here yet, as every thread does at first; false: a read of it
     * fails with STORM_ERROR_NOT_READY, and the file comes for the next one who asks. Answers what it said before.
     */
    static bool SetWaits(bool waits);
    /**
     * Has a file come for the next one who asks for it. Any thread, as often as one likes.
     *
     * @return whether it is on its way: false when it is here, when there is no such file, and when the server does not have it
     */
    static bool BringForLater(FileKey file);

    static char m_basePath[260];

    static int32_t STORMAPI CloseArchive(SArchive* archive);
    static void STORMAPI CreateOverlapped(SOVERLAPPED* overlapped);
    static void Destroy();
    static void STORMAPI DestroyOverlapped(SOVERLAPPED* overlapped);
    static void DisableSFileCheckDisk();
    static int32_t STORMAPI EnableDirectAccess(uint32_t access);
    static int32_t STORMAPI FileExists(FileKey file);
    static int32_t STORMAPI FileExistsEx(FileKey file, uint32_t flags);
    static int32_t STORMAPI FileExistsInArchives(FileKey file);
    static bool STORMAPI FileGetIsLocalAmount(FileKey file, int64_t& local, int64_t& total);
    static int32_t STORMAPI FileIsLocal(FileKey file, int32_t flags); // SFILE_LOCAL_STATUS
    static int32_t STORMAPI FileIsLocal(SFileImpl* file, int32_t flags); // SFILE_LOCAL_STATUS
    static int32_t STORMAPI GetActualFileName(SFileImpl* file, char* buffer, uint32_t size);
    static int32_t STORMAPI GetBasePath(char* buffer, uint32_t bufferchars);
    static const char* GetDataPath();
    static const char* GetErrorDetails();
    /**
     * What else is known of a file that is asked for by its name or by its number. Who keeps files by what they were asked for asks this when
     * it does not have one, and so finds the one that came the other way. A storage tells the number of the file a name leads to, none for
     * a file it does not know, or that comes from the provider. Without a storage the name of a number comes back, and never a number for a
     * name: goes with the archives, as ArchiveNames. The name is the one given, or stays for the life of the program. Any thread.
     */
    static FileIdentity Identify(FileKey file);
    /**
     * The name of a file, also from a storage, which has to look for it in its list of names: for the files that find others by their own
     * name, not to be asked for each file. Empty when nothing tells it. Any thread.
     */
    static std::string NameOf(FileKey file);
    static int32_t Initialize();
    static int32_t IsStreamingMode();
    static int32_t STORMAPI InitializeStreaming(const char* mfilPath);
    static int32_t IsTrial();
    static void SetStreamingStatus(bool enabled, bool initialized, bool flag2, bool flag3, uint32_t build);
    static int32_t STORMAPI List(SArchive* archive, int32_t (*callback)(const char* fileName, void* param), void* param);
    static int32_t STORMAPI LoadFile(FileKey file, void** buffer, uint32_t* bytes, uint32_t extraBytes, SOVERLAPPED* overlapped);
    /// Tells that the program wrote or deleted this file, named from its folder: the only one looked at again, where RebuildHash reads them all.
    /// Not for an archive.
    static void LookAgain(const char* name);
    static int32_t STORMAPI MakeFileLocal(FileKey file, int32_t priority, bool wait);
    static int32_t STORMAPI MakeFileLocal(SFileImpl* file, int32_t priority, bool wait);
    static int32_t STORMAPI OpenArchive(const char* archivename, int32_t priority, uint32_t flags, SArchive** archive);
    static int32_t STORMAPI OpenEx(SArchive* archive, FileKey file, uint32_t flags, SFileImpl** result);
    static int32_t STORMAPI OpenPathAsArchive(SArchive* archive, const char* path, int32_t priority, uint32_t flags, SArchive** result);
    static int32_t STORMAPI ReadFile(SArchive* archive, FileKey file, void** data, uint32_t* size, uint32_t extra, uint32_t flags, SOVERLAPPED* overlapped);
    static void RebuildHash();
    static int32_t STORMAPI SetBasePath(const char* path);
    static int32_t STORMAPI SetDataPath(const char* path);
    static int32_t STORMAPI SetDataPathAlternate(const char* path);
    static int32_t STORMAPI SetFilePointer(SFileImpl* file, int32_t distance, int32_t* distanceHigh, uint32_t method);
    static void STORMAPI SetFilePriority(SFileImpl* file, int32_t urgent, int32_t unused);
    static void STORMAPI SetReadFatal(bool fatal);
    static int32_t STORMAPI Unload(void* buffer);

    /**
     * A resolver of names: asked by OpenEx (without an archive), FileExists, FileExistsEx and FileExistsInArchives for
     * the name they are given. It writes another name into `other` (`size` bytes) and answers nonzero for that one to
     * be looked for instead. It is called from any thread and by several at once. A name of the code of the interface
     * is only ever changed into another such name. The bytes of a file are never changed. A file asked for by its number
     * has its digits for a name, both ways; without a storage, the name the archives know it by when there is one.
     */
    using NAME_RESOLVER = int32_t (*)(const char* name, char* other, uint32_t size);
    enum { NAME_RESOLVER_SIZE = 260 };
    /** Null: none. Returns once no thread is inside the resolver it replaces; never to be called from a resolver. */
    static void SetNameResolver(NAME_RESOLVER resolver);
    /**
     * A provider of files that are in no archive and on no disk: asked by the same four functions after the resolver, with the name
     * the resolver gave, before the disk and the archives. It answers nonzero when the file is its own, after one call of `write`
     * with all of its bytes, or none for an empty file; `write` is null when only its presence is asked. It is called from any thread
     * and by several at once, never for the code of the interface and never for what it, or the resolver, asks itself.
     */
    using FILE_PROVIDER = int32_t (*)(const char* name, void (*write)(void* user, const void* bytes, uint32_t size), void* user);
    /** Null: none. Returns once no thread is inside the provider it replaces; never to be called from a provider or a resolver. */
    static void SetFileProvider(FILE_PROVIDER provider);
    /** The calling thread asks for names as they are, of the disk and the archives only (true), until it says false. Answers what it said before. */
    static bool SetRawNames(bool raw);
    /**
     * The calling thread takes files from the archives, the folders opened as archives and StorageFiles only (true), until it says
     * false: never a file loose beside the client, nor one of the provider. Names are ASCII, without ":" or "..", and start with no separator: another is not found. The
     * resolver is asked as usual, and what it asks itself is not held to this. Answers what it said before.
     */
    static bool SetArchivesOnly(bool only);
    /**
     * Whether the last OpenEx of this thread that failed did so for a file that is there, in the storage or in a loose folder over it, and
     * whose bytes cannot be had: held by another program, cut or damaged. False for one that nothing has.
     */
    static bool WasUnreadable();
    /**
     * The names right inside `folder`, "" for the top one, in all the open archives, the folders opened as archives and StorageFiles,
     * each once whatever its case: the files a read finds there, and the folders. An archive or a storage tells its names by its own
     * list, so one without a list tells none. The lists are read at each call. `callback` runs once all is read. False when no archive
     * is open and no storage is mounted, and for a folder no name can start with.
     */
    static bool ListFolder(const char* folder, void (*callback)(const char* name, bool isFolder, void* param), void* param);

    uint8_t unused_0000[1];
};

namespace System_SFile2 {

struct SFileFatalInfo {
    bool m_fatal;

    SFileFatalInfo();
};

struct FileHashEntry {
    std::string m_path;
    SFILE_TYPE m_type;
};

struct FileHashCompare {
    size_t operator()(const std::string& key) const;
    bool operator()(const std::string& key1, const std::string& key2) const;
};

using FileHash = std::map<std::string, FileHashEntry, FileHashCompare>;

using SOUNDCACHECALLBACK = bool (*)(const void* data, uint32_t size, Toundra::Memory::TempBuffer<uint8_t, 0x400000>* buffer);

struct ScanDirCookie {
    uint32_t unused_0000;
    const char* m_root;
    uint32_t m_rootLength;
    const char* m_prefix;
};

extern char s_dataPath[260];
extern char s_dataPath2[260];
extern bool s_checkDisk;
extern uint32_t s_directAccess;
extern uint32_t s_useOldFindFile;
extern char s_hashedBasePath[260];
extern Toundra::Lock::Event s_asyncOpenEvent;
extern Toundra::Lock::Mutex s_soundCacheLock;
extern Toundra::Lock::Mutex s_asyncOpenLock;
extern System_SFile::ARCHIVEREC* s_soundCacheArchive;
extern bool s_fileHashBuilt;
extern std::deque<std::string> s_asyncOpenQueue;
extern Toundra::Lock::RMutex s_fileHashLock;
extern FileHash s_fileHash;
extern Toundra::Thread::LocalObject<SFileFatalInfo> s_fatalInfo;
extern Toundra::Memory::TempBuffer<uint8_t, 0x400000>* s_soundCacheBuffer;
extern volatile int32_t s_soundCacheStop;
extern volatile int32_t s_soundCacheStopped;
extern SOUNDCACHECALLBACK s_soundCacheCallback;

void BuildFileSystemHash();
bool InitSoundCache(SOUNDCACHECALLBACK callback);
bool ShutdownSoundCache();
uint32_t SoundCacheThread(void* param);
bool VerifyAndCacheFile(const char* name);
bool WriteSoundCacheFile(const char* name, const void* data, uint32_t size);
/// The archives and the disk are asked for this very name, then StorageFiles for the file it stands for, digits being a number there.
/// `place` may be null; it is filled for a file StorageFiles finds. One of the loose folders over a storage is an SFILE_PLAIN at its path.
bool FindNamedFile(const char* name, char* path, uint32_t size, uint32_t flags, SFILE_TYPE* type, System_SFile::ARCHIVEREC** archive, StorageFiles::Place* place);
bool OldFindFile(const char* name, char* path, uint32_t size, uint32_t flags, SFILE_TYPE* type);
bool QueueAsyncOpen(const char* name);
bool ScanDirForFileSystemHash(const char* directory);

}

/** While it lives, a read of this thread that fails says so to its caller, instead of ending the program. It puts back what held before. */
class SFileFailingReads {
    public:
    SFileFailingReads();
    ~SFileFailingReads();
    SFileFailingReads(const SFileFailingReads&) = delete;
    SFileFailingReads& operator=(const SFileFailingReads&) = delete;

    private:
    bool m_before;
};

int32_t STORMAPI SFileCloseFile(SFileImpl* file);
uint32_t STORMAPI SFileGetFileSize(SFileImpl* file, uint32_t* sizeHigh);
int32_t STORMAPI SFileAuthenticateArchiveEx(SArchive* archive, uint32_t* result, const uint8_t* modulus, uint32_t modulusSize, const uint8_t* exponent, uint32_t exponentSize);
int32_t STORMAPI SFileCloseArchive(SArchive* archive);
int32_t STORMAPI SFileLoadFileEx(SArchive* archive, const char* name, void** data, uint32_t* size, uint32_t extra, uint32_t flags, SOVERLAPPED* overlapped);
int32_t STORMAPI SFileOpenArchive(const char* path, int32_t priority, uint32_t flags, SArchive** archive);
int32_t STORMAPI SFileUnloadFile(void* data);
int32_t STORMAPI SFileOpenFile(FileKey file, SFileImpl** result);
int32_t STORMAPI SFileReadFile(SFileImpl* file, void* buffer, uint32_t count, uint32_t* bytesRead, SOVERLAPPED* overlapped, uint32_t unused);
