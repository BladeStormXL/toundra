#include "engine/casc/Storage.h"
#include "engine/casc/NameHash.h"

namespace Casc {

Storage::Storage(std::unique_ptr<Source> source) : m_source(std::move(source)) {
}

bool Storage::Open(const std::string& cataloguePath, std::string& error) {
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

std::unique_ptr<PackedFile> Storage::OpenFile(const CatalogueEntry& entry) const {
    if (entry.archive == CatalogueEntry::ALONE) {
        return std::make_unique<PackedFile>(this->m_source->Open(SourceKind::Data, entry.key), entry.packedSize, entry.size, entry.key);
    }

    Archive& archive = this->m_archives[entry.archive];
    std::call_once(archive.opened, [&] { archive.file = this->m_source->Open(SourceKind::Data, this->m_catalogue.GetArchive(entry.archive)); });
    return std::make_unique<PackedFile>(archive.file.get(), entry.offset, entry.packedSize, entry.size, entry.key);
}

bool Storage::ReadFile(std::string_view name, uint32_t language, std::vector<uint8_t>& bytes) const {
    CatalogueEntry entry;

    if (!this->m_catalogue.FindName(NameHash(name), language, entry)) {
        return false;
    }

    const std::unique_ptr<PackedFile> file = this->OpenFile(entry);
    bytes.resize(entry.size);
    return file->Read(0, bytes) == ReadResult::Read;
}

} // namespace Casc
