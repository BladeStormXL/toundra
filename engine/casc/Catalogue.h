#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include "engine/casc/Bytes.h"
#include "engine/casc/LargeVector.h"
#include "engine/casc/Source.h"

namespace Casc {

/// The languages of the root file, one bit each.
enum Language : uint32_t {
    LANGUAGE_EN_US = 0x2,
    LANGUAGE_KO_KR = 0x4,
    LANGUAGE_FR_FR = 0x10,
    LANGUAGE_DE_DE = 0x20,
    LANGUAGE_ZH_CN = 0x40,
    LANGUAGE_ES_ES = 0x80,
    LANGUAGE_ZH_TW = 0x100,
    LANGUAGE_EN_GB = 0x200,
    LANGUAGE_EN_CN = 0x400,
    LANGUAGE_EN_TW = 0x800,
    LANGUAGE_ES_MX = 0x1000,
    LANGUAGE_RU_RU = 0x2000,
    LANGUAGE_PT_BR = 0x4000,
    LANGUAGE_IT_IT = 0x8000,
    LANGUAGE_PT_PT = 0x10000,
    LANGUAGE_ALL = 0x1FFF6,
};

/// The bit of a language written as "frFR"; 0 for one the format does not have.
uint32_t LanguageOf(std::string_view name);

/** A file of the storage: which it is, and where its packed bytes are. */
struct CatalogueEntry {
    /// The archive number of a file that stands alone, under its own key.
    static constexpr uint32_t ALONE = ~0u;

    uint64_t name; ///< NameHash; 0 for a file known by its number alone
    Key key;       ///< the stored file: the MD5 of its header
    uint32_t number;
    uint32_t size;
    uint32_t packedSize;
    uint32_t offset; ///< in the archive
    uint32_t archive;
    uint32_t languages;
};
static_assert(sizeof(CatalogueEntry) == 48);

/** What a catalogue was made of. */
struct CatalogueOrigin {
    Key build;
    Key cdn;

    bool operator==(const CatalogueOrigin&) const = default;
};

/**
 * Every file of one build of a storage in one table, found by the hash of its name or by its number. It is made from the lists
 * of the storage once, kept in a file, and mapped at the next start. It never changes once it is there: any thread asks it.
 *
 * Nothing in the file is trusted: Load refuses one that is not whole, and every place in it was checked when it is there.
 */
class Catalogue {
    public:
    Catalogue();
    ~Catalogue();
    Catalogue(const Catalogue&) = delete;
    Catalogue& operator=(const Catalogue&) = delete;

    /// Maps the file made before. False when it is not there, is damaged, or was made of something else.
    bool Load(const std::string& path, const CatalogueOrigin& origin);
    /// Reads the lists of the storage. False with the reason; std::bad_alloc when memory lacks.
    bool Make(const Source& source, const CatalogueOrigin& origin, std::string& error);
    /// Writes the file beside itself, then puts it in place. The client goes on without it when that fails.
    bool Save(const std::string& path) const;

    uint32_t GetCount() const { return static_cast<uint32_t>(this->m_entries.size()); }
    /// @param index  below GetCount
    CatalogueEntry GetEntry(uint32_t index) const { return this->m_entries[index]; }
    /// The files of the root file that are not here: no place of the storage has them, or their sizes cannot be right.
    uint32_t GetLeftOut() const { return this->m_leftOut; }
    /// Every language a file of the storage is for, without the files that are for all.
    uint32_t GetLanguages() const { return this->m_languages; }
    const Key& GetBuild() const { return this->m_origin.build; }

    /**
     * The file of a name, or of a number, for one language: one for a few languages goes before one for more. False when there is
     * none, or only those of other languages.
     */
    bool FindName(uint64_t name, uint32_t language, CatalogueEntry& entry) const;
    bool FindNumber(uint32_t number, uint32_t language, CatalogueEntry& entry) const;

    uint32_t GetArchiveCount() const { return static_cast<uint32_t>(this->m_archives.size()); }
    Key GetArchive(uint32_t archive) const { return this->m_archives[archive]; }

    private:
    struct Mapping;
    struct NumberRow {
        uint32_t number;
        uint32_t entry;
    };

    CatalogueOrigin m_origin;
    /// The table: one of the two holds it.
    std::unique_ptr<Mapping> m_mapping;
    LargeVector<uint8_t> m_made;
    uint32_t m_leftOut = 0;
    uint32_t m_languages = 0;
    /// Where the names whose hash starts with the same 16 bits begin; one more at the end.
    Records<uint32_t> m_starts;
    /// Those with a name first, in the order of the names.
    Records<CatalogueEntry> m_entries;
    /// In the order of the numbers.
    Records<NumberRow> m_numbers;
    Records<Key> m_archives;

    /// Takes a whole table, checked.
    bool Take(Bytes table, const CatalogueOrigin& origin);
};

} // namespace Casc
