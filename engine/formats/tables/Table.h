#pragma once

#include "engine/formats/tables/AddedRows.h"
#include "engine/formats/tables/IdIndex.h"
#include "engine/formats/tables/NewerRows.h"
#include "engine/formats/tables/StockRows.h"
#include "engine/formats/tables/TableFiles.h"

#include <algorithm>
#include <atomic>
#include <functional>
#include <ranges>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace Formats {

/// A row type whose table takes rows that come from no file: see Table::TakeGiven.
template <class Row>
concept GivenRow = requires { requires Row::FILES.takesGiven; };

/// The numbers of the rows given to a table are below this one. One that is far above the others costs up to 4 MB, not a search.
constexpr uint32_t GIVEN_IDS = 1u << 24;

/**
 * The rows of a table of the game: those of its 3.3.5 file and those of its newer files, two whole sets. A row is as its
 * file has it, never made of both. Read once, then from any thread; a row stays where it is until the program ends,
 * unless the table is emptied once a list is made of it: see Clear.
 *
 * A table that takes given rows may also get one when it is first looked for: see AskFor.
 */
template <class Row>
class Table {
    static_assert(NamesFiles<Row> && (StockRow<Row> || NewerRow<Row>), "a row type says its files in FILES");
    static_assert(StockRow<Row> == (Row::FILES.stock != nullptr), "a row type with a 3.3.5 file has StockColumns, and one without has none");
    static_assert(NewerRow<Row> == (Row::FILES.newer != nullptr), "a row type with a newer file has NewerColumns, and one without has none");
    static_assert(!GivenRow<Row> || (StockRow<Row> && !NewerRow<Row>), "given rows stand in the place of those of a 3.3.5 file alone");

    public:
    Table() = default;
    Table(const Table&) = delete;
    Table& operator=(const Table&) = delete;

    /// The row of a number: the one that was given, or that of the newer file, when there is one, else that of the 3.3.5 file.
    /// Null: none has it, also after who gives rows was asked.
    const Row* Find(int32_t id) const {
        const Row* const here = this->FindHere(id);
        if constexpr (GivenRow<Row>) {
            if (!here) {
                const Ask ask = this->m_given.ask.load(std::memory_order_relaxed);
                return ask ? ask(id) : nullptr;
            }
        }
        return here;
    }
    /// The same, but nobody is asked for a row that is not here yet.
    const Row* FindHere(int32_t id) const {
        if constexpr (GivenRow<Row>) {
            const Row* const row = this->FindListed(id);
            return row ? row : this->m_given.added.Find(id);
        } else {
            const Row* const newer = this->FindNewer(id);
            return newer ? newer : this->FindStock(id);
        }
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

    /// The rows Find can give, by place: the newer ones, then those the 3.3.5 file alone has, in the order of the files. A given
    /// row has the place of the 3.3.5 one it stands for; those of new numbers come last, then those that were added, as many as there
    /// are by now. A table that takes given rows is walked on the thread that adds them.
    int32_t Size() const {
        if constexpr (GivenRow<Row>) {
            return static_cast<int32_t>(this->Listed()) + this->m_given.added.Size();
        }
        return static_cast<int32_t>(this->m_newer.rows.size() + (this->m_newer.rows.empty() ? this->m_stock.rows.size() : this->m_stockAlone.size()));
    }
    /// Null for a place there is not.
    const Row* At(int32_t place) const { return place >= 0 && place < this->Size() ? &this->Held(static_cast<size_t>(place)) : nullptr; }
    auto Rows() const {
        if constexpr (!StockRow<Row>) {
            return this->NewerRows();
        } else if constexpr (NewerRow<Row> || GivenRow<Row>) {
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
    int32_t MaxId() const {
        const int32_t read = std::max(this->m_stock.maxId, this->m_newer.maxId);
        if constexpr (GivenRow<Row>) {
            return std::max({ read, this->m_given.maxId, this->m_given.added.MaxId() });
        } else {
            return read;
        }
    }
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
        this->m_stock.texts = std::move(read.texts);
        this->m_stock.Take(std::move(read.rows), ids);
        for (size_t row = 0; row < ids.size(); ++row) {
            this->m_stock.index.Set(ids[row], static_cast<uint32_t>(row));
        }
        this->Join();
    }
    void TakeNewer(Formats::NewerRows<Row> read)
        requires NewerRow<Row>
    {
        std::vector<uint32_t> ids;
        ids.reserve(read.rows.size());
        for (const Row& row : read.rows) {
            ids.push_back(static_cast<uint32_t>(row.id));
        }
        this->m_newer.texts = std::move(read.texts);
        this->m_newer.Take(std::move(read.rows), ids);
        this->Join();
    }
    /// Rows that come from no file, each number once: Find, At and Rows give them in the place of those of the 3.3.5 file, which
    /// StockRows and FindStock go on giving. Who gives them keeps what they point to.
    void TakeGiven(std::vector<Row> rows)
        requires GivenRow<Row>
    {
        this->m_given.rows = std::move(rows);
        this->Join();
    }
    /// Who Find asks for a row that is not here, from the thread of Find; null: nobody. It answers with what Add gave, or null.
    using Ask = const Row* (*)(int32_t id);
    void AskFor(Ask ask)
        requires GivenRow<Row>
    {
        this->m_given.ask.store(ask, std::memory_order_relaxed);
    }
    /// One more row, of a number that has none, while other threads read the table. Always from the same thread.
    const Row& Add(const Row& row)
        requires GivenRow<Row>
    {
        return this->m_given.added.Add(row);
    }
    /// Leaves out the newer rows `isKept` says no for.
    template <class IsKept>
        requires NewerRow<Row>
    void KeepNewer(IsKept isKept) {
        Formats::NewerRows<Row> kept;
        for (const Row& row : this->m_newer.rows) {
            if (isKept(row)) {
                kept.rows.push_back(row);
            }
        }
        // A list that grows by itself has room nothing uses.
        kept.rows.shrink_to_fit();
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
        if constexpr (GivenRow<Row>) {
            this->m_given.rows = {};
            this->m_given.places = {};
            this->m_given.index = {};
            this->m_given.maxId = -1;
            this->m_given.added.Clear();
        }
    }

    private:
    /// The rows of one kind of file.
    struct Set {
        std::vector<Row> rows;
        std::vector<char> texts;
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

    /// The given rows, and all the rows of the table once there are some.
    struct Given {
        std::vector<Row> rows;
        std::vector<const Row*> places; ///< of the 3.3.5 rows, or of what stands for them, then the new ones; empty without given rows
        IdIndex index;                  ///< to these places
        int32_t maxId = -1;
        AddedRows<Row> added;
        std::atomic<const Row* (*)(int32_t)> ask = nullptr;
    };
    struct NoGiven {};

    /// Of the rows there are before any is added.
    const Row* FindListed(int32_t id) const
        requires GivenRow<Row>
    {
        if (this->m_given.places.empty()) {
            return this->FindStock(id);
        }
        const uint32_t place = this->m_given.index.Find(static_cast<uint32_t>(id));
        return place == IdIndex::NONE ? nullptr : this->m_given.places[place];
    }
    size_t Listed() const
        requires GivenRow<Row>
    {
        return this->m_given.places.empty() ? this->m_stock.rows.size() : this->m_given.places.size();
    }

    const Row& Held(size_t place) const {
        if constexpr (GivenRow<Row>) {
            if (place >= this->Listed()) {
                return this->m_given.added.At(place - this->Listed());
            }
            if (!this->m_given.places.empty()) {
                return *this->m_given.places[place];
            }
        }
        const size_t newer = this->m_newer.rows.size();
        return place < newer ? this->m_newer.rows[place] : this->m_stock.rows[newer ? this->m_stockAlone[place - newer] : place];
    }

    /// Lists the 3.3.5 rows no newer one stands for, or puts the given ones among them.
    void Join() {
        this->m_stockAlone.clear();
        if constexpr (GivenRow<Row>) {
            this->PlaceGiven();
        }
        if constexpr (StockRow<Row> && NewerRow<Row>) {
            for (size_t row = 0; !this->m_newer.rows.empty() && row < this->m_stock.rows.size(); ++row) {
                if (!this->m_newer.Find(StockIdOf(this->m_stock.rows[row]))) {
                    this->m_stockAlone.push_back(static_cast<uint32_t>(row));
                }
            }
        }
    }

    void PlaceGiven()
        requires GivenRow<Row>
    {
        Given& given = this->m_given;
        given.places.clear();
        given.index = {};
        given.maxId = -1;
        if (given.rows.empty()) {
            return;
        }
        std::vector<uint32_t> ids;
        ids.reserve(this->m_stock.rows.size() + given.rows.size());
        given.places.reserve(ids.capacity());
        const auto add = [&](const Row& row) {
            ids.push_back(static_cast<uint32_t>(StockIdOf(row)));
            given.places.push_back(&row);
        };
        std::ranges::for_each(this->m_stock.rows, add);
        for (const Row& row : given.rows) {
            const uint32_t place = this->m_stock.index.Find(static_cast<uint32_t>(StockIdOf(row)));
            if (place == IdIndex::NONE) {
                add(row);
            } else {
                given.places[place] = &row;
            }
            given.maxId = std::max(given.maxId, StockIdOf(row));
        }
        given.index.Build(ids, GIVEN_IDS);
        // Of two rows of one number the 3.3.5 file means the last one.
        for (size_t place = 0; place < this->m_stock.rows.size(); ++place) {
            given.index.Set(ids[place], static_cast<uint32_t>(place));
        }
    }

    Set m_stock, m_newer;
    std::vector<uint32_t> m_stockAlone; // places of 3.3.5 rows; empty without newer rows
    std::conditional_t<GivenRow<Row>, Given, NoGiven> m_given;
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
