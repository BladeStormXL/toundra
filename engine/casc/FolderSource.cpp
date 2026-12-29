#include <chrono>
#include <filesystem>
#include <mutex>
#include <set>
#include <thread>
#include <windows.h>
#include "engine/casc/Config.h"
#include "engine/casc/DiskHandle.h"
#include "engine/casc/Source.h"
#include "engine/casc/Utf8Path.h"

namespace Casc {

namespace {

/// The small texts and the configs: more than this is none of them.
constexpr uint64_t MOST_TEXT = 16 << 20;
/// How long a file another program holds is waited for, and how often it is tried.
constexpr std::chrono::milliseconds HELD_FOR(300);
constexpr std::chrono::milliseconds HELD_STEP(10);

class DiskFile : public SourceFile {
    public:
    DiskFile(DiskHandle file, uint64_t size) : m_file(std::move(file)), m_size(size) {}

    static std::unique_ptr<SourceFile> Open(const std::filesystem::path& path) {
        DiskHandle file(path, DiskMode::Read);
        uint64_t size = 0;
        return file && file.GetSize(size) ? std::make_unique<DiskFile>(std::move(file), size) : nullptr;
    }

    uint64_t GetSize() const override { return this->m_size; }

    ReadResult ReadAt(uint64_t at, std::span<uint8_t> out) const override {
        return Fits(this->m_size, at, out.size()) && this->m_file.ReadAt(at, out) ? ReadResult::Read : ReadResult::Missing;
    }

    private:
    DiskHandle m_file;
    uint64_t m_size;
};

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

    if (file->ReadAt(0, bytes) != ReadResult::Read) {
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

    if (file->ReadAt(0, bytes) != ReadResult::Read) {
        error = "the file " + key.Text() + " cannot be read";
        return false;
    }

    return true;
}

} // namespace Casc
