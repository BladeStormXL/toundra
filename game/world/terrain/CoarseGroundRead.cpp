#include "game/world/terrain/CoarseGround.h"
#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstring>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>
#include "game/world/buildings/BuildingChunks.h"

namespace {

constexpr uint32_t FILE_VERSION = 18;
constexpr uint32_t NO_QUARTER = 0xFFFF;
/// What the file takes for a level (MLLL), a square of the tree (MLND), its header (MLHD) and that of a liquid (MLLN).
constexpr size_t LEVEL_SIZE = 20;
constexpr size_t SQUARE_SIZE = 24;
constexpr size_t HEADER_SIZE = 28;
constexpr size_t LIQUID_SIZE = 24;
/// What comes before the two maps of the liquids (MLLD).
constexpr size_t LIQUID_MAPS_HEADER_SIZE = 12;
/// What may be left over after the two maps: they are filled up to four bytes.
constexpr size_t MOST_PADDING = 3;

constexpr uint32_t DEPTHS_PACKED = 0x2;
constexpr uint32_t WET_CELLS_PACKED = 0x4;
constexpr size_t DEPTHS_SIZE = CoarseGround::CELLS_PER_SIDE * CoarseGround::CELLS_PER_SIDE;
constexpr size_t WET_CELLS_SIZE = DEPTHS_SIZE / 8;

/// The levels as the files number them, the coarsest first.
constexpr float LEVEL_NUMBERS[CoarseGround::LEVELS] = { 32.0f, 16.0f, 8.0f, 4.0f };

constexpr uint32_t MLVH = ChunkTag("MLVH");
constexpr uint32_t MLVI = ChunkTag("MLVI");
constexpr uint32_t MLLL = ChunkTag("MLLL");
constexpr uint32_t MLND = ChunkTag("MLND");
constexpr uint32_t MLSI = ChunkTag("MLSI");
constexpr uint32_t MLLN = ChunkTag("MLLN");
constexpr uint32_t MLLI = ChunkTag("MLLI");
constexpr uint32_t MLLV = ChunkTag("MLLV");
constexpr uint32_t MLLD = ChunkTag("MLLD");
constexpr uint32_t MLHD = ChunkTag("MLHD");
constexpr uint32_t MVER = ChunkTag("MVER");

struct Fault {
    uint32_t chunk;
    const char* reason;
};

/// What is wrong with a part of the file; a reason of null for nothing.
constexpr Fault NO_FAULT = { 0, nullptr };

/** A value of the file at an offset the caller has checked. */
template <class T>
T Load(Bytes bytes, size_t offset) {
    static_assert(std::is_trivially_copyable_v<T>);
    T value;
    memcpy(std::as_writable_bytes(std::span(&value, 1)).data(), bytes.data() + offset, sizeof(T));
    return value;
}

template <class T>
void Append(std::vector<T>& list, Bytes bytes) {
    const size_t before = list.size();
    const size_t count = bytes.size() / sizeof(T);
    list.resize(before + count);

    if (count) {
        memcpy(std::as_writable_bytes(std::span(list).subspan(before)).data(), bytes.data(), count * sizeof(T));
    }
}

struct LiquidParts {
    Bytes header;
    Bytes indices;
    Bytes vertices;
};

struct Parts {
    Bytes version;
    Bytes header;
    Bytes heights;
    Bytes levels;
    Bytes tree;
    Bytes indices;
    Bytes skirts;
    Bytes liquidMaps;
    std::vector<LiquidParts> liquids;
};

/// Finds the chunks. Each is there once but for those of the liquids, which come in threes.
Fault FindParts(Bytes file, Parts& parts, ReadReport& report) {
    Fault fault = NO_FAULT;
    uint32_t before = 0;
    std::vector<uint32_t> met;

    const auto keep = [&](uint32_t tag, Bytes bytes, Bytes& part) {
        if (std::ranges::find(met, tag) != met.end()) {
            fault = { tag, "the same chunk twice" };
            return;
        }

        met.push_back(tag);
        part = bytes;
    };

    const bool whole = WalkChunks(file, [&](uint32_t tag, Bytes bytes) {
        if (fault.reason) {
            return;
        }

        switch (tag) {
            case MVER: keep(tag, bytes, parts.version); break;
            case MLHD: keep(tag, bytes, parts.header); break;
            case MLVH: keep(tag, bytes, parts.heights); break;
            case MLLL: keep(tag, bytes, parts.levels); break;
            case MLND: keep(tag, bytes, parts.tree); break;
            case MLVI: keep(tag, bytes, parts.indices); break;
            case MLSI: keep(tag, bytes, parts.skirts); break;
            case MLLD: keep(tag, bytes, parts.liquidMaps); break;

            case MLLN:
                parts.liquids.push_back({ .header = bytes, .indices = {}, .vertices = {} });
                break;

            case MLLI:
            case MLLV:
                if (before != (tag == MLLI ? MLLN : MLLI)) {
                    fault = { tag, "a part of a liquid away from the others" };
                    return;
                }

                (tag == MLLI ? parts.liquids.back().indices : parts.liquids.back().vertices) = bytes;
                break;

            // The coarse meshes that blend buildings into the ground: nothing draws those of the full tile either.
            case ChunkTag("MBMH"):
            case ChunkTag("MBBB"):
            case ChunkTag("MBMI"):
            case ChunkTag("MBNV"):
            case ChunkTag("MBMB"):
                break;

            default:
                report.unknownChunk = report.unknownChunk ? report.unknownChunk : tag;
                break;
        }

        before = tag;
    });

    return fault.reason || whole ? fault : Fault{ 0, "a chunk that goes on past the end of the file" };
}

/// A list of triangles of the file, checked against it.
struct FileList {
    uint32_t first = 0;
    uint32_t count = 0;
    std::array<uint16_t, 4> quarters = {};
};

struct GridPlace {
    /// In half cells: a middle has odd ones.
    uint32_t row;
    uint32_t column;
};

constexpr GridPlace PlaceOf(uint32_t place) {
    if (place < CoarseGround::CORNERS) {
        return { place / CoarseGround::CORNERS_PER_SIDE * 2, place % CoarseGround::CORNERS_PER_SIDE * 2 };
    }

    const uint32_t middle = place - CoarseGround::CORNERS;
    return { middle / CoarseGround::CELLS_PER_SIDE * 2 + 1, middle % CoarseGround::CELLS_PER_SIDE * 2 + 1 };
}

/**
 * Finds the squares in the tree of the file, in the order of CoarseGround::squares.
 *
 * The file numbers the squares its own way, and gives each its place in the indices: those of one level are in the range the level has.
 */
Fault FindSquares(const Parts& parts, std::array<FileList, CoarseGround::SQUARES>& lists) {
    if (parts.levels.size() != CoarseGround::LEVELS * LEVEL_SIZE || parts.tree.size() != CoarseGround::SQUARES * SQUARE_SIZE) {
        return { parts.levels.size() != CoarseGround::LEVELS * LEVEL_SIZE ? MLLL : MLND, "other levels than the four that are known" };
    }

    const uint64_t indexCount = parts.indices.size() / sizeof(uint16_t);
    struct Range {
        uint64_t first;
        uint64_t end;
    };
    std::array<Range, CoarseGround::LEVELS> ranges;

    for (uint32_t i = 0; i < CoarseGround::LEVELS; i++) {
        const size_t at = i * LEVEL_SIZE;
        ranges[i].first = Load<uint32_t>(parts.levels, at + 4);
        ranges[i].end = ranges[i].first + Load<uint32_t>(parts.levels, at + 8);

        if (Load<float>(parts.levels, at) != LEVEL_NUMBERS[i]) {
            return { MLLL, "other levels than the four that are known" };
        }

        if (ranges[i].end > indexCount) {
            return { MLLL, "a level past the end of the triangles" };
        }
    }

    std::array<uint32_t, CoarseGround::SQUARES> fileNumbers = {};
    std::bitset<CoarseGround::SQUARES> met;
    uint64_t taken = 0;

    for (uint32_t square = 0; square < CoarseGround::SQUARES; square++) {
        const uint32_t number = fileNumbers[square];

        if (met[number]) {
            return { MLND, "a square that is there twice" };
        }

        met[number] = true;
        const size_t at = number * SQUARE_SIZE;
        FileList& list = lists[square];
        list.first = Load<uint32_t>(parts.tree, at);
        list.count = Load<uint32_t>(parts.tree, at + 4);
        const Range& range = ranges[CoarseGround::LEVELS - COARSE_SQUARE_PLACES[square].level];

        if (list.count % 3 || (list.count && (list.first < range.first || static_cast<uint64_t>(list.first) + list.count > range.end))) {
            return { MLND, "a square with triangles that are not of its level" };
        }

        taken += list.count;

        for (uint32_t quarter = 0; quarter < 4; quarter++) {
            const uint32_t next = Load<uint16_t>(parts.tree, at + 16 + quarter * sizeof(uint16_t));
            const bool isFinest = square >= CoarseGround::FIRST_OF_FINEST;

            if (isFinest ? next != NO_QUARTER : next >= CoarseGround::SQUARES) {
                return { MLND, "a square whose quarters are not those of its level" };
            }

            if (!isFinest) {
                fileNumbers[square * 4 + 1 + quarter] = next;
            }
        }
    }

    // Else a small file whose squares all have the same triangles would ask for a great deal of memory.
    return taken > indexCount ? Fault{ MLND, "squares that share their triangles" } : NO_FAULT;
}

/** Makes the skirts of the squares, one square after the other. */
class SkirtMaker {
    public:
    explicit SkirtMaker(CoarseGround& ground) : m_ground(ground), m_under(CoarseGround::CORNERS, NONE) {}

    /// A skirt along the side a triangle has from one place to the next, when it lies on an edge of the square.
    void Add(const CoarseSquarePlace& square, uint16_t from, uint16_t to) {
        if (from >= CoarseGround::CORNERS || to >= CoarseGround::CORNERS) {
            return;
        }

        const GridPlace a = PlaceOf(from);
        const GridPlace b = PlaceOf(to);
        const auto isEdge = [](uint32_t one, uint32_t other, uint32_t first, uint32_t side) { return one == other && (one == first * 2 || one == (first + side) * 2u); };

        if (!isEdge(a.row, b.row, square.row, square.side) && !isEdge(a.column, b.column, square.column, square.side)) {
            return;
        }

        // The ground is on the left of the way from one to the other, so who sees the skirt from outside has the first on the left.
        const uint16_t underFrom = this->Under(from);
        const uint16_t underTo = this->Under(to);
        this->m_ground.indices.insert(this->m_ground.indices.end(), { underFrom, underTo, to, underFrom, to, from });
    }

    private:
    static constexpr uint16_t NONE = 0;
    // One under each corner at most: the numbers fit.
    static_assert(CoarseGround::PLACES + CoarseGround::CORNERS <= 0x10000);

    uint16_t Under(uint16_t corner) {
        uint16_t& under = this->m_under[corner];

        if (under == NONE) {
            under = static_cast<uint16_t>(CoarseGround::PLACES + this->m_ground.skirtPlaces.size());
            this->m_ground.skirtPlaces.push_back(corner);
        }

        return under;
    }

    CoarseGround& m_ground;
    /// By corner, the vertex under it; no vertex of a skirt has the number 0.
    std::vector<uint16_t> m_under;
};

/// Which way three places turn: more than 0 against the clock, seen from above.
int32_t Turn(const GridPlace& a, const GridPlace& b, const GridPlace& c) {
    const auto less = [](uint32_t from, uint32_t to) { return static_cast<int32_t>(to) - static_cast<int32_t>(from); };
    return less(a.row, b.row) * less(a.column, c.column) - less(a.column, b.column) * less(a.row, c.row);
}

/**
 * Closes the holes of a square with triangles of their own.
 *
 * They hang between the places around a hole, so that they meet the ground everywhere, whatever the heights in the middle are. At the side of the
 * square a hole is open: it is closed along that side, by the places there that the ground of another square has, and by the corners. Ground that
 * stands alone in the middle of a hole is covered with it.
 */
class HoleFiller {
    public:
    HoleFiller(CoarseGround& ground, Bytes fileIndices) : m_ground(ground) {
        for (size_t at = 0; at + sizeof(uint16_t) <= fileIndices.size(); at += sizeof(uint16_t)) {
            if (const uint16_t index = Load<uint16_t>(fileIndices, at); index < CoarseGround::PLACES) {
                this->m_used[index] = true;
            }
        }
    }

    /// @param first, count  of the triangles of the square in the indices of the ground. One without any stays as it is: it is never drawn.
    void Fill(const CoarseSquarePlace& square, uint32_t first, uint32_t count) {
        int64_t lack = static_cast<int64_t>(square.side) * square.side * TURN_OF_CELL;

        for (uint32_t i = first; i < first + count; i += 3) {
            const std::vector<uint16_t>& indices = this->m_ground.indices;
            lack -= Turn(PlaceOf(indices[i]), PlaceOf(indices[i + 1]), PlaceOf(indices[i + 2]));
        }

        if (!count || lack <= 0) {
            return;
        }

        this->m_square = square;
        this->FindEdges(first, count);

        // No hole of a file has nearly as many. A damaged file is not to take long.
        if (this->m_edges.size() > MOST_EDGES) {
            return;
        }

        for (Edge& edge : this->m_edges) {
            if (!edge.isTaken) {
                this->FollowFrom(edge);
                this->CutEars();
            }
        }
    }

    private:
    static constexpr int64_t TURN_OF_CELL = 8;
    static constexpr size_t MOST_EDGES = 512;
    static constexpr uint32_t INSIDE = UINT32_MAX;

    /// With the hole on its left.
    struct Edge {
        uint16_t from = 0;
        uint16_t to = 0;
        bool isTaken = false;
    };

    /// How far along the sides of the square a place is, in half cells against the clock from the north west; INSIDE when it is on none.
    uint32_t Along(uint16_t place) const {
        const GridPlace at = PlaceOf(place);
        const uint32_t side = this->m_square.side * 2u;
        const uint32_t row = at.row - this->m_square.row * 2u;
        const uint32_t column = at.column - this->m_square.column * 2u;
        return column == 0 ? row : row == side ? side + column : column == side ? side * 3 - row : row == 0 ? side * 4 - column : INSIDE;
    }

    /// The corner of a cell that is so far along the sides.
    uint16_t CornerAt(uint32_t along) const {
        const uint32_t side = this->m_square.side;
        const uint32_t cells = along / 2 % (side * 4);
        const uint32_t on = cells % side;
        const std::array<std::array<uint32_t, 2>, 4> places = { { { on, 0 }, { side, on }, { side - on, side }, { 0, side - on } } };
        const auto [row, column] = places[cells / side];
        return static_cast<uint16_t>((this->m_square.row + row) * CoarseGround::CORNERS_PER_SIDE + this->m_square.column + column);
    }

    bool IsOnOneSide(uint16_t from, uint16_t to) const {
        const GridPlace a = PlaceOf(from);
        const GridPlace b = PlaceOf(to);
        return this->Along(from) != INSIDE && this->Along(to) != INSIDE
            && ((a.row == b.row && (a.row == this->m_square.row * 2u || a.row == (this->m_square.row + this->m_square.side) * 2u))
                || (a.column == b.column && (a.column == this->m_square.column * 2u || a.column == (this->m_square.column + this->m_square.side) * 2u)));
    }

    /// The sides of triangles that no other triangle has, but for those along the sides of the square.
    void FindEdges(uint32_t first, uint32_t count) {
        std::vector<Edge>& all = this->m_sides;
        all.clear();
        this->m_edges.clear();

        for (uint32_t i = 0; i < count; i++) {
            const uint32_t next = i % 3 == 2 ? i - 2 : i + 1;
            all.push_back({ this->m_ground.indices[first + next], this->m_ground.indices[first + i] });
        }

        const auto both = [](const Edge& edge) { return std::minmax(edge.from, edge.to); };
        std::ranges::sort(all, [&](const Edge& a, const Edge& b) { return std::pair<uint16_t, uint16_t>(both(a)) < std::pair<uint16_t, uint16_t>(both(b)); });

        for (size_t i = 0; i < all.size();) {
            size_t end = i + 1;

            while (end < all.size() && std::pair<uint16_t, uint16_t>(both(all[end])) == std::pair<uint16_t, uint16_t>(both(all[i]))) {
                end++;
            }

            if (end == i + 1 && !this->IsOnOneSide(all[i].from, all[i].to)) {
                this->m_edges.push_back(all[i]);
            }

            i = end;
        }
    }

    /// Goes around one hole, into m_loop.
    void FollowFrom(Edge& start) {
        this->m_loop.clear();
        Edge* edge = &start;

        while (edge) {
            edge->isTaken = true;
            this->m_loop.push_back(edge->from);
            const uint16_t place = edge->to;

            if (place == start.from) {
                return;
            }

            const auto next = std::ranges::find_if(this->m_edges, [place](const Edge& other) { return !other.isTaken && other.from == place; });
            edge = next != this->m_edges.end() ? &*next : nullptr;

            if (!edge) {
                this->m_loop.push_back(place);
                edge = this->FollowSide(place, start);
            }
        }
    }

    /// From where a hole comes to the side of the square to where it leaves it. @return null when that is where the loop started
    Edge* FollowSide(uint16_t place, const Edge& start) {
        const uint32_t around = this->m_square.side * 8u;
        const uint32_t from = this->Along(place);
        const auto wayTo = [&](uint16_t other) {
            const uint32_t along = this->Along(other);
            return from == INSIDE || along == INSIDE ? INSIDE : (along + around - from) % around;
        };
        uint32_t way = wayTo(start.from);
        Edge* found = nullptr;

        for (Edge& edge : this->m_edges) {
            if (const uint32_t other = wayTo(edge.from); !edge.isTaken && other < way) {
                way = other;
                found = &edge;
            }
        }

        for (uint32_t step = 2; way != INSIDE && step < way; step += 2) {
            const uint16_t corner = this->CornerAt(from + step);

            // A hole around a corner of the square: it has to be closed up to there, and the height of the file is not one of the ground.
            if (!this->m_used[corner] && (from + step) % (this->m_square.side * 2u) == 0) {
                std::vector<float>& heights = this->m_ground.heights;
                heights[corner] = (heights[place] + heights[found ? found->from : start.from]) * 0.5f;
                this->m_used[corner] = true;
            }

            if (this->m_used[corner]) {
                this->m_loop.push_back(corner);
            }
        }

        return found;
    }

    /// Makes triangles of m_loop, one corner after the other. A place on the side of a triangle keeps it from being cut: there would be a slit.
    void CutEars() {
        std::vector<uint16_t>& loop = this->m_loop;

        while (loop.size() >= 3) {
            size_t ear = loop.size();

            for (size_t i = 0; i < loop.size() && ear == loop.size(); i++) {
                const std::array<uint16_t, 3> corners = { loop[(i + loop.size() - 1) % loop.size()], loop[i], loop[(i + 1) % loop.size()] };
                const GridPlace a = PlaceOf(corners[0]);
                const GridPlace b = PlaceOf(corners[1]);
                const GridPlace c = PlaceOf(corners[2]);
                const auto isIn = [&](uint16_t place) {
                    const GridPlace at = PlaceOf(place);
                    return std::ranges::find(corners, place) == corners.end() && Turn(a, b, at) >= 0 && Turn(b, c, at) >= 0 && Turn(c, a, at) >= 0;
                };

                if (Turn(a, b, c) > 0 && std::ranges::none_of(loop, isIn)) {
                    this->m_ground.indices.insert(this->m_ground.indices.end(), corners.begin(), corners.end());
                    ear = i;
                }
            }

            if (ear == loop.size()) {
                return;
            }

            loop.erase(loop.begin() + static_cast<ptrdiff_t>(ear));
        }
    }

    CoarseGround& m_ground;
    /// The places a triangle has, at any level: their heights are those of the ground.
    std::bitset<CoarseGround::PLACES> m_used;
    CoarseSquarePlace m_square;
    std::vector<Edge> m_sides;
    std::vector<Edge> m_edges;
    std::vector<uint16_t> m_loop;
};

Fault FillSquares(const Parts& parts, const std::array<FileList, CoarseGround::SQUARES>& lists, CoarseGround& ground) {
    SkirtMaker skirts(ground);
    HoleFiller holes(ground, parts.indices);
    // The skirts take less than a third of what the ground does.
    ground.indices.reserve(parts.indices.size() / sizeof(uint16_t) * 4 / 3);

    for (uint32_t number = 0; number < CoarseGround::SQUARES; number++) {
        const CoarseSquarePlace& place = COARSE_SQUARE_PLACES[number];
        const FileList& list = lists[number];
        CoarseGround::Square& square = ground.squares[number];
        square.firstIndex = static_cast<uint32_t>(ground.indices.size());
        square.indexCount = list.count;
        square.lowest = INFINITY;
        square.highest = -INFINITY;

        for (uint32_t i = 0; i < list.count; i++) {
            const uint16_t index = Load<uint16_t>(parts.indices, (static_cast<size_t>(list.first) + i) * sizeof(uint16_t));

            if (index >= CoarseGround::PLACES) {
                return { MLVI, "ground with a corner that is no place of the tile" };
            }

            const GridPlace at = PlaceOf(index);

            if (at.row < place.row * 2u || at.row > (place.row + place.side) * 2u || at.column < place.column * 2u || at.column > (place.column + place.side) * 2u) {
                return { MLVI, "a triangle that goes out of its square" };
            }

            square.lowest = std::min(square.lowest, ground.heights[index]);
            square.highest = std::max(square.highest, ground.heights[index]);
            ground.indices.push_back(index);
        }

        for (uint32_t i = 0; i < list.count; i += 3) {
            const uint32_t first = square.firstIndex + i;
            const std::array<uint16_t, 3> corners = { ground.indices[first], ground.indices[first + 1], ground.indices[first + 2] };

            if (Turn(PlaceOf(corners[0]), PlaceOf(corners[1]), PlaceOf(corners[2])) <= 0) {
                return { MLVI, "a triangle that turns the wrong way" };
            }

            for (uint32_t side = 0; side < 3; side++) {
                skirts.Add(place, corners[side], corners[(side + 1) % 3]);
            }
        }

        square.skirtIndexCount = static_cast<uint32_t>(ground.indices.size()) - square.firstIndex - square.indexCount;
        holes.Fill(place, square.firstIndex, square.indexCount);
        square.holeIndexCount = static_cast<uint32_t>(ground.indices.size()) - square.firstIndex - square.indexCount - square.skirtIndexCount;
    }

    // From the finest up: each square has the room of its quarters. What is all holes at every level has that of the whole tile.
    for (uint32_t number = CoarseGround::SQUARES - 1; number > 0; number--) {
        CoarseGround::Square& whole = ground.squares[(number - 1) / 4];
        whole.lowest = std::min(whole.lowest, ground.squares[number].lowest);
        whole.highest = std::max(whole.highest, ground.squares[number].highest);
    }

    if (ground.squares[0].lowest > ground.squares[0].highest) {
        const auto [lowest, highest] = std::ranges::minmax_element(ground.heights);
        ground.squares[0].lowest = *lowest;
        ground.squares[0].highest = *highest;
    }

    for (CoarseGround::Square& square : ground.squares) {
        if (square.lowest > square.highest) {
            square.lowest = ground.squares[0].lowest;
            square.highest = ground.squares[0].highest;
        }
    }

    ground.indices.shrink_to_fit();
    return NO_FAULT;
}

/** Unpacks a map: a word of two bytes, the high one first, then one byte that fills as many places as the word says when its highest bit is set, else that many bytes. */
bool Unpack(Bytes packed, size_t size, std::vector<uint8_t>& out) {
    out.clear();
    out.reserve(size);

    while (!packed.empty()) {
        if (packed.size() < 3) {
            return false;
        }

        const uint32_t head = std::to_integer<uint32_t>(packed[0]) << 8 | std::to_integer<uint32_t>(packed[1]);
        const uint32_t count = head & 0x7FFF;
        const bool fills = (head & 0x8000) != 0;
        packed = packed.subspan(2);
        const size_t taken = fills ? 1 : count;

        if (taken > packed.size() || count > size - out.size()) {
            return false;
        }

        if (fills) {
            out.insert(out.end(), count, std::to_integer<uint8_t>(packed[0]));
        } else {
            Append(out, packed.first(count));
        }

        packed = packed.subspan(taken);
    }

    return out.size() == size;
}

Fault FillLiquidMaps(Bytes maps, CoarseGround& ground, ReadReport& report) {
    if (maps.empty()) {
        return NO_FAULT;
    }

    // Older files have a shorter header and pack the other way round. None was seen yet, so theirs are left out.
    const bool isKnown = maps.size() >= LIQUID_MAPS_HEADER_SIZE && Load<uint32_t>(maps, 8) == 0;
    const size_t depthsSize = isKnown ? Load<uint16_t>(maps, 4) : 0;
    const size_t wetSize = isKnown ? Load<uint16_t>(maps, 6) : 0;
    const size_t taken = LIQUID_MAPS_HEADER_SIZE + depthsSize + wetSize;

    if (!isKnown || taken > maps.size() || maps.size() - taken > MOST_PADDING) {
        report.unreadChunk = MLLD;
        return NO_FAULT;
    }

    const uint32_t flags = Load<uint32_t>(maps, 0);
    const auto read = [](Bytes bytes, bool packed, size_t size, std::vector<uint8_t>& out) {
        // A map that takes no room is one the tile does not have.
        if (bytes.empty()) {
            return true;
        }

        if (packed) {
            return Unpack(bytes, size, out);
        }

        Append(out, bytes);
        return out.size() == size;
    };

    const bool wasRead = read(maps.subspan(LIQUID_MAPS_HEADER_SIZE, depthsSize), (flags & DEPTHS_PACKED) != 0, DEPTHS_SIZE, ground.liquidDepths)
        && read(maps.subspan(LIQUID_MAPS_HEADER_SIZE + depthsSize, wetSize), (flags & WET_CELLS_PACKED) != 0, WET_CELLS_SIZE, ground.wetCells);
    return wasRead ? NO_FAULT : Fault{ MLLD, "a map of the liquids that does not have all its cells" };
}

Fault FillLiquids(const Parts& parts, CoarseGround& ground) {
    for (const LiquidParts& part : parts.liquids) {
        if (part.header.size() != LIQUID_SIZE || part.indices.size() % (3 * sizeof(uint16_t)) || part.vertices.size() % sizeof(C3Vector)) {
            return { MLLN, "a liquid of a size its kind does not have" };
        }

        CoarseGround::Liquid liquid;
        liquid.type = Load<uint16_t>(part.header, 12);
        liquid.object = Load<uint16_t>(part.header, 14);
        liquid.firstIndex = static_cast<uint32_t>(ground.liquidIndices.size());
        liquid.indexCount = static_cast<uint32_t>(part.indices.size() / sizeof(uint16_t));
        liquid.firstVertex = static_cast<uint32_t>(ground.liquidVertices.size());
        liquid.vertexCount = static_cast<uint32_t>(part.vertices.size() / sizeof(C3Vector));
        Append(ground.liquidIndices, part.indices);
        Append(ground.liquidVertices, part.vertices);

        if (Load<uint32_t>(part.header, 4) != liquid.indexCount) {
            return { MLLN, "a liquid with another count than its triangles" };
        }

        if (std::ranges::any_of(std::span(ground.liquidIndices).subspan(liquid.firstIndex), [&](uint16_t index) { return index >= liquid.vertexCount; })) {
            return { MLLI, "a liquid with a corner that does not exist" };
        }

        // Half a cell of room: the places are sums of sides that no number has exactly.
        const auto isOnTile = [](float place) { return place >= -0.5f * CoarseGround::CELL && place <= CoarseGround::TILE + 0.5f * CoarseGround::CELL; };

        if (!std::ranges::all_of(std::span(ground.liquidVertices).subspan(liquid.firstVertex), [&](const C3Vector& vertex) { return isOnTile(vertex.x) && isOnTile(vertex.y) && std::isfinite(vertex.z); })) {
            return { MLLV, "a liquid that is not on its tile" };
        }

        ground.liquids.push_back(liquid);
    }

    return NO_FAULT;
}

Fault Fill(const Parts& parts, CoarseGround& ground, ReadReport& report) {
    if (parts.version.size() != sizeof(uint32_t) || Load<uint32_t>(parts.version, 0) != FILE_VERSION) {
        return { MVER, "not the coarse ground of a tile of this version" };
    }

    if (parts.header.size() != HEADER_SIZE) {
        return { MLHD, "no header" };
    }

    // The heights of the skirts follow those of the ground. Skirts are made here for every square, so those of the file, which has them on
    // the sides of the tile alone, are not needed.
    if (parts.skirts.size() % sizeof(uint16_t) || parts.heights.size() != (CoarseGround::PLACES + parts.skirts.size() / sizeof(uint16_t)) * sizeof(float)) {
        return { MLVH, "other heights than the places of a tile and of its skirts" };
    }

    if (parts.indices.size() % sizeof(uint16_t)) {
        return { MLVI, "a list of triangles that ends in the middle of a number" };
    }

    Append(ground.heights, parts.heights.first(CoarseGround::PLACES * sizeof(float)));

    if (!std::ranges::all_of(ground.heights, [](float height) { return std::isfinite(height); })) {
        return { MLVH, "a height that is no number" };
    }

    std::array<FileList, CoarseGround::SQUARES> lists;

    if (const Fault fault = FindSquares(parts, lists); fault.reason) {
        return fault;
    }

    if (const Fault fault = FillSquares(parts, lists, ground); fault.reason) {
        return fault;
    }

    if (const Fault fault = FillLiquids(parts, ground); fault.reason) {
        return fault;
    }

    return FillLiquidMaps(parts.liquidMaps, ground, report);
}

} // namespace

size_t CoarseGround::MemorySize() const {
    const auto size = [](const auto& list) { return list.capacity() * sizeof(list[0]); };
    return sizeof(*this) + size(this->heights) + size(this->indices) + size(this->skirtPlaces) + size(this->liquids) + size(this->liquidIndices) + size(this->liquidVertices) + size(this->liquidDepths) + size(this->wetCells);
}

std::unique_ptr<CoarseGround> ReadCoarseGround(Bytes file, ReadReport& report) {
    report = ReadReport();
    Parts parts;
    auto ground = std::make_unique<CoarseGround>();
    Fault fault = FindParts(file, parts, report);

    if (!fault.reason) {
        fault = Fill(parts, *ground, report);
    }

    if (fault.reason) {
        report.chunk = fault.chunk;
        report.reason = fault.reason;
        return nullptr;
    }

    return ground;
}
