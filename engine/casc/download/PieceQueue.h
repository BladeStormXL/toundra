#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <tuple>
#include "engine/casc/download/FileGroup.h"

namespace Casc {

/**
 * The pieces of all groups that were not asked for yet, in two orders: by the turn of their groups, to choose what comes next, and by their
 * places in the archives, to find what lies beside it, whatever group wants it. Each step costs a few comparisons, however many wait.
 *
 * Of a very large group only the next pieces are in it. For the thread that downloads.
 */
class PieceQueue {
    public:
    /** A piece, for one of the groups that want it. */
    struct Entry {
        const WantedPiece* piece;
        FileGroup* group;
    };

    /** The order of the places; the same piece for two groups is there twice, side by side. */
    struct ByPlace {
        bool operator()(const Entry& a, const Entry& b) const;
    };

    using Places = std::set<Entry, ByPlace>;

    /// A question of no more than this is a small one: many of them may be on their way at once.
    static constexpr uint64_t SMALL = 256 << 10;

    void Add(FileGroup& group);
    /// Its pieces that still wait are gone.
    void Remove(FileGroup& group);
    /// After its priority changed. One that has nothing left here is left alone.
    void Rank(FileGroup& group);
    void Clear();

    /// The group whose turn is next, of those whose next piece is a small one or of the others; null for none.
    FileGroup* GetFirst(bool isLarge) const;
    /// Whether the turn of the first comes before that of the second.
    static bool IsBefore(const FileGroup& a, const FileGroup& b);
    /// The next piece of a group GetFirst gave.
    Places::const_iterator Find(FileGroup& group) const;
    const Places& Get() const { return this->m_places; }
    /// Takes a piece out, for good.
    void Take(const Entry& entry);

    private:
    /// First those a thread waits for, then those that were asked for first.
    using Turn = std::tuple<Priority, bool, uint64_t>;

    Places m_places;
    /// The groups with a small next piece, and those with a large one.
    std::array<std::map<Turn, FileGroup*>, 2> m_turns;
    uint64_t m_order = 0;

    static Turn TurnOf(const FileGroup& group);
    /// Lets the next pieces of a large group in, when few of it are left.
    void Admit(FileGroup& group);
    void LeaveTurn(FileGroup& group);
    /// Where it belongs by its next piece; nowhere without one.
    void TakeTurn(FileGroup& group);
};

} // namespace Casc
