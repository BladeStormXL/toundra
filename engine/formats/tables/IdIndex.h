#pragma once

#include <algorithm>
#include <bit>
#include <cstdint>
#include <numeric>
#include <span>
#include <utility>
#include <vector>

namespace Formats {

/**
 * From the id of a row to its position: a plain array when the ids are few and close to each other; a bit for each id when they are many;
 * else the ids sorted, unless `Build` is told to keep the bits. Built once, then read from any thread. When two rows have the same id,
 * the first one answers.
 */
class IdIndex {
    public:
    static constexpr uint32_t NONE = 0xFFFFFFFF;

    /// Ids up to `spread` apart are never searched for, however few they are: a byte for each four numbers from the first id to the last.
    void Build(std::span<const uint32_t> ids, uint64_t spread = 0) {
        *this = IdIndex();
        if (ids.empty()) {
            return;
        }
        const auto [low, high] = std::minmax_element(ids.begin(), ids.end());
        const uint64_t span = static_cast<uint64_t>(*high) - *low + 1;
        this->m_first = *low;
        if (span <= MOST_PLAIN && span <= static_cast<uint64_t>(ids.size()) * 4 + 1024) {
            this->m_dense.assign(static_cast<size_t>(span), NONE);
            for (size_t row = ids.size(); row-- > 0;) {
                this->m_dense[ids[row] - *low] = static_cast<uint32_t>(row);
            }
        } else if (span <= std::max(static_cast<uint64_t>(ids.size()) * 32, spread)) {
            this->BuildGroups(ids, span);
        } else {
            this->m_sorted.reserve(ids.size());
            for (size_t row = 0; row < ids.size(); ++row) {
                this->m_sorted.emplace_back(ids[row], static_cast<uint32_t>(row));
            }
            std::sort(this->m_sorted.begin(), this->m_sorted.end());
        }
    }

    /// The position of the row, or NONE.
    uint32_t Find(uint32_t id) const {
        const uint32_t slot = id - this->m_first; // an id below the first one wraps far beyond the last
        if (!this->m_dense.empty()) {
            return slot < this->m_dense.size() ? this->m_dense[slot] : NONE;
        }
        if (!this->m_groups.empty()) {
            const uint32_t place = this->PlaceOf(slot);
            return place == NONE || this->m_rows.empty() ? place : this->m_rows[place];
        }
        const auto found = std::lower_bound(this->m_sorted.begin(), this->m_sorted.end(), std::pair<uint32_t, uint32_t>(id, 0));
        return found != this->m_sorted.end() && found->first == id ? found->second : NONE;
    }

    /// The bytes it holds.
    size_t Size() const {
        return std::span(this->m_dense).size_bytes() + std::span(this->m_groups).size_bytes() + std::span(this->m_rows).size_bytes() + std::span(this->m_sorted).size_bytes();
    }

    /// Gives an id the index already has another row. An id it does not have is left alone.
    void Set(uint32_t id, uint32_t row) {
        const uint32_t slot = id - this->m_first;
        if (!this->m_dense.empty()) {
            if (slot < this->m_dense.size() && this->m_dense[slot] != NONE) {
                this->m_dense[slot] = row;
            }
            return;
        }
        if (!this->m_groups.empty()) {
            const uint32_t place = this->PlaceOf(slot);
            if (place == NONE || (this->m_rows.empty() && place == row)) {
                return;
            }
            if (this->m_rows.empty()) {
                this->m_rows.resize(this->m_count);
                std::iota(this->m_rows.begin(), this->m_rows.end(), 0u);
            }
            this->m_rows[place] = row;
            return;
        }
        const auto found = std::lower_bound(this->m_sorted.begin(), this->m_sorted.end(), std::pair<uint32_t, uint32_t>(id, 0));
        if (found != this->m_sorted.end() && found->first == id) {
            found->second = row;
        }
    }

    private:
    /// The most ids the plain array is for: 256 KB.
    static constexpr uint32_t MOST_PLAIN = 65536;
    static constexpr uint32_t GROUP = 32;

    /// Which of the ids that follow each other a row has, and how many the groups before this one have.
    struct Group {
        uint32_t held = 0;
        uint32_t before = 0;
    };

    void BuildGroups(std::span<const uint32_t> ids, uint64_t span) {
        this->m_groups.resize(static_cast<size_t>((span + GROUP - 1) / GROUP));
        bool inOrder = true;
        for (size_t row = 0; row < ids.size(); ++row) {
            const uint32_t slot = ids[row] - this->m_first;
            this->m_groups[slot / GROUP].held |= 1u << (slot % GROUP);
            inOrder = inOrder && (row == 0 || ids[row - 1] < ids[row]);
        }
        for (Group& group : this->m_groups) {
            group.before = this->m_count;
            this->m_count += static_cast<uint32_t>(std::popcount(group.held));
        }
        // Rows in the order of their ids need no list: the place of the id is that of the row.
        if (!inOrder) {
            this->m_rows.resize(this->m_count);
            for (size_t row = ids.size(); row-- > 0;) {
                this->m_rows[this->PlaceOf(ids[row] - this->m_first)] = static_cast<uint32_t>(row);
            }
        }
    }

    /// The place of an id among those the groups hold, or NONE.
    uint32_t PlaceOf(uint32_t slot) const {
        if (slot / GROUP >= this->m_groups.size()) {
            return NONE;
        }
        const Group& group = this->m_groups[slot / GROUP];
        const uint32_t bit = 1u << (slot % GROUP);
        return group.held & bit ? group.before + static_cast<uint32_t>(std::popcount(group.held & (bit - 1))) : NONE;
    }

    std::vector<uint32_t> m_dense;
    std::vector<Group> m_groups;
    std::vector<uint32_t> m_rows; ///< of each id the groups hold, in the order of the ids; empty: the place is the row
    std::vector<std::pair<uint32_t, uint32_t>> m_sorted;
    uint32_t m_first = 0;
    uint32_t m_count = 0; ///< the ids the groups hold
};

} // namespace Formats
