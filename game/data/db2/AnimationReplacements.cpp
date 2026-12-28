#include "game/data/db2/AnimationReplacements.h"
#include <algorithm>
#include <tuple>
#include "engine/console/IConsole.h"
#include "game/data/Tables.h"
#include "game/data/db2/AnimationReplacementRows.h"

namespace {

struct Pair {
    uint32_t setId;
    uint32_t sourceId;
    uint32_t rowId;
    uint32_t playedId;

    bool operator<(const Pair& other) const {
        return std::tie(this->setId, this->sourceId, this->rowId) < std::tie(other.setId, other.sourceId, other.rowId);
    }
};

/// The pairs that ask nothing, by their set and their source. Where a set has two for one source, the first row is found.
std::vector<Pair> s_pairs;
uint32_t s_leftOut = 0;

uint32_t OfSet(uint32_t setId, uint32_t anim) {
    const auto pair = std::lower_bound(s_pairs.begin(), s_pairs.end(), Pair{ setId, anim, 0, 0 });
    return pair != s_pairs.end() && pair->setId == setId && pair->sourceId == anim ? pair->playedId : anim;
}

} // namespace

void AnimationReplacements::Load() {
    s_pairs.clear();
    s_leftOut = 0;

    for (const AnimReplacementRow& row : g_table<AnimReplacementRow>.Rows()) {
        if (row.conditions) {
            s_leftOut++;
        } else {
            s_pairs.push_back({ row.setId, row.sourceId, row.id, row.playedId });
        }
    }

    std::sort(s_pairs.begin(), s_pairs.end());

    if (s_leftOut) {
        ConsoleWriteA("Animations: %u replacements ask something of the unit that is not known, and are left out", WARNING_COLOR, s_leftOut);
    }
}

bool AnimationReplacements::Has(uint32_t setId) {
    return g_table<AnimReplacementSetRow>.Find(setId) != nullptr;
}

void AnimationReplacements::Sort(std::vector<uint32_t>& sets) {
    std::erase_if(sets, [](uint32_t set) { return !Has(set); });
    std::sort(sets.begin(), sets.end(), [](uint32_t one, uint32_t other) {
        return std::pair(g_table<AnimReplacementSetRow>.Find(one)->order, one) < std::pair(g_table<AnimReplacementSetRow>.Find(other)->order, other);
    });
    sets.erase(std::unique(sets.begin(), sets.end()), sets.end());
}

uint32_t AnimationReplacements::Of(std::span<const uint32_t> sets, uint32_t anim) {
    for (const uint32_t set : sets) {
        anim = OfSet(set, anim);
    }

    return anim;
}

uint32_t AnimationReplacements::LeftOut() {
    return s_leftOut;
}
