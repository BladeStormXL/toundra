#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include "engine/casc/Bytes.h"
#include "engine/casc/LargeVector.h"

namespace Casc {

/** What became of a read. */
enum class ReadResult : uint8_t {
    Read,
    Missing, ///< the source has not the bytes: no such file, or a shorter one
    Damaged, ///< the bytes are there and are not what the storage says of them
    NoMemory, ///< too little of it is left
};

/** One file of a source, named by its key. Any thread reads it, several at once, without a lock. */
class SourceFile {
    public:
    virtual ~SourceFile() = default;
    virtual uint64_t GetSize() const = 0;
    /// Fills `out` from the byte `at` of the file. False when the file does not hold them all.
    virtual bool ReadAt(uint64_t at, std::span<uint8_t> out) const = 0;
};

enum class SourceKind : uint8_t { Config, Data, Index };

/**
 * Where the bytes of a storage come from. The files a source gives are packed and checked by who reads them: a source only
 * finds them.
 */
class Source {
    public:
    virtual ~Source() = default;
    /// Which build is the current one, in the small text a server replaces last. False with the reason.
    virtual bool ReadCurrent(Key& build, Key& cdn, std::string& error) = 0;
    /// Null when there is no such file. Any thread.
    virtual std::unique_ptr<SourceFile> Open(SourceKind kind, const Key& key) const = 0;
    /// Where it is, for people.
    virtual std::string Describe() const = 0;
};

/// A whole file of at most `most` bytes. False with the reason.
bool ReadWhole(const Source& source, SourceKind kind, const Key& key, uint64_t most, LargeVector<uint8_t>& bytes, std::string& error);

/**
 * A storage in a folder of this computer, laid out as on a web server: v2/products/<product>/versions and cdns, and the data
 * below the path that cdns gives.
 *
 * Another program may hold a file for a moment, one that looks for viruses for instance. Open waits for such a file, 300 ms at most and
 * once: the next Open of one that is still held answers at once.
 */
class FolderSource : public Source {
    public:
    /// @param folder   the folder that holds v2/products, in UTF-8
    /// @param product  empty: the only product of the folder
    FolderSource(std::string_view folder, std::string_view product);
    ~FolderSource() override;
    bool ReadCurrent(Key& build, Key& cdn, std::string& error) override;
    std::unique_ptr<SourceFile> Open(SourceKind kind, const Key& key) const override;
    std::string Describe() const override;

    private:
    struct Paths;
    std::unique_ptr<Paths> m_paths;
    std::string m_product;
};

} // namespace Casc
