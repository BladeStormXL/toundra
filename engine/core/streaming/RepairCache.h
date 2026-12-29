#pragma once

#include <cstdint>
#include <map>
#include "engine/core/util/Digest.h"

namespace Toundra {
namespace File {
struct StreamRecord;
}
}

namespace Toundra {
namespace Repair {

struct RepairKey {
    Toundra::Util::Digest<16> m_md5;
    int64_t m_index;

    bool operator<(const RepairKey& other) const;
};

struct RepairEntry {
    uint32_t m_offset;
    uint32_t m_size;
    void* m_data;
    bool m_valid;
    uint8_t unused_000D[3];
};

class RepairCache {
    public:
    std::map<RepairKey, RepairEntry> m_entries;
    std::map<RepairKey, RepairEntry> m_repaired;
    uint32_t m_totalSize;
    uint32_t m_repairedCount;
    uint32_t m_repairedSize;
    char m_headPath[260];
    char m_dataPath[260];

    RepairCache();
    ~RepairCache();
    bool AddEntry(const Toundra::Util::Digest<16>& md5, int64_t index, uint32_t offset, uint32_t size);
    bool Load(Toundra::File::StreamRecord* file);
};

extern RepairCache s_repairCache;

}
}
