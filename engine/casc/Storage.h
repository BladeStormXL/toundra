#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>
#include "engine/casc/Catalogue.h"
#include "engine/casc/PackedFile.h"
#include "engine/casc/Source.h"

namespace Casc {

/**
 * A storage in Blizzard's network format (TACT): files found by their name or by their number, for one language, read by any
 * number of threads at once. It knows nothing of what the files are.
 */
class Storage {
    public:
    /// The name of the file that lists the names of the others, one on each line.
    static constexpr std::string_view NAME_LIST = "(listfile)";
    /// How long an archive that could not be opened is taken as missing before it is tried again.
    static constexpr std::chrono::milliseconds TRY_AGAIN = std::chrono::milliseconds(250);

    explicit Storage(std::unique_ptr<Source> source);

    /**
     * Finds the current build and has its catalogue: from the file at `cataloguePath`, which is made, or made again, when it does
     * not fit. Empty: no file is read or written. When the lists of the current build cannot be had, the last build the source kept stands
     * for it. False with the reason.
     */
    bool Open(const std::string& cataloguePath, std::string& error);

    const Catalogue& GetCatalogue() const { return this->m_catalogue; }
    /// Whether Open read the lists of the storage, not the file made before.
    bool WasCatalogueMade() const { return this->m_wasMade; }
    std::string Describe() const { return this->m_source->Describe(); }

    /// A file of the catalogue, never null; its Check says whether it can be read. The storage outlives it.
    std::unique_ptr<PackedFile> OpenFile(const CatalogueEntry& entry, WhenAbsent absent = WhenAbsent::Wait) const;
    /// Whether the bytes of a file of the catalogue are on this computer, without asking its disk. Any thread, without a lock.
    bool IsHere(const CatalogueEntry& entry) const { return this->m_source->IsHere(this->PlaceOf(entry)); }
    StoredPlace PlaceOf(const CatalogueEntry& entry) const;
    /// A whole file, for one language. False when it is not there or not whole.
    bool ReadFile(std::string_view name, uint32_t language, std::vector<uint8_t>& bytes) const;

    private:
    /// Opened for the first of its files that is asked for, and kept.
    struct Archive {
        /// `file`, once it is there.
        std::atomic<const SourceFile*> opened = nullptr;
        /// Of all that follows.
        std::mutex lock;
        std::unique_ptr<SourceFile> file;
        std::chrono::steady_clock::time_point next;
    };

    std::unique_ptr<Source> m_source;
    Catalogue m_catalogue;
    mutable std::vector<Archive> m_archives;
    bool m_wasMade = false;

    bool TakeCatalogue(const std::string& cataloguePath, std::string& error);
    bool TakeBuild(const CatalogueOrigin& origin, const std::string& cataloguePath, std::string& error);
    const SourceFile* OpenArchive(uint32_t number) const;
};

} // namespace Casc
