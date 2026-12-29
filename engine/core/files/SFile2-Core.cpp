#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <new>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include "engine/core/files/SFile2-Core.h"
#include "engine/base/HookPoint.h"
#include "engine/core/mpq/IOMopaqUnit.h"
#include "engine/core/mpq/MPQGlobals.h"
#include "engine/core/mpq/SFile.h"
#include "engine/core/mpq/SFileArchives.h"
#include "engine/core/debug/Debug.h"
#include "engine/core/streaming/Streaming.h"
#include "engine/core/debug/ErrorStack.h"
#include "engine/core/files/ArchiveNames.h"
#include "engine/core/files/File.h"
#include "engine/core/files/StorageFiles.h"
#include "engine/core/debug/Log.h"
#include "engine/core/memory/MemoryStorm.h"
#include "engine/core/text/Path.h"
#include "engine/core/text/String.h"
#include "engine/core/threads/Thread.h"
#include "engine/core/util/Hash.h"
#include "engine/storm/storm.h"

static SFileStreamingStatus s_streamingStatus;

static std::atomic<SFile::NAME_RESOLVER> s_nameResolver;
static std::atomic<uint32_t> s_nameResolving; // threads inside the resolver, or about to enter it
static thread_local bool t_rawNames;
static thread_local bool t_doesNotWait;

static bool ResolveNameWork(const char* name, char* other) {
    if (t_rawNames || !name) {
        return false;
    }

    s_nameResolving++;
    SFile::NAME_RESOLVER resolver = s_nameResolver.load();
    bool changed = false;

    if (resolver) {
        other[0] = '\0';
        // What the resolver itself asks of the files is not resolved again.
        t_rawNames = true;
        bool archivesOnly = System_SFile::SetArchivesOnly(false);
        changed = resolver(name, other, SFile::NAME_RESOLVER_SIZE) != 0;
        System_SFile::SetArchivesOnly(archivesOnly);
        t_rawNames = false;
        other[SFile::NAME_RESOLVER_SIZE - 1] = '\0';

        // The code of the interface is taken from the archives only: its name never leads out of its folders.
        changed = changed && other[0] && (!System_SFile::IsInterfaceCodeName(name) || System_SFile::IsInterfaceCodeName(other));
    }

    s_nameResolving--;
    return changed;
}

void SFile::SetNameResolver(SFile::NAME_RESOLVER resolver) {
    s_nameResolver.store(resolver);

    // A thread that read the old one is counted: wait for it to be out before the caller unloads its code.
    while (s_nameResolving.load()) {
        std::this_thread::yield();
    }
}

static std::atomic<SFile::FILE_PROVIDER> s_fileProvider;
static std::atomic<uint32_t> s_fileProviding; // threads inside the provider, or about to enter it

namespace {

/** What a provider gave: a block of Toundra::Memory, null for an empty file. */
struct ProvidedFile {
    uint8_t* m_data = nullptr;
    uint32_t m_size = 0;
};

} // namespace

static void WriteProvidedFile(void* user, const void* bytes, uint32_t size) {
    auto* file = static_cast<ProvidedFile*>(user);

    // The whole file comes in one call: another one has nothing to add.
    if (file->m_data || !bytes || !size) {
        return;
    }

    file->m_data = static_cast<uint8_t*>(Toundra::Memory::Allocate(size, 0, __FILE__, __LINE__));
    file->m_size = size;
    memcpy(file->m_data, bytes, size);
}

static bool AskProviderWork(const char* asked, const char* name, ProvidedFile* file) {
    // The code of the interface is taken from the archives only.
    if (t_rawNames || !asked || System_SFile::IsArchivesOnlyName(asked) || (name != asked && System_SFile::IsInterfaceCodeName(name))) {
        return false;
    }

    s_fileProviding++;
    SFile::FILE_PROVIDER provider = s_fileProvider.load();
    bool provided = false;

    if (provider) {
        // What the provider itself asks of the files does not come back to it.
        t_rawNames = true;
        provided = provider(name, file ? WriteProvidedFile : nullptr, file) != 0;
        t_rawNames = false;
    }

    s_fileProviding--;

    if (!provided && file && file->m_data) {
        Toundra::Memory::Free(file->m_data);
        *file = ProvidedFile();
    }

    return provided;
}

// Whether the provider has the file, and its bytes when `file` is not null. `asked` is the name before the resolver changed it into
// `name`. One test when there is no provider.
static inline bool AskProvider(const char* asked, const char* name, ProvidedFile* file) {
    return s_fileProvider.load(std::memory_order_relaxed) && AskProviderWork(asked, name, file);
}

namespace {

/** A file that is asked for, once the resolver has had its word: what to look for. */
class WantedFile {
    public:
    /** The resolver has nothing to say of a file asked of one archive. */
    explicit WantedFile(FileKey asked, bool isResolved = true) {
        this->Set(asked, this->m_askedDigits);
        this->m_asked = this->m_text;

        if (isResolved && s_nameResolver.load(std::memory_order_relaxed) && *this->m_asked && ResolveNameWork(this->m_asked, this->m_other)) {
            this->Set(this->m_other, this->m_digits);
        }
    }

    WantedFile(const WantedFile&) = delete;
    WantedFile& operator=(const WantedFile&) = delete;

    /// Null for a file to look for by its number.
    const char* GetName() const { return this->m_name; }
    /// The name, else the digits of the number.
    const char* GetText() const { return this->m_text; }

    bool IsProvided(ProvidedFile* file) const { return *this->m_asked && AskProvider(this->m_asked, this->m_text, file); }

    /// Where it is, but for one that is provided.
    bool Find(char* path, uint32_t size, uint32_t flags, SFILE_TYPE* type, System_SFile::ARCHIVEREC** archive, StorageFiles::Place* place) const {
        if (this->m_name) {
            return *this->m_name && System_SFile2::FindNamedFile(this->m_name, path, size, flags, type, archive, place);
        }

        return this->m_number && FindStored(FileKey(this->m_number), path, size, type, place);
    }

    static bool FindStored(FileKey file, char* path, uint32_t size, SFILE_TYPE* type, StorageFiles::Place* place) {
        StorageFiles::Place stored;

        if (!StorageFiles::Find(file, stored)) {
            return false;
        }

        const bool isLoose = !stored.loosePath.empty();
        Toundra::String::Copy(path, isLoose ? stored.loosePath.c_str() : FileText(file).Get(), size);
        *type = isLoose ? SFILE_PLAIN : SFILE_STORAGE;

        if (place) {
            *place = std::move(stored);
        }

        return true;
    }

    private:
    using Digits = char[11];

    const char* m_name;
    uint32_t m_number;
    const char* m_text;
    const char* m_asked;
    Digits m_askedDigits;
    Digits m_digits;
    char m_other[SFile::NAME_RESOLVER_SIZE];

    void Set(FileKey file, Digits& digits) {
        this->m_name = file.GetName();
        this->m_number = file.GetNumber();

        if (this->m_number && !StorageFiles::IsOpen()) {
            this->m_name = ArchiveNames::Find(this->m_number);
        }

        if (!this->m_name) {
            strcpy(digits, FileText(file).Get());
        }

        this->m_text = this->m_name ? this->m_name : digits;
    }
};

} // namespace

FileIdentity SFile::Identify(FileKey file) {
    if (!StorageFiles::IsOpen()) {
        const char* const name = file.IsNumber() ? ArchiveNames::Find(file.GetNumber()) : file.GetName();
        return { name, name ? 0 : file.GetNumber() };
    }

    if (!file.GetName()) {
        return { nullptr, file.GetNumber() };
    }

    const WantedFile wanted(file);
    char path[260];
    SFILE_TYPE type;
    StorageFiles::Place place;
    const bool isKnown = !wanted.IsProvided(nullptr) && wanted.Find(path, sizeof(path), 0, &type, nullptr, &place);
    return { file.GetName(), isKnown ? place.number : 0 };
}

Whereabouts SFile::WhereIs(FileKey file, uint32_t* number) {
    const WantedFile wanted(file);

    if (wanted.IsProvided(nullptr)) {
        return Whereabouts::Here;
    }

    char path[260];
    SFILE_TYPE type;
    StorageFiles::Place place;

    if (!wanted.Find(path, sizeof(path), 0, &type, nullptr, &place)) {
        return Whereabouts::Unknown;
    }

    if (number) {
        *number = place.number;
    }

    return type != SFILE_STORAGE || StorageFiles::IsHere(place.entry) ? Whereabouts::Here : Whereabouts::NotHere;
}

bool SFile::IsHere(const SFileImpl* file) {
    Casc::CatalogueEntry stored;
    return !StorageFiles::HasServer() || file->m_type != SFILE_STORAGE || !StorageFiles::FindStored(FileKey(file->m_number), stored) || StorageFiles::IsHere(stored);
}

StorageFiles::Arrival SFile::Bring(FileKey file, Casc::Priority priority) {
    uint32_t number = 0;
    Casc::CatalogueEntry stored;

    if (!StorageFiles::HasServer() || SFile::WhereIs(file, &number) != Whereabouts::NotHere || !StorageFiles::FindStored(FileKey(number), stored)) {
        return {};
    }

    return StorageFiles::Bring({ &stored, 1 }, priority);
}

void SFile::DoNotWait(SFileImpl* file) {
    Casc::CatalogueEntry stored;

    if (StorageFiles::HasServer() && file->m_type == SFILE_STORAGE && file->m_waits && StorageFiles::FindStored(FileKey(file->m_number), stored)) {
        file->m_packed = StorageFiles::OpenFile(stored, Casc::WhenAbsent::Answer);
        file->m_waits = false;
    }
}

bool SFile::SetWaits(bool waits) {
    return !std::exchange(t_doesNotWait, !waits);
}

bool SFile::BringForLater(FileKey file) {
    uint32_t number = 0;
    Casc::CatalogueEntry stored;
    return StorageFiles::HasServer() && SFile::WhereIs(file, &number) == Whereabouts::NotHere && StorageFiles::FindStored(FileKey(number), stored) && StorageFiles::BringForLater(stored);
}

std::string SFile::NameOf(FileKey file) {
    const char* const name = file.IsNumber() ? SFile::Identify(file).name : file.GetName();
    return name ? name : StorageFiles::NameOf(file.GetNumber());
}

void SFile::SetFileProvider(SFile::FILE_PROVIDER provider) {
    s_fileProvider.store(provider);

    while (s_fileProviding.load()) {
        std::this_thread::yield();
    }
}

bool SFile::SetRawNames(bool raw) {
    bool before = t_rawNames;
    t_rawNames = raw;
    return before;
}

bool SFile::SetArchivesOnly(bool only) {
    return System_SFile::SetArchivesOnly(only);
}

/** Whether what is asked of the archives only may have this name: ASCII, and inside the folder it is asked in. */
static bool IsArchiveName(const char* name) {
    if (name[0] == '\\' || name[0] == '/' || strchr(name, ':') || strstr(name, "..")) {
        return false;
    }

    return std::all_of(name, name + strlen(name), [](char c) { return static_cast<uint8_t>(c) < 0x80; });
}

uint32_t SFile::s_locale;

char SFile::m_basePath[260];
/// The error of Storm is one for all the threads.
static thread_local bool s_wasUnreadable;

char System_SFile2::s_dataPath[260];

char System_SFile2::s_dataPath2[260];

bool System_SFile2::s_checkDisk = true;

uint32_t System_SFile2::s_directAccess = 1;

uint32_t System_SFile2::s_useOldFindFile;

char System_SFile2::s_hashedBasePath[260];

Toundra::Lock::Event System_SFile2::s_asyncOpenEvent;

Toundra::Lock::Mutex System_SFile2::s_soundCacheLock;

Toundra::Lock::Mutex System_SFile2::s_asyncOpenLock;

System_SFile::ARCHIVEREC* System_SFile2::s_soundCacheArchive;

bool System_SFile2::s_fileHashBuilt;

std::deque<std::string> System_SFile2::s_asyncOpenQueue;

Toundra::Lock::RMutex System_SFile2::s_fileHashLock;

System_SFile2::FileHash System_SFile2::s_fileHash;

Toundra::Thread::LocalObject<System_SFile2::SFileFatalInfo> System_SFile2::s_fatalInfo;

Toundra::Memory::TempBuffer<uint8_t, 0x400000>* System_SFile2::s_soundCacheBuffer;

volatile int32_t System_SFile2::s_soundCacheStop;

volatile int32_t System_SFile2::s_soundCacheStopped;

System_SFile2::SOUNDCACHECALLBACK System_SFile2::s_soundCacheCallback;

bool System_SFile2::WriteSoundCacheFile(const char* name, const void* data, uint32_t size) {
    Toundra::Lock::MutexEnter(s_soundCacheLock);

    IOMopaqUnit* file;
    bool result = Toundra::Mopaq::SFileCreateFile(s_soundCacheArchive, name, size, 0, &file);

    if (result) {
        result = Toundra::Mopaq::SFileWriteFile(file, data, size);
    }

    Toundra::Mopaq::SFileCloseFile(file);
    Toundra::Lock::MutexLeave(s_soundCacheLock);

    return result;
}

static void CoreAssertCallback(const char* expression, const char* message, const char* fileName, uint32_t lineNumber) {
    if (*message) {
        SErrDisplayError(0, fileName, lineNumber, message, 0, 1, 0x11111111);
    } else {
        SErrDisplayError(0, fileName, lineNumber, expression, 0, 1, 0x11111111);
    }
}

int32_t SFile::Initialize() {
    Toundra::Mopaq::SFileSetThreadingMode(2);
    Toundra::Debug::SetAssertHandler(CoreAssertCallback);
    return 1;
}

void SFile::Destroy() {
}

int32_t STORMAPI SFile::CloseArchive(SArchive* archive) {
    int32_t result = Toundra::Mopaq::SFileCloseArchive(archive->m_archive);
    delete archive;
    return result;
}

void SFile::DisableSFileCheckDisk() {
    System_SFile2::s_checkDisk = false;
}

int32_t STORMAPI SFile::EnableDirectAccess(uint32_t access) {
    System_SFile2::s_directAccess = (access & 1) != 0;

    if (access & 2) {
        System_SFile2::s_directAccess |= 2;
    }

    Toundra::Mopaq::SFileEnableDirectAccess(access);

    return 1;
}

bool STORMAPI SFile::FileGetIsLocalAmount(FileKey file, int64_t& local, int64_t& total) {
    Casc::CatalogueEntry stored;

    if (StorageFiles::FindStored(file, stored)) {
        local += StorageFiles::IsHere(stored) ? stored.size : 0;
        total += stored.size;
        return true;
    }

    const char* const name = SFile::Identify(file).name;
    return name && Toundra::Mopaq::SFileGetIsLocalAmount(name, local, total);
}

int32_t STORMAPI SFile::GetActualFileName(SFileImpl* file, char* buffer, uint32_t size) {
    const char* name = static_cast<const char*>(file->m_actualName);

    if (!name) {
        name = file->m_name;
    }

    Toundra::String::Copy(buffer, name, size);

    return 1;
}

int32_t STORMAPI SFile::GetBasePath(char* buffer, uint32_t bufferchars) {
    Toundra::String::Copy(buffer, SFile::m_basePath, bufferchars);
    return 1;
}

const char* SFile::GetDataPath() {
    return System_SFile2::s_dataPath;
}

int32_t STORMAPI SFile::OpenArchive(const char* archivename, int32_t priority, uint32_t flags, SArchive** archive) {
    int32_t result = 0;
    Toundra::File::SetLastErrorStack(nullptr);

    *archive = new (0u, __FILE__, __LINE__) SArchive;
    (*archive)->m_archive = nullptr;

    System_SFile::ARCHIVEREC* handle;

    if (Toundra::String::EqualI(Toundra::String::FindExtension(archivename), "mpq")) {
        (*archive)->m_type = SARCHIVE_MPQ;
        result = Toundra::Mopaq::SFileOpenArchive(archivename, priority, flags, &handle);
        (*archive)->m_archive = handle;

        if (result) {
            fprintf(stderr, "archive %s opened\n", archivename);
            return result;
        }
    }

    delete *archive;
    *archive = nullptr;
    SErrSetLastError(Toundra::Mopaq::SFileGetLastError());

    return result;
}

int32_t STORMAPI SFile::OpenPathAsArchive(SArchive* archive, const char* path, int32_t priority, uint32_t flags, SArchive** result) {
    *result = new (0u, __FILE__, __LINE__) SArchive;
    (*result)->m_archive = nullptr;

    System_SFile::ARCHIVEREC* handle;
    int32_t opened = Toundra::Mopaq::SFileOpenArchiveView(archive->m_archive, path, priority, &handle);
    (*result)->m_archive = handle;

    if (!opened) {
        delete *result;
        *result = nullptr;
    }

    return opened;
}

int32_t STORMAPI SFile::SetBasePath(const char* path) {
    Toundra::String::Copy(SFile::m_basePath, path, sizeof(SFile::m_basePath));
    uint32_t length = Toundra::String::Length(SFile::m_basePath);

    if (SFile::m_basePath[0]) {
        char last = SFile::m_basePath[length - 1];

        if (last != '\\' && last != '/') {
            Toundra::String::Append(SFile::m_basePath, "\\", sizeof(SFile::m_basePath));
        }
    }

    Toundra::Mopaq::SFileSetBasePath(path);

    return 1;
}

int32_t STORMAPI SFile::SetDataPath(const char* path) {
    Toundra::String::Copy(System_SFile2::s_dataPath, path, sizeof(System_SFile2::s_dataPath));
    uint32_t length = Toundra::String::Length(System_SFile2::s_dataPath);

    if (System_SFile2::s_dataPath[0]) {
        char last = System_SFile2::s_dataPath[length - 1];

        if (last != '\\' && last != '/') {
            Toundra::String::Append(System_SFile2::s_dataPath, "\\", sizeof(System_SFile2::s_dataPath));
        }
    }

    return 1;
}

int32_t STORMAPI SFile::SetDataPathAlternate(const char* path) {
    Toundra::String::Copy(System_SFile2::s_dataPath2, path, sizeof(System_SFile2::s_dataPath2));
    uint32_t length = Toundra::String::Length(System_SFile2::s_dataPath2);

    if (System_SFile2::s_dataPath2[0]) {
        char last = System_SFile2::s_dataPath2[length - 1];

        if (last != '\\' && last != '/') {
            Toundra::String::Append(System_SFile2::s_dataPath2, "\\", sizeof(System_SFile2::s_dataPath2));
        }
    }

    return 1;
}

void SFile::SetStreamingStatus(bool enabled, bool initialized, bool flag2, bool flag3, uint32_t build) {
    if (enabled) {
        s_streamingStatus.m_enabled = enabled;
    }

    if (initialized) {
        s_streamingStatus.m_initialized = initialized;
    }

    if (flag2) {
        s_streamingStatus.m_flag2 = flag2;
    }

    if (flag3) {
        s_streamingStatus.m_flag3 = flag3;
    }

    if (build) {
        s_streamingStatus.m_build = build;
    }
}

int32_t STORMAPI SFile::InitializeStreaming(const char* mfilPath) {
    Toundra::File::SetLastErrorStack(nullptr);
    return Toundra::Streaming::InitializeStreaming(mfilPath, nullptr, nullptr, nullptr, false);
}

int32_t SFile::IsStreamingMode() {
    return Toundra::Streaming::IsStreamingMode();
}

int32_t SFile::IsTrial() {
    return CheckIfStreamingAndTrial();
}

void STORMAPI SFile::SetFilePriority(SFileImpl* file, int32_t urgent, int32_t unused) {
}

void STORMAPI SFile::SetReadFatal(bool fatal) {
    static_cast<System_SFile2::SFileFatalInfo&>(System_SFile2::s_fatalInfo).m_fatal = fatal;
}

SFileFailingReads::SFileFailingReads() : m_before(static_cast<System_SFile2::SFileFatalInfo&>(System_SFile2::s_fatalInfo).m_fatal) {
    SFile::SetReadFatal(false);
}

SFileFailingReads::~SFileFailingReads() {
    SFile::SetReadFatal(m_before);
}

const char* SFile::GetErrorDetails() {
    return Toundra::Debug::ErrorStackAsText(Toundra::File::GetLastErrorStack());
}

System_SFile2::SFileFatalInfo::SFileFatalInfo() {
    this->m_fatal = true;
}

size_t System_SFile2::FileHashCompare::operator()(const std::string& key) const {
    const char* str = key.c_str();

    if (str) {
        return Toundra::Util::Hash32I(str, static_cast<uint32_t>(strlen(str)));
    }

    return Toundra::Util::Hash32I(nullptr, 0);
}

bool System_SFile2::FileHashCompare::operator()(const std::string& key1, const std::string& key2) const {
    const char* str1 = key1.c_str();
    const char* str2 = key2.c_str();

    if (str1 == str2) {
        return false;
    }

    if (!str1) {
        return true;
    }

    if (str2) {
        return _stricmp(str1, str2) < 0;
    }

    return false;
}

int32_t STORMAPI SFile::SetFilePointer(SFileImpl* file, int32_t distance, int32_t* distanceHigh, uint32_t method) {
    int32_t result = 0;
    Toundra::Lock::MutexEnter(file->m_lock->m_mutex);

    switch (file->m_type) {
        case SFILE_PLAIN: {
            int32_t whence = method;

            if (method >= 2) {
                whence = method == 2 ? 2 : -1;
            }

            Toundra::File::SetPos(file->m_stream, distance, whence);

            int64_t position;

            if (Toundra::File::GetPos(file->m_stream, &position)) {
                result = static_cast<int32_t>(position);
            }

            break;
        }

        case SFILE_PAQ:
        case SFILE_OLD_SFILE: {
            result = Toundra::Mopaq::SFileSetFilePointer(file->m_file, distance, distanceHigh, method);
            break;
        }

        case SFILE_MEMORY:
        case SFILE_STORAGE: {
            // From the start, from here or from the end, never before the start.
            if (method <= 2) {
                const int64_t from = method == 0 ? 0 : method == 1 ? file->m_position : file->m_size;
                file->m_position = static_cast<uint32_t>(std::max<int64_t>(from + distance, 0));
            }

            result = file->m_position;
            break;
        }

        default: {
            break;
        }
    }

    Toundra::Lock::MutexLeave(file->m_lock->m_mutex);

    return result;
}

int32_t STORMAPI SFile::Unload(void* buffer) {
    Toundra::Memory::Free(buffer);
    return 1;
}

bool System_SFile2::OldFindFile(const char* name, char* path, uint32_t size, uint32_t flags, SFILE_TYPE* type) {
    Toundra::File::FileInfo info;

    Toundra::String::Copy(path, SFile::m_basePath, size);
    Toundra::String::Append(path, name, size);

    if (Toundra::File::GetFileInfo(path, &info) && info.m_regularFile) {
        *type = SFILE_PLAIN;
        return true;
    }

    const char* filename = Toundra::String::FindReverse(name, '\\', 0x7FFFFFFF);

    if (filename) {
        Toundra::String::Copy(path, SFile::m_basePath, size);
        Toundra::String::Append(path, filename + 1, size);

        if (Toundra::File::GetFileInfo(path, &info) && info.m_regularFile) {
            *type = SFILE_PLAIN;
            return true;
        }
    }

    Toundra::String::Copy(path, SFile::m_basePath, size);
    Toundra::String::Append(path, s_dataPath, size);
    Toundra::String::Append(path, name, size);

    if (Toundra::File::GetFileInfo(path, &info)) {
        if (info.m_regularFile) {
            *type = SFILE_PLAIN;
            return true;
        }

        return false;
    }

    Toundra::String::Append(path, ".bz", size);

    if (Toundra::File::GetFileInfo(path, &info)) {
        if (info.m_regularFile) {
            *type = SFILE_COMPRESSED;
            return true;
        }

        return false;
    }

    if (SFile::m_basePath[0]) {
        Toundra::String::Copy(path, s_dataPath, size);
        Toundra::String::Append(path, name, size);

        if (Toundra::File::GetFileInfo(path, &info) && info.m_regularFile) {
            *type = SFILE_PLAIN;
            return true;
        }

        Toundra::String::Append(path, ".bz", size);

        if (Toundra::File::GetFileInfo(path, &info) && info.m_regularFile) {
            *type = SFILE_COMPRESSED;
            return true;
        }
    }

    Toundra::String::Copy(path, SFile::m_basePath, size);
    Toundra::String::Append(path, s_dataPath, size);
    Toundra::String::Append(path, name, size);
    Toundra::String::Append(path, ".MPQ", size);

    if (Toundra::File::GetFileInfo(path, &info)) {
        if (info.m_regularFile) {
            *type = SFILE_PAQ;
            return true;
        }

        return false;
    }

    if (s_dataPath2[0]) {
        Toundra::String::Copy(path, SFile::m_basePath, size);
        Toundra::String::Append(path, s_dataPath2, size);
        Toundra::String::Append(path, name, size);

        if (Toundra::File::GetFileInfo(path, &info)) {
            if (info.m_regularFile) {
                *type = SFILE_PLAIN;
                return true;
            }

            return false;
        }
    }

    if (!s_checkDisk) {
        flags &= ~3u;
    }

    if (Toundra::Mopaq::SFileFileExists(nullptr, name, flags, nullptr)) {
        Toundra::String::Copy(path, name, size);
        *type = SFILE_OLD_SFILE;
        return true;
    }

    SErrSetLastError(STORM_ERROR_FILE_NOT_FOUND);

    return false;
}

HOOK_KEPT // whether an archive is signed by its author
int32_t STORMAPI SFileAuthenticateArchiveEx(SArchive* archive, uint32_t* result, const uint8_t* modulus, uint32_t modulusSize, const uint8_t* exponent, uint32_t exponentSize) {
    Toundra::Mopaq::AuthResult authResult;
    bool success = Toundra::Mopaq::SFileAuthenticateArchiveEx(reinterpret_cast<System_SFile::ARCHIVEREC*>(archive), &authResult, modulus, modulusSize, exponent, exponentSize, "ARCHIVE");
    *result = authResult;

    if (!success) {
        SErrSetLastError(Toundra::Mopaq::SFileGetLastError());
    }

    return success;
}

int32_t STORMAPI SFileCloseArchive(SArchive* archive) {
    return Toundra::Mopaq::SFileCloseArchive(reinterpret_cast<System_SFile::ARCHIVEREC*>(archive));
}

int32_t STORMAPI SFile::FileExistsInArchives(FileKey file) {
    const WantedFile wanted(file);

    if (wanted.IsProvided(nullptr)) {
        return 1;
    }

    StorageFiles::Place place;
    const char* const name = wanted.GetName();
    int32_t result = (name && Toundra::Mopaq::SFileFileExists(nullptr, name, 0, nullptr)) || StorageFiles::Find(wanted.GetText(), place);

    if (result) {
        SErrSetLastError(STORM_ERROR_FILE_NOT_FOUND);
    }

    return result;
}

int32_t STORMAPI SFileLoadFileEx(SArchive* archive, const char* name, void** data, uint32_t* size, uint32_t extra, uint32_t flags, SOVERLAPPED* overlapped) {
    StorageFiles::Place place;

    if (!archive && StorageFiles::Find(name, place)) {
        const bool raw = SFile::SetRawNames(true);
        const int32_t read = SFile::ReadFile(nullptr, name, data, size, extra, flags, overlapped);
        SFile::SetRawNames(raw);
        return read;
    }

    bool result = Toundra::Mopaq::SFileLoadFile(reinterpret_cast<System_SFile::ARCHIVEREC*>(archive), name, data, size, extra, flags);

    if (!result) {
        SErrSetLastError(Toundra::Mopaq::SFileGetLastError());
    }

    return result;
}

int32_t STORMAPI SFileOpenArchive(const char* path, int32_t priority, uint32_t flags, SArchive** archive) {
    System_SFile::ARCHIVEREC* result;

    if (!Toundra::Mopaq::SFileOpenArchive(path, priority, flags, &result)) {
        SErrSetLastError(Toundra::Mopaq::SFileGetLastError());
        return 0;
    }

    *archive = reinterpret_cast<SArchive*>(result);
    return 1;
}

int32_t STORMAPI SFileUnloadFile(void* data) {
    return Toundra::Mopaq::SFileUnloadFile(data);
}

SFileImpl::SFileImpl(SFILE_TYPE type) {
    this->m_lock = new (0u, __FILE__, __LINE__) SFileLock();
    this->m_lock->unused_0018 = 0;
    this->m_stream = nullptr;
    this->m_archive = nullptr;
    this->m_name = nullptr;
    this->m_number = 0;
    this->m_data = nullptr;
    this->m_file = nullptr;
    this->m_waits = true;
    this->unused_0024 = 0;
    this->m_actualName = nullptr;
    this->unused_0028 = 0;
    this->m_type = type;
}

SFileImpl::~SFileImpl() {
    Toundra::Memory::Free(this->m_name);
    Toundra::Memory::Free(this->m_actualName);
    Toundra::Memory::Free(this->m_data);

    if (this->m_lock) {
        delete this->m_lock;
    }
}

SFileLock::SFileLock() {
    Toundra::Lock::MutexCreate(this->m_mutex);
}

SFileLock::~SFileLock() {
    Toundra::Lock::MutexDestroy(this->m_mutex);
}

int32_t STORMAPI SFileReadFile(SFileImpl* file, void* buffer, uint32_t count, uint32_t* bytesRead, SOVERLAPPED* overlapped, uint32_t unused) {
    Toundra::File::SetLastErrorStack(nullptr);

    if (overlapped) {
        return 0;
    }

    if (!count) {
        if (bytesRead) {
            *bytesRead = 0;
        }

        return 1;
    }

    switch (file->m_type) {
        case SFILE_PLAIN: {
            Toundra::Lock::MutexEnter(file->m_lock->m_mutex);

            int32_t read = count;

            if (Toundra::File::Read(file->m_stream, buffer, &read)) {
                if (bytesRead) {
                    *bytesRead = read;
                }

                if (read == static_cast<int32_t>(count)) {
                    Toundra::Lock::MutexLeave(file->m_lock->m_mutex);
                    return 1;
                }
            }

            SErrSetLastError(STORM_ERROR_HANDLE_EOF);
            Toundra::Lock::MutexLeave(file->m_lock->m_mutex);

            return 0;
        }

        case SFILE_COMPRESSED:
        case SFILE_PAQ:
        case SFILE_OLD_SFILE: {
            int32_t result = 0;
            uint32_t read = 0;

            Toundra::Lock::MutexEnter(file->m_lock->m_mutex);
            Toundra::File::SetLastError(0);

            if (Toundra::Mopaq::SFileReadFile(file->m_file, buffer, count, &read)) {
                if (bytesRead) {
                    *bytesRead = read;
                }

                if (read == count) {
                    result = 1;
                    Toundra::Lock::MutexLeave(file->m_lock->m_mutex);
                    return result;
                }
            } else {
                bool fatal = static_cast<System_SFile2::SFileFatalInfo&>(System_SFile2::s_fatalInfo).m_fatal;
                Toundra::Debug::ErrorStackRecord* stack = Toundra::File::GetLastErrorStack();

                if ((!stack || !stack->FindCategoryCode(1, 10)) && fatal) {
                    bool stormError = SErrGetLastError() != 0;
                    char message[256];
                    SErrGetErrorStr(SErrGetLastError(), message, sizeof(message));

                    if (stack->FindCategory(21)) {
                        const char* format = stormError ? "Failed to read data from the network. Please check your Internet connection and try again.\n\nDebug Details:\n\n%sStorm Error Msg:%s" : "Failed to read data from the network. Please check your Internet connection and try again.\n\nDebug Details:\n\n%s";
                        SErrDisplayAppFatal(format, Toundra::Debug::ErrorStackAsText(stack), message);
                    }

                    const char* format = stormError ? "Failed to read file %s.\n\nDebug Details:\n\n%sStorm Error Msg:%s" : "Failed to read file %s.\n\nDebug Details:\n\n%s";
                    SErrDisplayAppFatal(format, file->m_name, Toundra::Debug::ErrorStackAsText(stack), message);
                }
            }

            SErrSetLastError(STORM_ERROR_HANDLE_EOF);
            Toundra::Lock::MutexLeave(file->m_lock->m_mutex);

            return result;
        }

        case SFILE_ZIP_FILE:
        case SFILE_MEMORY: {
            uint32_t available = file->m_position >= file->m_size ? 0 : file->m_size - file->m_position;
            uint32_t read = std::min(available, count);

            if (read) {
                Toundra::String::MemCopy(buffer, file->m_data + file->m_position, read);
                file->m_position += read;
            }

            if (bytesRead) {
                *bytesRead = read;
            }

            if (read != count) {
                SErrSetLastError(STORM_ERROR_HANDLE_EOF);
            }

            return read == count;
        }

        case SFILE_STORAGE: {
            Toundra::Lock::ScopedMutex lock(file->m_lock->m_mutex);
            const uint32_t available = file->m_position >= file->m_size ? 0 : file->m_size - file->m_position;
            const uint32_t read = std::min(available, count);

            const Casc::ReadResult result = read ? file->m_packed->Read(file->m_position, { static_cast<uint8_t*>(buffer), read }) : Casc::ReadResult::Read;

            // Said to the caller, who has another way or shows the file as missing: a storage is damaged one file at a time.
            if (result != Casc::ReadResult::Read) {
                if (bytesRead) {
                    *bytesRead = 0;
                }

                if (result == Casc::ReadResult::NotHere) {
                    Casc::CatalogueEntry stored;

                    // Who opened it on a thread that waits has it come by another way.
                    if (t_doesNotWait && StorageFiles::FindStored(FileKey(file->m_number), stored)) {
                        StorageFiles::BringForLater(stored);
                    }

                    SErrSetLastError(STORM_ERROR_NOT_READY);
                    return 0;
                }

                fprintf(stderr, "storage: %s cannot be read\n", file->m_name);
                SErrSetLastError(result == Casc::ReadResult::NoMemory ? STORM_ERROR_NOT_ENOUGH_MEMORY : STORM_ERROR_FILE_CORRUPTED);
                return 0;
            }

            file->m_position += read;

            if (bytesRead) {
                *bytesRead = read;
            }

            if (read != count) {
                SErrSetLastError(STORM_ERROR_HANDLE_EOF);
            }

            return read == count;
        }

        default: {
            return 0;
        }
    }
}

int32_t STORMAPI SFileCloseFile(SFileImpl* file) {
    if (file) {
        if (file->m_stream) {
            Toundra::File::Close(file->m_stream);
        }

        if (file->m_file) {
            Toundra::Mopaq::SFileCloseFile(file->m_file);
        }

        if (file->m_archive) {
            if (file->m_archive->m_archive) {
                Toundra::Mopaq::SFileCloseArchive(file->m_archive->m_archive);
            }

            delete file->m_archive;
        }

        delete file;
    }

    return 1;
}

uint32_t STORMAPI SFileGetFileSize(SFileImpl* file, uint32_t* sizeHigh) {
    switch (file->m_type) {
        case SFILE_PLAIN: {
            Toundra::File::FileInfo info;

            if (!file->m_stream || !Toundra::File::GetFileInfo(file->m_stream, &info)) {
                return 0;
            }

            if (sizeHigh) {
                *sizeHigh = static_cast<uint32_t>(info.m_size >> 32);
            }

            return static_cast<uint32_t>(info.m_size);
        }

        case SFILE_COMPRESSED:
        case SFILE_MEMORY:
        case SFILE_STORAGE: {
            if (sizeHigh) {
                *sizeHigh = 0;
            }

            return file->m_size;
        }

        case SFILE_PAQ:
        case SFILE_OLD_SFILE: {
            return Toundra::Mopaq::SFileGetFileSize(file->m_file, sizeHigh);
        }

        default: {
            return 0;
        }
    }
}

bool System_SFile2::QueueAsyncOpen(const char* name) {
    Toundra::Lock::MutexEnter(s_asyncOpenLock);
    s_asyncOpenQueue.push_back(std::string(name, strlen(name)));
    Toundra::Lock::MutexLeave(s_asyncOpenLock);
    Toundra::Lock::EventSet(s_asyncOpenEvent);

    return true;
}

void SFile::RebuildHash() {
    Toundra::Lock::MutexEnter(System_SFile2::s_fileHashLock.m_mutex);
    System_SFile2::s_fileHash.clear();
    System_SFile2::s_fileHashBuilt = false;
    Toundra::Lock::MutexLeave(System_SFile2::s_fileHashLock.m_mutex);
}

void SFile::LookAgain(const char* name) {
    Toundra::Lock::MutexEnter(System_SFile2::s_fileHashLock.m_mutex);

    // Not read yet: the file will be found with the others.
    if (System_SFile2::s_fileHashBuilt) {
        const std::string path = std::string(Toundra::File::IsDirectory(System_SFile2::s_hashedBasePath) ? System_SFile2::s_hashedBasePath : ".\\") + name;
        const auto found = System_SFile2::s_fileHash.find(name);
        Toundra::File::FileInfo info;

        if (Toundra::File::GetFileInfo(path.c_str(), &info) && info.m_regularFile) {
            if (found == System_SFile2::s_fileHash.end()) {
                System_SFile2::s_fileHash.emplace(name, System_SFile2::FileHashEntry{ path, SFILE_PLAIN });
            }
        } else if (found != System_SFile2::s_fileHash.end() && Toundra::String::EqualI(found->second.m_path.c_str(), path.c_str())) {
            System_SFile2::s_fileHash.erase(found);
        }
    }

    Toundra::Lock::MutexLeave(System_SFile2::s_fileHashLock.m_mutex);
}

bool System_SFile2::ScanDirForFileSystemHash(const char* directory) {
    char path[512];
    Toundra::String::MakeBackslashPath(directory, path, sizeof(path));
    Toundra::String::ForceTrailingSeparator(path, sizeof(path), '\\');

    ScanDirCookie cookie;
    cookie.unused_0000 = 1;
    cookie.m_root = path;
    cookie.m_rootLength = Toundra::String::Length(path);
    cookie.m_prefix = "";

    return Toundra::File::ProcessDirFast(path, &cookie, Toundra::Streaming::ScanDirectoryForManifest, false);
}

void System_SFile2::BuildFileSystemHash() {
    Toundra::String::Copy(s_hashedBasePath, SFile::m_basePath, sizeof(s_hashedBasePath));

    const char* root = SFile::m_basePath;

    if (!Toundra::File::IsDirectory(SFile::m_basePath)) {
        root = ".";
    }

    if (Toundra::File::IsDirectory(root)) {
        ScanDirForFileSystemHash(root);
    }

    char path[512];
    Toundra::String::Copy(path, root, sizeof(path));
    Toundra::String::Append(path, s_dataPath, sizeof(path));

    if (Toundra::File::IsDirectory(path)) {
        ScanDirForFileSystemHash(path);
    }

    if (s_dataPath2[0]) {
        Toundra::String::Copy(path, s_dataPath2, sizeof(path));

        if (Toundra::File::IsDirectory(path)) {
            ScanDirForFileSystemHash(path);
        }
    }

    s_fileHashBuilt = true;
    Toundra::Log::Flush(0);
}

bool System_SFile2::FindNamedFile(const char* name, char* path, uint32_t size, uint32_t flags, SFILE_TYPE* type, System_SFile::ARCHIVEREC** archive, StorageFiles::Place* place) {
    if (System_SFile::ArchivesOnly() && !IsArchiveName(name)) {
        return false;
    }

    // The code of the interface is not taken loose from the disk, by any of the ways below: only the archives are asked.
    bool archivesOnly = System_SFile::IsArchivesOnlyName(name);

    if (archivesOnly) {
        flags &= ~3u;
    } else {
        flags |= s_directAccess;
    }

    if (archive) {
        *archive = nullptr;
    }

    if (!archivesOnly && (s_useOldFindFile || (name[0] == '\\' && name[1] == '\\') || name[1] == ':')) {
        return OldFindFile(name, path, size, flags, type);
    }

    if (flags & 3) {
        bool found = false;
        Toundra::Lock::MutexEnter(s_fileHashLock.m_mutex);

        if (!s_fileHashBuilt) {
            Toundra::Lock::MutexLeave(s_fileHashLock.m_mutex);
            Toundra::Lock::MutexEnter(s_fileHashLock.m_mutex);
            BuildFileSystemHash();
            Toundra::Lock::MutexLeave(s_fileHashLock.m_mutex);
            Toundra::Lock::MutexEnter(s_fileHashLock.m_mutex);
        }

        FileHash::iterator it = s_fileHash.end();

        if (flags & 2) {
            it = s_fileHash.find(std::string(Toundra::String::FindFilename(name)));
        }

        if (it == s_fileHash.end()) {
            it = s_fileHash.find(std::string(name));

            if (it == s_fileHash.end() && !Toundra::String::Equal(s_hashedBasePath, SFile::m_basePath)) {
                char fullPath[260];
                Toundra::String::Copy(fullPath, SFile::m_basePath, sizeof(fullPath));
                Toundra::String::Append(fullPath, name, sizeof(fullPath));
                it = s_fileHash.find(std::string(fullPath));
            }
        }

        if (it != s_fileHash.end()) {
            Toundra::String::Copy(path, it->second.m_path.c_str(), size);
            *type = it->second.m_type;
            found = true;
        }

        Toundra::Lock::MutexLeave(s_fileHashLock.m_mutex);

        if (found) {
            return true;
        }
    }

    if (!s_checkDisk) {
        flags &= ~3u;
    }

    System_SFile::ARCHIVEREC* found;

    if (Toundra::Mopaq::SFileFileExists(nullptr, name, flags, &found)) {
        if (archive) {
            *archive = found;
        }

        Toundra::String::Copy(path, name, size);
        *type = SFILE_OLD_SFILE;

        return true;
    }

    return WantedFile::FindStored(name, path, size, type, place);
}

int32_t STORMAPI SFile::FileExistsEx(FileKey file, uint32_t flags) {
    const WantedFile wanted(file);
    char path[260];
    SFILE_TYPE type;

    return wanted.IsProvided(nullptr) || wanted.Find(path, sizeof(path), flags, &type, nullptr, nullptr);
}

bool SFile::WasUnreadable() {
    return s_wasUnreadable;
}

int32_t STORMAPI SFile::OpenEx(SArchive* archive, FileKey file, uint32_t flags, SFileImpl** result) {
    const WantedFile wanted(file, !archive);
    const char* const name = wanted.GetText();
    ProvidedFile provided;

    if (!archive && wanted.IsProvided(&provided)) {
        *result = new (0u, __FILE__, __LINE__) SFileImpl(SFILE_MEMORY);
        (*result)->m_name = Toundra::String::Duplicate(name);
        (*result)->m_data = provided.m_data;
        (*result)->m_size = provided.m_size;
        (*result)->m_position = 0;
        return 1;
    }

    Toundra::File::SetLastErrorStack(nullptr);

    if (CheckIfStreamingAndTrial() && System_SFile2::s_soundCacheArchive && Toundra::String::FindI(name, ".wav", 0x7FFFFFFF)) {
        *result = new (0u, __FILE__, __LINE__) SFileImpl(SFILE_OLD_SFILE);

        Toundra::Lock::MutexEnter(System_SFile2::s_soundCacheLock);
        int32_t opened = Toundra::Mopaq::SFileOpenFileEx(System_SFile2::s_soundCacheArchive, name, 0, &(*result)->m_file);
        Toundra::Lock::MutexLeave(System_SFile2::s_soundCacheLock);

        if (opened) {
            return 1;
        }

        if (*result) {
            delete *result;
        }

        *result = nullptr;
        System_SFile2::QueueAsyncOpen(name);
    }

    *result = nullptr;
    s_wasUnreadable = false;

    System_SFile::ARCHIVEREC* handle = nullptr;
    SFILE_TYPE type;
    char path[260];
    StorageFiles::Place place;

    if (!archive) {
        if (!wanted.Find(path, sizeof(path), flags, &type, &handle, &place)) {
            SErrSetLastError(STORM_ERROR_FILE_NOT_FOUND);
            return 0;
        }
    } else if (archive->m_type == SARCHIVE_MPQ) {
        handle = archive->m_archive;
        type = SFILE_OLD_SFILE;
    } else if (archive->m_type == SARCHIVE_ZIP) {
        handle = archive->m_archive;
        type = SFILE_ZIP_FILE;
    } else {
        return 0;
    }

    int32_t opened = 0;
    *result = new (0u, __FILE__, __LINE__) SFileImpl(type);
    (*result)->m_number = place.number;

    switch (type) {
        case SFILE_PLAIN: {
            if (!Toundra::File::Open(path, 0x1005, (*result)->m_stream)) {
                goto fail;
            }

            (*result)->m_name = Toundra::String::Duplicate(path);
            opened = 2;
            break;
        }

        case SFILE_COMPRESSED:
        case SFILE_PAQ:
        case SFILE_ZIP_FILE: {
            break;
        }

        case SFILE_OLD_SFILE: {
            if (!Toundra::Mopaq::SFileOpenFileEx(handle, name, handle ? 0 : flags, &(*result)->m_file)) {
                goto fail;
            }

            (*result)->m_name = Toundra::String::Duplicate(name);
            opened = 1;
            break;
        }

        case SFILE_STORAGE: {
            (*result)->m_waits = StorageFiles::HasServer() && !t_doesNotWait;
            (*result)->m_packed = StorageFiles::OpenFile(place.entry, t_doesNotWait ? Casc::WhenAbsent::Answer : Casc::WhenAbsent::Wait);

            // Before its size is told: who opens a file takes the memory for it, then reads it.
            if ((*result)->m_packed->Check() != Casc::ReadResult::Read) {
                fprintf(stderr, "storage: %s cannot be read\n", name);
                goto fail;
            }

            (*result)->m_name = Toundra::String::Duplicate(name);
            (*result)->m_size = place.entry.size;
            (*result)->m_position = 0;
            opened = 1;
            break;
        }

        default: {
            return 0;
        }
    }

    if (!(flags & 0x20000)) {
        return opened;
    }

    (*result)->m_size = SFileGetFileSize(*result, nullptr);
    (*result)->m_data = static_cast<uint8_t*>(Toundra::Memory::Allocate((*result)->m_size, 0, __FILE__, __LINE__));

    if (!SFileReadFile(*result, (*result)->m_data, (*result)->m_size, nullptr, nullptr, 0)) {
        goto fail;
    }

    (*result)->m_type = SFILE_MEMORY;
    (*result)->m_position = 0;
    (*result)->m_packed.reset();

    return opened;

fail:
    if (*result) {
        delete *result;
    }

    *result = nullptr;
    s_wasUnreadable = type == SFILE_STORAGE || !place.loosePath.empty();

    if (s_wasUnreadable) {
        SErrSetLastError(STORM_ERROR_FILE_CORRUPTED);
    }

    return 0;
}

int32_t STORMAPI SFile::FileExists(FileKey file) {
    return SFile::FileExistsEx(file, 0);
}

int32_t STORMAPI SFile::ReadFile(SArchive* archive, FileKey asked, void** data, uint32_t* size, uint32_t extra, uint32_t flags, SOVERLAPPED* overlapped) {
    SFileImpl* file;
    int32_t result = SFile::OpenEx(archive, asked, flags, &file);

    if (!result) {
        return result;
    }

    uint32_t fileSize = SFileGetFileSize(file, nullptr);

    // The size comes from the archive: with the extra bytes it may be more than 32 bits hold.
    if (extra > UINT32_MAX - fileSize) {
        SFileCloseFile(file);
        return 0;
    }

    uint8_t* buffer = static_cast<uint8_t*>(Toundra::Memory::Allocate(fileSize + extra));

    if (overlapped) {
        file->unused_0024 = 1;
    }

    if (!SFileReadFile(file, buffer, fileSize, size, overlapped, 0)) {
        Toundra::Memory::Free(buffer, 0, __FILE__, __LINE__);
        SFileCloseFile(file);
        return 0;
    }

    if (extra) {
        Toundra::String::MemFill(buffer + fileSize, extra, 0);
    }

    *data = buffer;

    if (size) {
        *size = fileSize;
    }

    if (!overlapped) {
        SFileCloseFile(file);
    }

    return 1;
}

int32_t STORMAPI SFile::List(SArchive* archive, int32_t (*callback)(const char* fileName, void* param), void* param) {
    if (archive->m_type != SARCHIVE_MPQ && archive->m_type != SARCHIVE_ZIP) {
        return 0;
    }

    SFileImpl* file;

    if (!SFile::OpenEx(archive, "(listfile)", 0, &file)) {
        return 0;
    }

    uint32_t size = SFileGetFileSize(file, nullptr);
    char* data = static_cast<char*>(Toundra::Memory::Allocate(size));
    uint32_t bytesRead;

    if (!SFileReadFile(file, data, size, &bytesRead, nullptr, 0)) {
        Toundra::Memory::Free(data, 0, __FILE__, __LINE__);
        SFileCloseFile(file);
        return 0;
    }

    SFileCloseFile(file);

    char* end = data + size;
    char name[512];
    char* dest = name;
    name[0] = '\0';
    bool stopped = false;

    for (char* src = data; src < end; src++) {
        char c = *src;

        if (c == '\r' || c == '\n') {
            *dest = '\0';

            if (name[0]) {
                if (!Toundra::String::EqualI(Toundra::String::FindExtension(name), "md5") && !callback(name, param)) {
                    stopped = true;
                    break;
                }

                dest = name;
            }
        } else if (dest < &name[sizeof(name) - 1]) {
            *dest++ = c;
        }
    }

    // The last name of a list that does not end with an end of line.
    if (!stopped && dest != name) {
        *dest = '\0';

        if (!Toundra::String::EqualI(Toundra::String::FindExtension(name), "md5")) {
            callback(name, param);
        }
    }

    Toundra::Memory::Free(data);

    return 1;
}

namespace {

/** The names found right inside one folder. */
struct FolderNames {
    struct Entry {
        std::string m_name;
        bool m_isFolder;
    };

    // With its last separator, in lower case; empty for the top folder.
    std::string m_prefix;
    // The folder of a view of an archive, as m_prefix is written: the list of the archive names what lies in it from the top.
    std::string m_view;
    // By the name in lower case, with a separator after the one of a folder. The first archive that has a name spells it.
    std::map<std::string, Entry> m_entries;

    static char Plain(char c) {
        return c == '/' ? '\\' : c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    }

    static std::string Plain(std::string text) {
        for (char& c : text) {
            c = Plain(c);
        }

        return text;
    }

    void Add(const std::string& name, bool isFolder) {
        this->m_entries.try_emplace(isFolder ? Plain(name) + "\\" : Plain(name), Entry{ name, isFolder });
    }

    /** A whole name of the list of an archive. */
    static int32_t AddListed(const char* fileName, void* param) {
        auto* names = static_cast<FolderNames*>(param);

        for (const std::string* folder : { &names->m_view, &names->m_prefix }) {
            for (char c : *folder) {
                if (Plain(*fileName++) != c) {
                    return 1;
                }
            }
        }

        size_t length = strcspn(fileName, "\\/");

        if (length) {
            names->Add(std::string(fileName, length), fileName[length] != '\0');
        }

        return 1;
    }

    static bool AddOfDisk(const Toundra::File::ProcessDirParms& parms) {
        static_cast<FolderNames*>(parms.m_cookie)->Add(parms.m_filename, parms.m_isDir);
        return true;
    }

    void AddFolder(const char* path) {
        if (Toundra::File::IsDirectory(path)) {
            Toundra::File::ProcessDirFast(path, this, FolderNames::AddOfDisk, false);
        }
    }
};

/** The open archives in the order the files are looked for, held while this lives. */
struct OpenArchives {
    std::vector<System_SFile::ARCHIVEREC*> m_archives;

    OpenArchives() {
        Toundra::Lock::ScopedMutex lock(System_MPQGlobals::GetArchiveLock()->m_mutex);

        for (System_SFile::ARCHIVEREC* archive : *System_MPQGlobals::GetArchiveList()) {
            // One without a file or a folder of its own stands for the loose files of the disk.
            if (archive->externalRefs.m_value > 0 && archive->unk_0200 <= 0 && (archive->file || !archive->directPath.empty())) {
                archive->internalRefs.Increment();
                this->m_archives.push_back(archive);
            }
        }
    }

    ~OpenArchives() {
        for (System_SFile::ARCHIVEREC* archive : this->m_archives) {
            archive->RemoveInternalArchiveRef();
        }
    }

    OpenArchives(const OpenArchives&) = delete;
    OpenArchives& operator=(const OpenArchives&) = delete;
};

} // namespace

bool SFile::ListFolder(const char* folder, void (*callback)(const char* name, bool isFolder, void* param), void* param) {
    if (!IsArchiveName(folder)) {
        return false;
    }

    FolderNames names;
    names.m_prefix = FolderNames::Plain(folder);

    if (!names.m_prefix.empty() && names.m_prefix.back() != '\\') {
        names.m_prefix += '\\';
    }

    {
        OpenArchives open;
        SFileFailingReads failing;

        if (open.m_archives.empty() && !StorageFiles::IsMounted()) {
            return false;
        }

        for (System_SFile::ARCHIVEREC* record : open.m_archives) {
            if (record->file) {
                SArchive archive = { SARCHIVE_MPQ, record->parent ? record->parent : record };
                names.m_view = FolderNames::Plain(record->directPath);
                SFile::List(&archive, FolderNames::AddListed, &names);
                continue;
            }

            std::string path = record->directPath + names.m_prefix;
            path.pop_back();
            char absolute[260];

            if (path.size() >= sizeof(absolute)) {
                continue;
            }

            if (Toundra::File::GetRootChars(path.c_str())) {
                Toundra::String::Copy(absolute, path.c_str(), sizeof(absolute));
            } else {
                System_SFile::ConvertRelativePathName(path.c_str(), absolute);
            }

            names.AddFolder(absolute);
        }

        for (const std::string& loose : StorageFiles::GetLooseFolders()) {
            std::string path = loose + names.m_prefix;
            path.pop_back();
            names.AddFolder(path.c_str());
        }

        names.m_view.clear();
        StorageFiles::ListStored(names.m_prefix, FolderNames::AddListed, &names);
    }

    // Only what a read finds: a list may name a file its archive has not, or one that an archive looked at first says is deleted.
    bool archivesOnly = SFile::SetArchivesOnly(true);

    for (auto it = names.m_entries.begin(); it != names.m_entries.end();) {
        char path[260];
        SFILE_TYPE type;
        std::string name = names.m_prefix + it->second.m_name;
        bool there = it->second.m_isFolder ? IsArchiveName(name.c_str()) : System_SFile2::FindNamedFile(name.c_str(), path, sizeof(path), 0, &type, nullptr, nullptr);
        it = there ? std::next(it) : names.m_entries.erase(it);
    }

    SFile::SetArchivesOnly(archivesOnly);

    for (const auto& [plain, entry] : names.m_entries) {
        callback(entry.m_name.c_str(), entry.m_isFolder, param);
    }

    return true;
}

int32_t STORMAPI SFile::LoadFile(FileKey file, void** buffer, uint32_t* bytes, uint32_t extraBytes, SOVERLAPPED* overlapped) {
    return SFile::ReadFile(nullptr, file, buffer, bytes, extraBytes, 0, overlapped);
}

int32_t STORMAPI SFileOpenFile(FileKey file, SFileImpl** result) {
    return SFile::OpenEx(nullptr, file, 0, result);
}

int32_t STORMAPI SFile::FileIsLocal(FileKey file, int32_t flags) {
    const char* const name = SFile::Identify(file).name;
    return name ? Toundra::Mopaq::SFileFileIsLocal(name, flags) : static_cast<int32_t>(SFILE_LOCAL_YES);
}

int32_t STORMAPI SFile::FileIsLocal(SFileImpl* file, int32_t flags) {
    return Toundra::Mopaq::SFileFileIsLocal(file->m_file, flags);
}

int32_t STORMAPI SFile::MakeFileLocal(FileKey file, int32_t priority, bool wait) {
    // A file by its number alone is in no archive that is streamed.
    const char* const name = SFile::Identify(file).name;
    return name && Toundra::Mopaq::SFileMakeFileLocal(name, priority, wait);
}

int32_t STORMAPI SFile::MakeFileLocal(SFileImpl* file, int32_t priority, bool wait) {
    // A file of the disk or of a provider is here already.
    return !file->m_file || Toundra::Mopaq::SFileMakeFileLocal(file->m_file->GetPath(), priority, wait);
}

bool System_SFile2::VerifyAndCacheFile(const char* name) {
    void* data = nullptr;

    if (!s_soundCacheCallback) {
        return false;
    }

    uint32_t size;
    bool result = Toundra::Mopaq::SFileLoadFile(nullptr, name, &data, &size, 0, 0);

    if (result) {
        result = s_soundCacheCallback(data, size, s_soundCacheBuffer);

        if (result) {
            result = WriteSoundCacheFile(name, s_soundCacheBuffer->m_data, s_soundCacheBuffer->m_count);
        }
    }

    if (data) {
        Toundra::Mopaq::SFileUnloadFile(data);
    }

    return result;
}

bool System_SFile2::ShutdownSoundCache() {
    if (!s_soundCacheArchive) {
        return false;
    }

    Toundra::Mopaq::SFileCloseArchive(s_soundCacheArchive);

    delete s_soundCacheBuffer;

    s_soundCacheStop = 1;
    Toundra::Lock::EventSet(s_asyncOpenEvent);

    while (!s_soundCacheStopped) {
        Toundra::Thread::Sleep(10);
    }

    Toundra::Lock::EventDestroy(s_asyncOpenEvent);
    Toundra::Lock::MutexDestroy(s_asyncOpenLock);
    Toundra::Lock::MutexDestroy(s_soundCacheLock);

    return true;
}

uint32_t System_SFile2::SoundCacheThread(void* param) {
    while (!s_soundCacheStop) {
        Toundra::Lock::EventWaitForever(s_asyncOpenEvent);

        Toundra::Lock::MutexEnter(s_asyncOpenLock);
        int32_t count = s_asyncOpenQueue.size();
        Toundra::Lock::MutexLeave(s_asyncOpenLock);

        while (count > 0) {
            Toundra::Lock::MutexEnter(s_asyncOpenLock);

            std::string name = s_asyncOpenQueue.front();
            VerifyAndCacheFile(name.c_str());
            s_asyncOpenQueue.pop_front();
            count = s_asyncOpenQueue.size();

            Toundra::Lock::MutexLeave(s_asyncOpenLock);
            Toundra::Thread::Sleep(500);
        }
    }

    s_soundCacheStopped = 1;
    return 0;
}

bool System_SFile2::InitSoundCache(SOUNDCACHECALLBACK callback) {
    bool result = Toundra::Mopaq::SFileOpenArchive("Data/SoundCache.MPQ", 100, 0x10, &s_soundCacheArchive);

    if (result || (result = Toundra::Mopaq::SFileCreateArchive("Data/SoundCache.MPQ", 100, 0x10, &s_soundCacheArchive, nullptr))) {
        s_soundCacheBuffer = new (0, __FILE__, __LINE__) Toundra::Memory::TempBuffer<uint8_t, 0x400000>(0);
        s_soundCacheCallback = callback;
        Toundra::Lock::EventCreate(s_asyncOpenEvent);
        Toundra::Lock::MutexCreate(s_asyncOpenLock);
        Toundra::Lock::MutexCreate(s_soundCacheLock);
        Toundra::Thread::CreateDetached(SoundCacheThread, nullptr, nullptr);
    }

    return result;
}

