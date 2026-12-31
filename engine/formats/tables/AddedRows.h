#pragma once

#include "engine/formats/tables/StockRows.h"

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

namespace Formats {

/**
 * Rows that come one at a time while others are read. One thread adds; any thread finds a row by its number, without a lock and
 * without waiting. A row never moves, and there is no room for the numbers that have none.
 */
template <class Row>
class AddedRows {
    public:
    AddedRows() = default;
    AddedRows(const AddedRows&) = delete;
    AddedRows& operator=(const AddedRows&) = delete;

    // From any thread.

    const Row* Find(int32_t id) const {
        const Places* const places = this->m_places.load(std::memory_order_acquire);
        return places ? places->Find(id) : nullptr;
    }

    // For the thread that adds.

    int32_t Size() const { return static_cast<int32_t>(this->m_rows.size()); }
    const Row& At(size_t place) const { return this->m_rows[place]; }
    int32_t MaxId() const { return this->m_maxId; }

    /// A row whose number has none here yet.
    const Row& Add(const Row& row) {
        const Row& kept = this->m_rows.emplace_back(row);
        const int32_t id = StockIdOf(kept);
        this->m_maxId = id > this->m_maxId ? id : this->m_maxId;
        // Never more than half full, so that a number that is not there is known after a few steps.
        if (this->m_all.empty() || this->m_rows.size() * 2 > this->m_all.back()->rows.size()) {
            this->Grow();
        } else {
            this->m_all.back()->Put(kept);
        }
        return kept;
    }

    /// For when nobody reads.
    void Clear() {
        this->m_places.store(nullptr, std::memory_order_release);
        this->m_all.clear();
        this->m_rows.clear();
        this->m_maxId = -1;
    }

    private:
    /// The rows, each at the first free place from the one its number says.
    struct Places {
        explicit Places(size_t count) :
            rows(count) {}

        size_t First(int32_t id) const { return (static_cast<uint32_t>(id) * 0x9E3779B1u) >> (32 - std::bit_width(this->rows.size() - 1)); }
        const Row* Find(int32_t id) const {
            for (size_t place = this->First(id);; place = (place + 1) & (this->rows.size() - 1)) {
                const Row* const row = this->rows[place].load(std::memory_order_acquire);
                if (!row || StockIdOf(*row) == id) {
                    return row;
                }
            }
        }
        void Put(const Row& row) {
            size_t place = this->First(StockIdOf(row));
            while (this->rows[place].load(std::memory_order_relaxed)) {
                place = (place + 1) & (this->rows.size() - 1);
            }
            this->rows[place].store(&row, std::memory_order_release);
        }

        std::vector<std::atomic<const Row*>> rows; ///< a power of two of them
    };

    static constexpr size_t FIRST_PLACES = 256;

    /// The places before stay for who is reading them: all together they are fewer than the new ones.
    void Grow() {
        auto places = std::make_unique<Places>(this->m_all.empty() ? FIRST_PLACES : this->m_all.back()->rows.size() * 2);
        for (const Row& row : this->m_rows) {
            places->Put(row);
        }
        this->m_places.store(this->m_all.emplace_back(std::move(places)).get(), std::memory_order_release);
    }

    std::deque<Row> m_rows;
    std::vector<std::unique_ptr<Places>> m_all;
    std::atomic<const Places*> m_places = nullptr;
    int32_t m_maxId = -1;
};

} // namespace Formats
