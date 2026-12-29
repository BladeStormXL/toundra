#include <cstdint>
#include <map>
#include "engine/core/streaming/RepairCache.h"
#include "engine/core/files/File.h"
#include "engine/core/memory/MemoryStorm.h"
#include "engine/core/system/Process.h"
#include "engine/core/text/Path.h"

struct RepairRecord {
    Toundra::Util::Digest<16> m_md5;
    int64_t m_index;
    uint32_t m_offset;
    uint32_t m_size;
};

static void* s_reportContext;

static void (*s_reportCallback)(void* context, uint32_t count, uint32_t repaired, uint32_t size);

Toundra::Repair::RepairCache Toundra::Repair::s_repairCache;

bool Toundra::Repair::RepairKey::operator<(const RepairKey& other) const {
    if (this->m_md5 == other.m_md5) {
        return this->m_index < other.m_index;
    }

    return this->m_md5 < other.m_md5;
}

Toundra::Repair::RepairCache::~RepairCache() {
    if (s_reportCallback && this->m_repairedCount) {
        s_reportCallback(s_reportContext, this->m_entries.size(), this->m_repairedCount, this->m_repairedSize);
    }

    for (std::map<RepairKey, RepairEntry>::iterator it = this->m_entries.begin(); it != this->m_entries.end(); ++it) {
        if (it->second.m_data) {
            Toundra::Memory::Free(it->second.m_data);
        }
    }

    for (std::map<RepairKey, RepairEntry>::iterator it = this->m_repaired.begin(); it != this->m_repaired.end(); ++it) {
        if (it->second.m_data) {
            Toundra::Memory::Free(it->second.m_data);
        }
    }
}

bool Toundra::Repair::RepairCache::AddEntry(const Toundra::Util::Digest<16>& md5, int64_t index, uint32_t offset, uint32_t size) {
    RepairKey key;
    key.m_md5 = md5;
    key.m_index = index;

    if (this->m_entries.find(key) == this->m_entries.end()) {
        RepairEntry entry;
        entry.m_offset = offset;
        entry.m_size = size;
        entry.m_data = nullptr;
        entry.m_valid = true;
        this->m_entries.insert(std::pair<const RepairKey, RepairEntry>(key, entry));
        this->m_totalSize += size;
    }

    return true;
}

bool Toundra::Repair::RepairCache::Load(Toundra::File::StreamRecord* file) {
    int64_t offset = 32 * static_cast<int64_t>(this->m_entries.size());

    for (;;) {
        RepairRecord record;
        int32_t count = sizeof(record);

        if (!Toundra::File::Read(file, &record, offset, &count) || count != sizeof(record)) {
            break;
        }

        this->AddEntry(record.m_md5, record.m_index, record.m_offset, record.m_size);
        offset += sizeof(record);
    }

    return true;
}

Toundra::Repair::RepairCache::RepairCache() {
    char directory[260];
    Toundra::Process::GetProcessDirectory(directory, sizeof(directory));
    Toundra::String::JoinPath(this->m_headPath, sizeof(this->m_headPath), directory, "Data/Repair.head");
    Toundra::String::JoinPath(this->m_dataPath, sizeof(this->m_dataPath), directory, "Data/Repair.data");

    this->m_totalSize = 0;
    this->m_repairedCount = 0;
    this->m_repairedSize = 0;

    if (Toundra::File::Exists(this->m_headPath) == Toundra::File::EXISTENCE_FILE) {
        Toundra::File::StreamRecord* file = nullptr;

        if (Toundra::File::Open(this->m_headPath, 0x1001, file)) {
            this->Load(file);
            Toundra::File::Close(file);
        }
    }
}
