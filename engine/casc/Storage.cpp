#include "engine/casc/Storage.h"
#include "engine/casc/NameHash.h"

namespace Casc {

Storage::Storage(std::unique_ptr<Source> source) : m_source(std::move(source)) {
}

bool Storage::Open(const std::string& cataloguePath, std::string& error) {
    try {
        return this->TakeCatalogue(cataloguePath, error);
    } catch (const std::bad_alloc&) {
        error = "there is too little memory for its lists";
        return false;
    }
}

bool Storage::TakeCatalogue(const std::string& cataloguePath, std::string& error) {
    CatalogueOrigin origin;

    if (!this->m_source->ReadCurrent(origin.build, origin.cdn, error)) {
        return false;
    }

    this->m_wasMade = cataloguePath.empty() || !this->m_catalogue.Load(cataloguePath, origin);

    if (this->m_wasMade) {
        if (!this->m_catalogue.Make(*this->m_source, origin, error)) {
            return false;
        }

        if (!cataloguePath.empty()) {
            this->m_catalogue.Save(cataloguePath);
        }
    }

    this->m_archives = std::vector<Archive>(this->m_catalogue.GetArchiveCount());
    return true;
}

const SourceFile* Storage::OpenArchive(uint32_t number) const {
    Archive& archive = this->m_archives[number];

    if (const SourceFile* const file = archive.opened.load(std::memory_order_acquire)) {
        return file;
    }

    const std::scoped_lock lock(archive.lock);

    if (!archive.file && std::chrono::steady_clock::now() >= archive.next) {
        archive.file = this->m_source->Open(SourceKind::Data, this->m_catalogue.GetArchive(number));
        archive.next = std::chrono::steady_clock::now() + TRY_AGAIN;
        archive.opened.store(archive.file.get(), std::memory_order_release);
    }

    return archive.file.get();
}

std::unique_ptr<PackedFile> Storage::OpenFile(const CatalogueEntry& entry) const {
    if (entry.archive == CatalogueEntry::ALONE) {
        return std::make_unique<PackedFile>(this->m_source->Open(SourceKind::Data, entry.key), entry.packedSize, entry.size, entry.key);
    }

    return std::make_unique<PackedFile>(this->OpenArchive(entry.archive), entry.offset, entry.packedSize, entry.size, entry.key);
}

bool Storage::ReadFile(std::string_view name, uint32_t language, std::vector<uint8_t>& bytes) const {
    CatalogueEntry entry;

    if (!this->m_catalogue.FindName(NameHash(name), language, entry)) {
        return false;
    }

    const std::unique_ptr<PackedFile> file = this->OpenFile(entry);

    if (file->Check() != ReadResult::Read) {
        return false;
    }

    bytes.resize(entry.size);
    return file->Read(0, bytes) == ReadResult::Read;
}

} // namespace Casc
