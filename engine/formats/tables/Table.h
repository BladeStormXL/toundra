#pragma once

#include "engine/formats/tables/IdIndex.h"
#include "engine/formats/tables/NewerRows.h"
#include "engine/formats/tables/StockRows.h"
#include "engine/formats/tables/TableFiles.h"

#include <algorithm>
#include <functional>
#include <ranges>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace Formats {

/**
 * The rows of a table of the game: those of its 3.3.5 file and those of its newer files, two whole sets. A row is as its
 * file has it, never made of both. Read once, then from any thread; a row stays where it is until the program ends,
 * unless the table is emptied once a list is made of it: see Clear.
 */
template <class Row>
class Table {
    static_assert(NamesFiles<Row> && (StockRow<Row> || NewerRow<Row>), "a row type says its files in FILES");
    static_assert(StockRow<Row> == (Row::FILES.stock != nullptr), "a row type with a 3.3.5 file has StockColumns, and one without has none");
    static_assert(NewerRow<Row> == (Row::FILES.newer != nullptr), "a row type with a newer file has NewerColumns, and one without has none");

    public:
    Table() = default;
    Table(const Table&) = delete;
    Table& operator=(const Table&) = delete;

    /// The row of a number: that of the newer file when it has one, else that of the 3.3.5 file. Null: neither has it.
    const Row* Find(int32_t id) const {
        const Row* const newer = this->FindNewer(id);
        return newer ? newer : this->FindStock(id);
    }

    /// The row one kind of file has, whatever the other says. A table without that kind of file always answers null. Of two
    /// rows of one number the 3.3.5 file means the last one, and a newer file the first.
    const Row* FindStock(int32_t id) const { return this->m_stock.Find(id); }
    const Row* FindNewer(int32_t id) const {
        if constexpr (NewerRow<Row>) {
            return this->m_newer.Find(id);
        } else {
            return nullptr;
        }
    }

    /// The rows Find can give, by place: the newer ones, then those the 3.3.5 file alone has, in the order of the files.
    int32_t Size() const {
        return static_cast<int32_t>(this->m_newer.rows.size() + (this->m_newer.rows.empty() ? this->m_stock.rows.size() : this->m_stockAlone.size()));
    }
    /// Null for a place there is not.
    const Row* At(int32_t place) const { return place >= 0 && place < this->Size() ? &this->Held(static_cast<size_t>(place)) : nullptr; }
    auto Rows() const {
        if constexpr (!StockRow<Row>) {
            return this->NewerRows();
        } else if constexpr (NewerRow<Row>) {
            return std::views::iota(0, this->Size()) | std::views::transform([this](int32_t place) -> const Row& { return this->Held(static_cast<size_t>(place)); });
        } else {
            return this->StockRows();
        }
    }

    /// All the rows of one kind of file, in its order, one after another in memory.
    std::span<const Row> StockRows() const { return this->m_stock.rows; }
    std::span<const Row> NewerRows() const { return this->m_newer.rows; }
    /// Whether a row this table gave is one of a newer file.
    bool IsNewer(const Row& row) const {
        const Row* const first = this->m_newer.rows.data();
        return !std::less<const Row*>()(&row, first) && std::less<const Row*>()(&row, first + this->m_newer.rows.size());
    }
    /// The highest number of a row, 0 when all are below; -1 without rows.
    int32_t MaxId() const { return std::max(this->m_stock.maxId, this->m_newer.maxId); }
    /// From the number of a 3.3.5 row to its place, for who does not know the type of the row.
    const IdIndex& StockIndex() const { return this->m_stock.index; }

    // For who fills the table, before anyone reads it.

    void TakeStock(Formats::StockRows<Row> read)
        requires StockRow<Row>
    {
        std::vector<uint32_t> ids;
        ids.reserve(read.rows.size());
        for (const Row& row : read.rows) {
            ids.push_back(static_cast<uint32_t>(StockIdOf(row)));
        }
        this->m_stock.texts.clear();
        this->m_stock.texts.push_back(std::move(read.texts));
        this->m_stock.Take(std::move(read.rows), ids);
        for (size_t row = 0; row < ids.size(); ++row) {
            this->m_stock.index.Set(ids[row], static_cast<uint32_t>(row));
        }
        this->Join();
    }
    void TakeNewer(Formats::NewerRows<Row> read)
        requires NewerRow<Row>
    {
        // Rows left out of the later files, and those of files read one after another, leave room nothing uses.
        read.rows.shrink_to_fit();
        this->m_newer.texts = std::move(read.texts);
        this->m_newer.Take(std::move(read.rows), read.ids);
        this->Join();
    }
    /// Leaves out the newer rows `isKept` says no for.
    template <class IsKept>
        requires NewerRow<Row>
    void KeepNewer(IsKept isKept) {
        Formats::NewerRows<Row> kept;
        for (const Row& row : this->m_newer.rows) {
            if (isKept(row)) {
                kept.rows.push_back(row);
                kept.ids.push_back(row.id);
            }
        }
        kept.texts = std::move(this->m_newer.texts);
        this->TakeNewer(std::move(kept));
    }
    /// The rows of one kind of file, to work out what no column of it says.
    std::span<Row> FinishStock() { return this->m_stock.rows; }
    std::span<Row> FinishNewer() { return this->m_newer.rows; }
    void Clear() {
        this->m_stock = {};
        this->m_newer = {};
        this->m_stockAlone = {};
    }

    private:
    /// The rows of one kind of file.
    struct Set {
        std::vector<Row> rows;
        std::vector<std::vector<char>> texts;
        IdIndex index;
        int32_t maxId = -1;

        const Row* Find(int32_t id) const {
            const uint32_t row = this->index.Find(static_cast<uint32_t>(id));
            return row == IdIndex::NONE ? nullptr : &this->rows[row];
        }
        void Take(std::vector<Row> all, std::span<const uint32_t> ids) {
            this->rows = std::move(all);
            this->index.Build(ids);
            this->maxId = ids.empty() ? -1 : 0;
            for (const uint32_t id : ids) {
                this->maxId = std::max(this->maxId, static_cast<int32_t>(id));
            }
        }
    };

    const Row& Held(size_t place) const {
        const size_t newer = this->m_newer.rows.size();
        return place < newer ? this->m_newer.rows[place] : this->m_stock.rows[newer ? this->m_stockAlone[place - newer] : place];
    }

    /// Lists the 3.3.5 rows no newer one stands for.
    void Join() {
        this->m_stockAlone.clear();
        if constexpr (StockRow<Row> && NewerRow<Row>) {
            for (size_t row = 0; !this->m_newer.rows.empty() && row < this->m_stock.rows.size(); ++row) {
                if (!this->m_newer.Find(StockIdOf(this->m_stock.rows[row]))) {
                    this->m_stockAlone.push_back(static_cast<uint32_t>(row));
                }
            }
        }
    }

    Set m_stock, m_newer;
    std::vector<uint32_t> m_stockAlone; // places of 3.3.5 rows; empty without newer rows
};

/// A list of row types, each of them once. Their names are enough to make it.
template <class... Rows>
struct RowTypes {
    template <class Row>
    static constexpr size_t TIMES = (size_t{ std::is_same_v<Row, Rows> } + ... + 0);
    template <class Row>
    static constexpr bool HAS = TIMES<Row> != 0;
    static_assert(((TIMES<Rows> == 1) && ...), "a row type is twice in the list");
};

} // namespace Formats
