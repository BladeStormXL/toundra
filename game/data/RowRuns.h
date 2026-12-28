#pragma once

#include <algorithm>
#include <cstdint>
#include <span>

// The rows of one owner in a 3.3.5 table: the keys of a lift, the points of a flight. They follow each other in the file, in
// the order they are used in, so they are asked as one piece of the table.

/// The rows at the start of `rows` that have the owner of the first one.
template <class Row>
std::span<const Row> FirstRun(std::span<const Row> rows, int32_t Row::*owner) {
    const auto end = rows.empty() ? rows.end() : std::ranges::find_if(rows, [&](int32_t id) { return id != rows.front().*owner; }, owner);
    return { rows.begin(), end };
}

/// The rows of an owner in a table that is in the order of its owners; none when it has no row there. In a table out of order
/// some may be missing, but none is of another owner.
template <class Row>
std::span<const Row> FindRun(std::span<const Row> rows, int32_t Row::*owner, int32_t id) {
    const std::span<const Row> rest(std::ranges::lower_bound(rows, id, {}, owner), rows.end());
    return !rest.empty() && rest.front().*owner == id ? FirstRun(rest, owner) : std::span<const Row>();
}
