#include "game/data/cache/VolatileItems.h"
#include <set>
#include <utility>
#include "engine/platform/TimeManager.h"
#include "game/data/Tables.h"
#include "game/data/cache/DBCacheInstances.h"
#include "game/data/records/ItemRec.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/objects/Types.h"

struct ItemRange {
    uint32_t first = 0;
    uint32_t last = 0;

    bool Holds(uint32_t itemId) const { return itemId && itemId >= this->first && itemId <= this->last; }
};

static ItemRange s_range;
// The numbers of the records that wait to go. Numbers and not records: one of them may have gone another way.
static std::set<int32_t> s_leaving;
static std::set<int32_t> s_leavingNames;

bool VolatileItems::Holds(int32_t itemId) {
    return s_range.Holds(static_cast<uint32_t>(itemId));
}

void VolatileItems::SetRange(uint32_t first, uint32_t last) {
    s_range = { first, last };

    for (const int32_t itemId : g_itemDBCache.KeepOffDisk()) {
        s_leaving.insert(itemId);
    }

    for (const int32_t itemId : g_itemNameDBCache.KeepOffDisk()) {
        s_leavingNames.insert(itemId);
    }
}

void VolatileItems::Refused(int32_t itemId) {
    if (Holds(itemId)) {
        Leave(itemId);
        s_leavingNames.insert(itemId);
    }
}

void VolatileItems::Answered(int32_t itemId) {
    s_leaving.erase(itemId);
}

void VolatileItems::NameRefused(int32_t itemId) {
    if (Holds(itemId)) {
        s_leavingNames.insert(itemId);
    }
}

void VolatileItems::NameAnswered(int32_t itemId) {
    s_leavingNames.erase(itemId);
}

void VolatileItems::Leave(int32_t itemId) {
    s_leaving.insert(itemId);
}

// Without a record, the client may be waiting for a new answer, which nothing here may end.
template <class Cache>
static void Drop(Cache& cache, int32_t itemId) {
    if (cache.GetRecord(itemId, WOWGUID(), nullptr, nullptr, false)) {
        cache.Invalidate(itemId);
    }
}

void VolatileItems::TakeAway() {
    static uint32_t s_asked = 0;

    if (s_leaving.empty() && s_leavingNames.empty()) {
        return;
    }

    // One may wait for as long as the player keeps the item: its objects are looked for four times a second.
    const uint32_t now = OsGetAsyncTimeMs();

    if (now - s_asked < 250) {
        return;
    }

    s_asked = now;

    for (const int32_t itemId : std::exchange(s_leavingNames, {})) {
        Drop(g_itemNameDBCache, itemId);
    }

    std::erase_if(s_leaving, [](int32_t itemId) {
        if (ClntObjMgrHasObjectOf(TYPE_ITEM, itemId)) {
            return false;
        }

        Drop(g_itemDBCache, itemId);
        return true;
    });
}
