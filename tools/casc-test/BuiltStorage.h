#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "engine/casc/Bytes.h"
#include "engine/casc/Source.h"

/** A file to put in a storage. */
struct BuiltFile {
    std::string name; ///< empty: known by its number alone
    uint32_t number;
    uint32_t languages;
    std::vector<uint8_t> bytes;
    bool isAlone = false; ///< in no archive
    bool isPacked = true;
    uint32_t blockSize = 256;
};

/// The parts of a storage a test may damage before they are sealed: every hash above them is then right.
enum class BuiltPart { Header, Root, Encoding, Index, Config };

/** The files of a storage, by kind and key, in memory. */
struct BuiltStorage {
    std::map<std::pair<Casc::SourceKind, Casc::Key>, std::vector<uint8_t>> files;
    Casc::Key build;
    Casc::Key cdn;
};

using DamageFunc = std::function<void(BuiltPart part, std::vector<uint8_t>& bytes)>;

BuiltStorage BuildStorage(const std::vector<BuiltFile>& files, uint32_t rootVersion, const DamageFunc& damage);
/// The same storage in a folder, as a web server has it.
void WriteStorage(const BuiltStorage& storage, const std::string& folder);

class BuiltSource : public Casc::Source {
    public:
    explicit BuiltSource(const BuiltStorage& storage) : m_storage(storage) {}
    bool ReadCurrent(Casc::Key& build, Casc::Key& cdn, std::string& error) override;
    std::unique_ptr<Casc::SourceFile> Open(Casc::SourceKind kind, const Casc::Key& key) const override;
    std::string Describe() const override { return "a storage in memory"; }

    private:
    const BuiltStorage& m_storage;
};
