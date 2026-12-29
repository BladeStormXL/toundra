#include "engine/graphics/device/modern-programs/Ribbon.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <ranges>
#include "engine/graphics/device/modern-programs/FrameBlocks.h"
#include "engine/graphics/device/modern-programs/SceneBlocks.h"

namespace ModernPrograms {

namespace {

constexpr std::string_view PROGRAMS = "gpuribbon";
/// What each adds to the number of the entry, in both stages.
constexpr uint32_t SOFT_ENTRY = 1;
constexpr uint32_t THREE_TEXTURES_ENTRY = 2;

/// Points closer in time than this have no slope between them.
constexpr float SAME_TIME = 1.0e-5f;
/// Of the life. The line of colours is not bent for a point closer to its first one: it would be too steep for the numbers of a block.
constexpr float LEAST_COLOUR_TIME = 1.0e-4f;

/// Vertex stage, register 0.
struct LookBlock {
    Row toView[4];
    Row toClip[4];
    /// x, y: what the coordinates are multiplied by; z, w: what is added.
    Row layers[RIBBON_MOST_TEXTURES];
    Row colourAtEnd;
    Row colourAtBirth;
};

static_assert(sizeof(LookBlock) == RIBBON_LOOK_BYTES);

struct CurvePiece {
    Row sides[2][4];
};

/// Vertex stage, register 1.
struct CurveBlock {
    /// x: steps along the ribbon, read with several strips alone; y: steps in a piece; z: strips across; w: the life.
    Row counts;
    CurvePiece pieces[RIBBON_MOST_PIECES + 1];
    /// x: the first coordinate; y: the age; z: added to the height; w: how much of the piece after it is drawn.
    Row points[RIBBON_MOST_PIECES + 2];
};

static_assert(sizeof(CurveBlock) == RIBBON_CURVE_BYTES);
static_assert(offsetof(CurveBlock, points) == 185 * ROW_BYTES);

/// Pixel stage, register 1.
struct PixelBlock {
    /// x above 0: the light is linear.
    Row linear;
};

static_assert(sizeof(PixelBlock) == RIBBON_PIXEL_BYTES);

constexpr uint32_t LOOK_REGISTER = 0;
constexpr uint32_t CURVE_REGISTER = 1;
constexpr uint32_t PIXEL_REGISTER = 1;
/// After the three textures.
constexpr uint32_t VIEW_DEPTH_IMAGE = 3;

Vector3 Mix(const Vector3& a, float shareA, const Vector3& b, float shareB) {
    return { a.x * shareA + b.x * shareB, a.y * shareA + b.y * shareB, a.z * shareA + b.z * shareB };
}

Row PlaceRow(const Vector3& place) {
    return { place.x, place.y, place.z, 0.0f };
}

/// How a side moves from the newest point to the oldest, in a second.
Vector3 SlopeAt(std::span<const RibbonPoint> points, size_t point, size_t side) {
    const RibbonPoint& before = points[point ? point - 1 : 0];
    const RibbonPoint& after = points[std::min(point + 1, points.size() - 1)];
    const float time = after.age - before.age;
    return time > SAME_TIME ? Mix(after.sides[side], 1.0f / time, before.sides[side], -1.0f / time) : Vector3{};
}

RibbonColour Mix(const RibbonColour& a, const RibbonColour& b, float t) {
    RibbonColour mixed;

    for (size_t i = 0; i < mixed.size(); i++) {
        mixed[i] = a[i] + (b[i] - a[i]) * t;
    }

    return mixed;
}

/// The lines through the first colour of a draw that pass near enough to the ones after it, by how much they rise in a life.
struct RibbonSlopes {
    RibbonColour least;
    RibbonColour most;
    /// Of the line through the last colour, or the nearest of the others.
    RibbonColour best = {};

    RibbonSlopes() {
        least.fill(-std::numeric_limits<float>::infinity());
        most.fill(std::numeric_limits<float>::infinity());
    }

    /// Leaves out the lines too far from `colour`. @return false when that leaves none: nothing has changed then
    bool Narrow(const RibbonColour& first, const RibbonColour& colour, float time) {
        if (!(time > LEAST_COLOUR_TIME)) {
            return true;
        }

        RibbonSlopes next;

        for (size_t i = 0; i < first.size(); i++) {
            // No line goes below 0, where no colour is.
            const float lowest = std::min(colour[i], std::max(colour[i] - RIBBON_COLOUR_TOLERANCE, 0.0f));
            next.least[i] = std::max(least[i], (lowest - first[i]) / time);
            next.most[i] = std::min(most[i], (colour[i] + RIBBON_COLOUR_TOLERANCE - first[i]) / time);

            if (next.least[i] > next.most[i]) {
                return false;
            }

            next.best[i] = std::clamp((colour[i] - first[i]) / time, next.least[i], next.most[i]);
        }

        *this = next;
        return true;
    }
};

/// The part of a line through the first colour of its pieces.
RibbonPart PartOf(const RibbonPiece& first, uint32_t pieces, const RibbonColour& slope) {
    RibbonPart part;
    part.pieces = pieces;

    for (size_t i = 0; i < slope.size(); i++) {
        part.colourAtBirth[i] = first.colourFrom[i] - slope[i] * first.from;
        part.colourAtEnd[i] = first.colourFrom[i] + slope[i] * (1.0f - first.from);
    }

    return part;
}

Vector3 EndOf(const std::array<Vector3, 4>& cubic) {
    return Mix(Mix(cubic[0], 1.0f, cubic[1], 1.0f), 1.0f, Mix(cubic[2], 1.0f, cubic[3], 1.0f), 1.0f);
}

} // namespace

uint32_t MakeRibbonCurve(std::span<const RibbonPoint> points, float life, std::vector<RibbonPiece>& to) {
    uint32_t made = 0;

    if (!(life > 0.0f)) {
        return made;
    }

    for (size_t i = 0; i + 1 < points.size() && points[i].age < life; i++) {
        const RibbonPoint& from = points[i];
        const RibbonPoint& next = points[i + 1];
        const float time = next.age - from.age;

        // Two points of one moment are one.
        if (!(time > SAME_TIME)) {
            continue;
        }

        const float share = std::min((life - from.age) / time, 1.0f);
        RibbonPiece& piece = to.emplace_back();
        piece.from = from.age / life;
        piece.to = std::min(next.age / life, 1.0f);
        piece.colourFrom = from.colour;
        piece.colourTo = share < 1.0f ? Mix(from.colour, next.colour, share) : next.colour;
        made++;

        for (size_t side = 0; side < piece.sides.size(); side++) {
            const Vector3 start = from.sides[side];
            const Vector3 way = Mix(next.sides[side], 1.0f, start, -1.0f);
            const Vector3 first = Mix(SlopeAt(points, i, side), time, {}, 0.0f);
            const Vector3 last = Mix(SlopeAt(points, i + 1, side), time, {}, 0.0f);
            // Cut at `share`: what t is multiplied by goes into the numbers.
            piece.sides[side] = { start, Mix(first, share, {}, 0.0f), Mix(way, 3.0f * share * share, Mix(first, 2.0f, last, 1.0f), -share * share), Mix(way, -2.0f * share * share * share, Mix(first, 1.0f, last, 1.0f), share * share * share) };
            piece.ends[side] = share < 1.0f ? EndOf(piece.sides[side]) : next.sides[side];
        }
    }

    return made;
}

uint32_t MakeRibbonParts(std::span<const RibbonPiece> pieces, std::vector<RibbonPart>& to) {
    uint32_t made = 0;

    for (size_t begin = 0; begin < pieces.size(); made++) {
        const RibbonPiece& first = pieces[begin];
        const size_t blockEnd = std::min(pieces.size(), (begin / RIBBON_MOST_PIECES + 1) * RIBBON_MOST_PIECES);
        RibbonSlopes slopes;
        size_t end = begin;

        while (end < blockEnd && slopes.Narrow(first.colourFrom, pieces[end].colourTo, pieces[end].to - first.from)) {
            end++;
        }

        to.push_back(PartOf(first, static_cast<uint32_t>(end - begin), slopes.best));
        begin = end;
    }

    return made;
}

uint32_t MakeCoarseRibbonParts(std::span<const RibbonPiece> pieces, std::vector<RibbonPart>& to) {
    const uint32_t made = RibbonCurves(pieces.size());

    for (; !pieces.empty(); pieces = pieces.subspan(to.back().pieces)) {
        const uint32_t count = static_cast<uint32_t>(std::min<size_t>(pieces.size(), RIBBON_MOST_PIECES));
        const RibbonPiece& first = pieces.front();
        const RibbonPiece& last = pieces[count - 1];
        const float time = last.to - first.from;
        RibbonColour slope = {};

        for (size_t i = 0; time > LEAST_COLOUR_TIME && i < slope.size(); i++) {
            slope[i] = (last.colourTo[i] - first.colourFrom[i]) / time;
        }

        to.push_back(PartOf(first, count, slope));
    }

    return made;
}

void CutRibbons(std::span<const RibbonPiece> pieces, std::span<RibbonCut> ribbons, RibbonRoom room, std::vector<RibbonPart>& parts) {
    // First what each needs at least, so that near ribbons with many draws do not take it from the others.
    for (RibbonCut& ribbon : std::views::reverse(ribbons)) {
        const uint32_t curves = RibbonCurves(ribbon.pieceCount);
        ribbon.partCount = curves <= std::min(room.curves, room.parts) ? curves : 0;
        room.curves -= ribbon.partCount;
        room.parts -= ribbon.partCount;
    }

    for (RibbonCut& ribbon : std::views::reverse(ribbons)) {
        if (!ribbon.partCount) {
            continue;
        }

        const std::span<const RibbonPiece> own = pieces.subspan(ribbon.firstPiece, ribbon.pieceCount);
        const uint32_t least = ribbon.partCount;
        ribbon.firstPart = static_cast<uint32_t>(parts.size());
        ribbon.partCount = MakeRibbonParts(own, parts);

        if (ribbon.partCount - least > room.parts) {
            parts.resize(ribbon.firstPart);
            ribbon.partCount = MakeCoarseRibbonParts(own, parts);
        }

        room.parts -= ribbon.partCount - least;
    }
}

ProgramPair RibbonPrograms(uint32_t textures, bool softEdge) {
    const uint32_t entry = (softEdge ? SOFT_ENTRY : 0) + (textures == RIBBON_MOST_TEXTURES ? THREE_TEXTURES_ENTRY : 0);
    return { { PROGRAMS, entry, Stage::Vertex }, { PROGRAMS, entry, Stage::Pixel } };
}

bool FillRibbonLook(const Matrix& toView, const Matrix& viewToClip, const RibbonLook& look, const RibbonPart& part, std::span<std::byte> to) {
    LookBlock block;

    for (uint32_t i = 0; i < 4; i++) {
        const float* const row = toView.m.data() + i * 4;
        const auto number = [&](uint32_t k) { return row[0] * viewToClip.m[k] + row[1] * viewToClip.m[4 + k] + row[2] * viewToClip.m[8 + k] + row[3] * viewToClip.m[12 + k]; };
        block.toView[i] = { row[0], row[1], row[2], row[3] };
        block.toClip[i] = { number(0), number(1), number(2), number(3) };
    }

    for (size_t i = 0; i < look.layers.size(); i++) {
        const RibbonLayer& layer = look.layers[i];
        block.layers[i] = { layer.scale.x, layer.scale.y, layer.move.x, layer.move.y };
    }

    const auto row = [](const RibbonColour& colour) { return Row{ colour[0], colour[1], colour[2], colour[3] }; };
    block.colourAtBirth = row(part.colourAtBirth);
    block.colourAtEnd = row(part.colourAtEnd);
    return Give(block, to);
}

bool FillRibbonCurve(std::span<const RibbonPiece> pieces, std::span<std::byte> to, uint32_t steps) {
    if (pieces.empty() || pieces.size() > RIBBON_MOST_PIECES) {
        return false;
    }

    const uint32_t held = RIBBON_STEPS_BOUNDS.Hold(steps, RIBBON_STEPS);
    CurveBlock block;
    block.counts = { static_cast<float>(pieces.size() * held + 1), static_cast<float>(held), 1.0f, 1.0f };

    for (size_t i = 0; i < pieces.size(); i++) {
        for (size_t side = 0; side < 2; side++) {
            std::ranges::transform(pieces[i].sides[side], block.pieces[i].sides[side], PlaceRow);
        }

        block.points[i] = { pieces[i].from, pieces[i].from, 0.0f, 1.0f };
    }

    // The last step belongs to a piece of its own, of which only the start is read.
    const RibbonPiece& last = pieces.back();

    for (size_t side = 0; side < 2; side++) {
        block.pieces[pieces.size()].sides[side][0] = PlaceRow(last.ends[side]);
    }

    block.points[pieces.size()] = block.points[pieces.size() + 1] = { last.to, last.to, 0.0f, 1.0f };
    return Give(block, to);
}

bool FillRibbonPixel(bool linear, std::span<std::byte> to) {
    PixelBlock block;
    block.linear.x = linear ? 1.0f : 0.0f;
    return Give(block, to);
}

bool FillRibbonVertexRecord(const SceneFrame& frame, const RibbonBlocks& blocks, std::span<std::byte> to) {
    Record record = MakeUnreadRecord(blocks.unread, frame.black, frame.frame.clampSampler);
    record.blocks[LOOK_REGISTER] = blocks.look;
    record.blocks[CURVE_REGISTER] = blocks.curve;
    return Give(record, to);
}

bool FillRibbonPixelRecord(const SceneFrame& frame, const RibbonLook& look, const RibbonBlocks& blocks, std::span<std::byte> to) {
    Record record = MakeUnreadRecord(blocks.unread, frame.black, frame.frame.clampSampler);
    record.blocks[PIXEL_REGISTER] = blocks.pixel;

    for (uint32_t i = 0; i < RibbonTextures(look.textures); i++) {
        const RibbonLayer& layer = look.layers[i];
        record.images[i] = layer.picture;
        record.samplers[i] = PictureSampler(frame, layer.clampU, layer.clampV);
    }

    if (look.softEdge) {
        record.images[VIEW_DEPTH_IMAGE] = frame.viewDepth;
        record.samplers[VIEW_DEPTH_IMAGE] = frame.nearestSampler;
    }

    return Give(record, to);
}

} // namespace ModernPrograms
