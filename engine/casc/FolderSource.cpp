#include <algorithm>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <set>
#include <thread>
#include <windows.h>
#include "engine/casc/Config.h"
#include "engine/casc/Source.h"
#include "engine/casc/Utf8Path.h"

namespace Casc {

namespace {

/// The small texts and the configs: more than this is none of them.
constexpr uint64_t MOST_TEXT = 16 << 20;
/// How long a file another program holds is waited for, and how often it is tried.
constexpr std::chrono::milliseconds HELD_FOR(300);
constexpr std::chrono::milliseconds HELD_STEP(10);

/// What a read waits on when the system does not answer at once: one for each thread, for all its reads.
class ReadEvent {
    public:
    ReadEvent() : m_event(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~ReadEvent() { CloseHandle(this->m_event); }
    ReadEvent(const ReadEvent&) = delete;
    ReadEvent& operator=(const ReadEvent&) = delete;
    HANDLE Get() const { return this->m_event; }

    private:
    HANDLE m_event;
};

class DiskFile : public SourceFile {
    public:
    explicit DiskFile(HANDLE file, uint64_t size) : m_file(file), m_size(size) {}
    ~DiskFile() override { CloseHandle(this->m_file); }
    DiskFile(const DiskFile&) = delete;
    DiskFile& operator=(const DiskFile&) = delete;

    static std::unique_ptr<SourceFile> Open(const std::filesystem::path& path) {
        // Overlapped: the system runs the reads of a file opened without it one after the other, whatever threads ask.
        const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
        LARGE_INTEGER size;

        if (file == INVALID_HANDLE_VALUE) {
            return nullptr;
        }

        if (!GetFileSizeEx(file, &size)) {
            CloseHandle(file);
            return nullptr;
        }

        return std::make_unique<DiskFile>(file, static_cast<uint64_t>(size.QuadPart));
    }

    uint64_t GetSize() const override { return this->m_size; }

    bool ReadAt(uint64_t at, std::span<uint8_t> out) const override {
        thread_local const ReadEvent s_event;

        if (!Fits(this->m_size, at, out.size())) {
            return false;
        }

        while (!out.empty()) {
            OVERLAPPED place = {};
            place.Offset = static_cast<DWORD>(at);
            place.OffsetHigh = static_cast<DWORD>(at >> 32);
            place.hEvent = s_event.Get();
            const DWORD wanted = static_cast<DWORD>(std::min<size_t>(out.size(), 1u << 30));
            DWORD read = 0;

            if (!ReadFile(this->m_file, out.data(), wanted, nullptr, &place) && GetLastError() != ERROR_IO_PENDING) {
                return false;
            }

            if (!GetOverlappedResult(this->m_file, &place, &read, TRUE) || !read) {
                return false;
            }

            at += read;
            out = out.subspan(read);
        }

        return true;
    }

    private:
    HANDLE m_file;
    uint64_t m_size;
};

/// The path of a server becomes a path below the folder: letters, digits, _ - . and / only, and no way up.
bool IsPlainPath(std::string_view path) {
    const auto plain = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == '/'; };
    return !path.empty() && path.front() != '/' && path.find("..") == std::string_view::npos && std::ranges::all_of(path, plain);
}

bool ReadText(const std::filesystem::path& path, std::string& text, std::string& error) {
    const std::unique_ptr<SourceFile> file = DiskFile::Open(path);
    LargeVector<uint8_t> bytes;

    if (!file) {
        error = TextOf(path) + " is not there";
        return false;
    }

    if (file->GetSize() > MOST_TEXT) {
        error = TextOf(path) + " is too large";
        return false;
    }

    bytes.resize(static_cast<size_t>(file->GetSize()));

    if (!file->ReadAt(0, bytes)) {
        error = TextOf(path) + " cannot be read";
        return false;
    }

    text.assign(bytes.begin(), bytes.end());
    return true;
}

} // namespace

struct FolderSource::Paths {
    std::filesystem::path folder;
    /// Known once the current build was read.
    std::filesystem::path data;
    /// Of what follows.
    std::mutex lock;
    /// Those that were still held after the wait.
    std::set<std::pair<SourceKind, Key>> held;
};

FolderSource::FolderSource(std::string_view folder, std::string_view product) : m_paths(std::make_unique<Paths>()), m_product(product) {
    this->m_paths->folder = PathOf(folder);
}

FolderSource::~FolderSource() = default;

std::string FolderSource::Describe() const {
    return TextOf(this->m_paths->folder);
}

bool FolderSource::ReadCurrent(Key& build, Key& cdn, std::string& error) {
    const std::filesystem::path products = this->m_paths->folder / "v2" / "products";
    std::error_code failed;

    if (this->m_product.empty()) {
        for (std::filesystem::directory_iterator it(products, failed), end; !failed && it != end; it.increment(failed)) {
            if (!std::filesystem::exists(it->path() / "versions", failed)) {
                continue;
            }

            if (!this->m_product.empty()) {
                error = TextOf(products) + " holds several products: one has to be named";
                return false;
            }

            this->m_product = TextOf(it->path().filename());
        }
    }

    if (!IsPlainPath(this->m_product) || this->m_product.find('/') != std::string::npos) {
        error = this->m_product.empty() ? TextOf(products) + " holds no product" : "\"" + this->m_product + "\" is not the name of a product";
        return false;
    }

    std::string versions;
    std::string cdns;

    if (!ReadText(products / this->m_product / "versions", versions, error) || !ReadText(products / this->m_product / "cdns", cdns, error)) {
        return false;
    }

    const std::string_view path = FirstRowValue(cdns, "Path");

    if (!Key::Parse(FirstRowValue(versions, "BuildConfig"), build) || !Key::Parse(FirstRowValue(versions, "CDNConfig"), cdn)) {
        error = "the file \"versions\" of the product " + this->m_product + " names no build";
        return false;
    }

    if (!IsPlainPath(path)) {
        error = "the file \"cdns\" of the product " + this->m_product + " gives no path";
        return false;
    }

    this->m_paths->data = this->m_paths->folder / PathOf(path);
    return true;
}

std::unique_ptr<SourceFile> FolderSource::Open(SourceKind kind, const Key& key) const {
    const std::string name = key.Text();
    std::filesystem::path path = this->m_paths->data / (kind == SourceKind::Config ? "config" : "data") / name.substr(0, 2) / name.substr(2, 2) / name;

    if (kind == SourceKind::Index) {
        path += ".index";
    }

    std::unique_ptr<SourceFile> file = DiskFile::Open(path);

    if (file || GetLastError() != ERROR_SHARING_VIOLATION) {
        return file;
    }

    const std::pair one(kind, key);

    if (const std::scoped_lock lock(this->m_paths->lock); this->m_paths->held.contains(one)) {
        return nullptr;
    }

    const auto end = std::chrono::steady_clock::now() + HELD_FOR;

    do {
        std::this_thread::sleep_for(HELD_STEP);
        file = DiskFile::Open(path);
    } while (!file && GetLastError() == ERROR_SHARING_VIOLATION && std::chrono::steady_clock::now() < end);

    if (!file) {
        const std::scoped_lock lock(this->m_paths->lock);
        this->m_paths->held.insert(one);
    }

    return file;
}

bool ReadWhole(const Source& source, SourceKind kind, const Key& key, uint64_t most, LargeVector<uint8_t>& bytes, std::string& error) {
    const std::unique_ptr<SourceFile> file = source.Open(kind, key);

    if (!file || !file->GetSize() || file->GetSize() > most) {
        error = "the file " + key.Text() + (file ? " has a wrong size" : " is not there");
        return false;
    }

    bytes.resize(static_cast<size_t>(file->GetSize()));

    if (!file->ReadAt(0, bytes)) {
        error = "the file " + key.Text() + " cannot be read";
        return false;
    }

    return true;
}

} // namespace Casc
