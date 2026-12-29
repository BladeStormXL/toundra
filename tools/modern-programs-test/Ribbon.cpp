// The checks of the ribbons of the newer models, which need no graphics device: the curve through the points of a trail, its end
// at the end of the life, the lines through its colours and the draws these take, the blocks, by the sums the vertex program does with them done here a second time, the records, and with a
// player's files what the programs read.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>
#include "engine/graphics/device/modern-programs/Container.h"
#include "engine/graphics/device/modern-programs/Ribbon.h"
#include "engine/graphics/device/modern-programs/Translate.h"
#include "tools/modern-programs-test/Blocks.h"
#include "tools/modern-programs-test/Test.h"

namespace ModernProgramsTest {

using namespace ModernPrograms;

namespace {

uint32_t g_failures = 0;

void Expect(bool right, const char* what) {
    if (!right) {
        g_failures++;
        printf("wrong: ribbons: %s\n", what);
    }
}

constexpr RibbonBlocks SOME_BLOCKS = { 0x2000, 0x3000, 0x4000, 0x1000 };

/// What the vertex program makes of a vertex number.
struct Corner {
    Vector3 place;
    float u = 0.0f;
    float v = 0.0f;
    float age = 0.0f;
};

Corner CornerOf(const Bytes& block, uint32_t vertex) {
    const uint32_t side = vertex & 1;
    const uint32_t step = vertex >> 1;
    const uint32_t steps = static_cast<uint32_t>(FloatAt(block, 0, 1));
    const uint32_t piece = step / steps;
    const float t = std::clamp(static_cast<float>(step % steps) / static_cast<float>(steps) * FloatAt(block, 185 + piece, 3), 0.0f, 1.0f);
    const auto between = [&](size_t number) { return FloatAt(block, 185 + piece, number) + t * (FloatAt(block, 186 + piece, number) - FloatAt(block, 185 + piece, number)); };
    const size_t row = 1 + piece * 8 + side * 4;
    const auto along = [&](size_t number) { return FloatAt(block, row, number) + t * (FloatAt(block, row + 1, number) + t * (FloatAt(block, row + 2, number) + t * FloatAt(block, row + 3, number))); };
    return { { along(0), along(1), along(2) + between(2) }, between(0), static_cast<float>(side), between(1) / FloatAt(block, 0, 3) };
}

/// The colour the vertex program gives a vertex: from the one at birth to the one at the end of the life by its age, held to nothing.
RibbonColour ColourOf(const Bytes& look, const Bytes& curve, uint32_t vertex) {
    const float age = CornerOf(curve, vertex).age;
    RibbonColour colour;

    for (size_t i = 0; i < colour.size(); i++) {
        colour[i] = FloatAt(look, 12, i) + (FloatAt(look, 11, i) - FloatAt(look, 12, i)) * age;
    }

    return colour;
}

/// A turn around a point, two yards and three yards away from it, one point each `every` seconds.
std::vector<RibbonPoint> Circle(uint32_t count, float every, float turn) {
    std::vector<RibbonPoint> points(count);

    for (uint32_t i = 0; i < count; i++) {
        const float angle = turn * static_cast<float>(i);
        points[i].age = every * static_cast<float>(i);
        points[i].sides[0] = { 2.0f * std::cos(angle), 2.0f * std::sin(angle), 1.0f };
        points[i].sides[1] = { 3.0f * std::cos(angle), 3.0f * std::sin(angle), 1.0f };
    }

    return points;
}

Bytes CurveOf(std::span<const RibbonPiece> pieces) {
    Bytes block(RIBBON_CURVE_BYTES);
    Expect(FillRibbonCurve(pieces, block), "the block of a curve");
    return block;
}

bool IsAt(const Vector3& a, const Vector3& b) {
    return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z) < 1.0e-4f;
}

void CheckCurve() {
    // A seventh of a turn between two points: straight lines would be 0.29 yards inside the circle of three.
    const std::vector<RibbonPoint> points = Circle(8, 0.1f, 0.9f);
    std::vector<RibbonPiece> pieces;
    Expect(MakeRibbonCurve(points, 10.0f, pieces) == 7 && pieces.size() == 7, "a piece between each two points");
    const Bytes block = CurveOf(pieces);
    bool through = true;
    float least = 3.0f;

    for (uint32_t i = 0; i < RibbonVertices(7) / 2; i++) {
        const Corner inner = CornerOf(block, i * 2);
        const Corner outer = CornerOf(block, i * 2 + 1);

        if (i % RIBBON_STEPS == 0) {
            const RibbonPoint& point = points[i / RIBBON_STEPS];
            through = through && IsAt(inner.place, point.sides[0]) && IsAt(outer.place, point.sides[1]) && Near(inner.u, point.age / 10.0f) && Near(outer.age, point.age / 10.0f) && inner.v == 0.0f && outer.v == 1.0f;
        } else if (i > RIBBON_STEPS && i < 6 * RIBBON_STEPS) {
            least = std::min(least, std::hypot(outer.place.x, outer.place.y));
        }
    }

    Expect(through, "the curve goes through every point, and the first coordinate and the age are the share of the life");
    Expect(least > 2.9f, "between the points it is round");

    // A line at an even pace stays one, with even steps.
    std::vector<RibbonPoint> line(3);

    for (uint32_t i = 0; i < line.size(); i++) {
        line[i] = { { Vector3{ static_cast<float>(i), 0.0f, 0.0f }, Vector3{ static_cast<float>(i), 0.0f, 1.0f } }, 0.5f * static_cast<float>(i) };
    }

    pieces.clear();
    MakeRibbonCurve(line, 2.0f, pieces);
    const Bytes straight = CurveOf(pieces);
    bool isEven = true;

    for (uint32_t i = 0; i <= 2 * RIBBON_STEPS; i++) {
        isEven = isEven && IsAt(CornerOf(straight, i * 2).place, { static_cast<float>(i) / RIBBON_STEPS, 0.0f, 0.0f });
    }

    Expect(isEven, "a straight trail stays straight");
}

void CheckEnd() {
    const std::vector<RibbonPoint> points = Circle(8, 0.1f, 0.9f);
    std::vector<RibbonPiece> whole;
    std::vector<RibbonPiece> cut;
    MakeRibbonCurve(points, 10.0f, whole);
    Expect(MakeRibbonCurve(points, 0.35f, cut) == 4, "no piece after the end of the life");
    const Bytes block = CurveOf(cut);
    const Corner end = CornerOf(block, RibbonVertices(4) - 1);
    // Halfway through the fourth piece, two steps of four.
    const Corner same = CornerOf(CurveOf(whole), 2 * (3 * RIBBON_STEPS + 2) + 1);
    Expect(IsAt(end.place, same.place) && Near(end.age, 1.0f) && Near(end.u, 1.0f), "the ribbon ends on its curve, where its life does");

    std::vector<RibbonPiece> none;
    Expect(!MakeRibbonCurve(std::span(points).first(1), 1.0f, none) && !MakeRibbonCurve({}, 1.0f, none) && !MakeRibbonCurve(points, 0.0f, none) && none.empty(), "one point and a trail without a life have no curve");
    const std::vector<RibbonPoint> still(3, points[0]);
    Expect(!MakeRibbonCurve(still, 1.0f, none), "points of one moment are one");
    Bytes room(RIBBON_CURVE_BYTES);
    Expect(!FillRibbonCurve({}, room) && !FillRibbonCurve(std::vector<RibbonPiece>(RIBBON_MOST_PIECES + 1), room) && !FillRibbonCurve(whole, std::span(room).first(RIBBON_CURVE_BYTES - 1)), "a draw without a piece, with too many, and without room");

    // The longest draw, and the one after it, meet.
    const std::vector<RibbonPoint> longTrail = Circle(40, 0.01f, 0.1f);
    std::vector<RibbonPiece> all;
    MakeRibbonCurve(longTrail, 1.0f, all);
    const Corner last = CornerOf(CurveOf(std::span(all).first(RIBBON_MOST_PIECES)), RibbonVertices(RIBBON_MOST_PIECES) - 1);
    const Corner first = CornerOf(CurveOf(std::span(all).subspan(RIBBON_MOST_PIECES)), 1);
    Expect(IsAt(last.place, first.place) && Near(last.u, first.u), "two draws of a trail share a point");
}

/// The least, the most and what is outside: the same curve, cut in more or fewer pieces.
void CheckSteps() {
    std::vector<RibbonPiece> pieces;
    MakeRibbonCurve(Circle(40, 0.01f, 0.1f), 1.0f, pieces);
    pieces.resize(RIBBON_MOST_PIECES);
    const Bytes usual = CurveOf(pieces);

    for (const uint32_t steps : { 0u, RIBBON_STEPS_BOUNDS.least, RIBBON_STEPS, RIBBON_STEPS_BOUNDS.most, 9u, UINT32_MAX }) {
        const uint32_t held = std::clamp(steps, RIBBON_STEPS_BOUNDS.least, RIBBON_STEPS_BOUNDS.most);
        Bytes block(RIBBON_CURVE_BYTES);
        const bool areHeld = FillRibbonCurve(pieces, block, steps) && AllNumbers(block) && FloatAt(block, 0, 1) == static_cast<float>(held);
        const bool startsWithin = RibbonFirstVertex(RIBBON_MOST_PIECES, steps) == 2 * RIBBON_MOST_PIECES * held;
        Expect(areHeld, "the steps in the block of a curve");
        Expect(startsWithin, "the first vertex of a draw goes by the same steps");
        Expect(steps != RIBBON_STEPS || block == usual, "the usual steps are those of a draw that says nothing");
        Expect(RibbonVertices(RIBBON_MOST_PIECES, steps) == 2 * (RIBBON_MOST_PIECES * held + 1) && RibbonVertices(RIBBON_MOST_PIECES, steps) <= RIBBON_MOST_VERTICES && RibbonVertices(0, steps) == 0, "no draw has more vertices than there are numbers");

        // With other steps the corners would be read outside of the block.
        if (!areHeld || !startsWithin) {
            continue;
        }

        bool meets = true;

        for (uint32_t piece = 0; piece <= RIBBON_MOST_PIECES; piece++) {
            for (uint32_t side = 0; side < 2; side++) {
                const Corner here = CornerOf(block, RibbonFirstVertex(piece, steps) + side);
                const Corner there = CornerOf(usual, RibbonFirstVertex(piece) + side);
                meets = meets && IsAt(here.place, there.place) && Near(here.u, there.u) && Near(here.age, there.age);
            }
        }

        Expect(meets, "the points of the trail stay where they are with any steps");
    }
}

/// How far the draws of a trail are from the colours of its points at most, with what of it is below 0, and how many draws it has.
struct Drawn {
    float worst = 0.0f;
    float least = 1.0f;
    size_t parts = 0;
    /// Each draw begins where the one before ends, to the last bit.
    bool isWhole = true;
};

bool IsSame(const Corner& a, const Corner& b) {
    return a.place.x == b.place.x && a.place.y == b.place.y && a.place.z == b.place.z && a.u == b.u && a.v == b.v && a.age == b.age;
}

Drawn DrawnOf(std::span<const RibbonPoint> points, float life) {
    std::vector<RibbonPiece> pieces;
    std::vector<RibbonPart> parts;
    MakeRibbonCurve(points, life, pieces);
    Drawn drawn;
    drawn.parts = MakeRibbonParts(pieces, parts);
    Expect(drawn.parts == parts.size(), "the count of the draws");
    size_t piece = 0;
    std::array<Corner, 2> last;

    for (const RibbonPart& part : parts) {
        const SceneFrame frame = SomeFrame();
        Bytes look(RIBBON_LOOK_BYTES);
        FillRibbonLook(frame.frame.groundToView, frame.frame.viewToClip, {}, part, look);
        const uint32_t before = static_cast<uint32_t>(piece % RIBBON_MOST_PIECES);

        if (!part.pieces || piece + part.pieces > pieces.size() || before + part.pieces > RIBBON_MOST_PIECES) {
            Expect(false, "every draw has pieces, no more than there are, and all of one curve block");
            return drawn;
        }

        // The block all draws of these pieces share.
        const size_t block = piece - before;
        const Bytes curve = CurveOf(std::span(pieces).subspan(block, std::min<size_t>(pieces.size() - block, RIBBON_MOST_PIECES)));
        const uint32_t vertex = RibbonFirstVertex(before);

        for (uint32_t i = 0; i <= part.pieces; i++) {
            const RibbonColour& right = i ? pieces[piece + i - 1].colourTo : pieces[piece].colourFrom;
            const RibbonColour colour = ColourOf(look, curve, vertex + i * RIBBON_STEPS * 2 + 1);

            for (size_t k = 0; k < colour.size(); k++) {
                drawn.worst = std::max(drawn.worst, std::abs(colour[k] - right[k]));
                drawn.least = std::min(drawn.least, colour[k]);
            }
        }

        for (uint32_t side = 0; side < 2; side++) {
            drawn.isWhole = drawn.isWhole && (!piece || IsSame(last[side], CornerOf(curve, vertex + side)));
            last[side] = CornerOf(curve, vertex + RibbonVertices(part.pieces) - 2 + side);
        }

        piece += part.pieces;
    }

    Expect(piece == pieces.size(), "the draws have every piece");
    return drawn;
}

void CheckColours() {
    // What the rounding of the numbers adds to the tolerance.
    constexpr float NEAR = RIBBON_COLOUR_TOLERANCE + 1.0e-5f;
    std::vector<RibbonPoint> points = Circle(40, 0.01f, 0.1f);

    for (RibbonPoint& point : points) {
        point.colour = { 0.1f, 0.2f, 0.3f, 0.4f };
    }

    std::vector<RibbonPiece> pieces;
    std::vector<RibbonPart> parts;
    MakeRibbonCurve(points, 1.0f, pieces);
    Expect(MakeRibbonParts(pieces, parts) == 2 && parts[0].pieces == RIBBON_MOST_PIECES && parts[1].pieces == 39 - RIBBON_MOST_PIECES, "one colour does not cut a trail");
    Expect(std::ranges::all_of(parts, [&](const RibbonPart& part) { return part.colourAtBirth == points[0].colour && part.colourAtEnd == points[0].colour; }), "one colour stays the same to the last bit");
    parts.clear();
    Expect(!MakeRibbonParts({}, parts) && parts.empty(), "no piece, no draw");

    // A line far from both ends of the life: its two colours are beyond what it shows.
    points = Circle(11, 0.05f, 0.1f);

    for (RibbonPoint& point : points) {
        point.age += 0.25f;
        point.colour = { 1.0f, 1.0f, 1.0f, 2.0f * (point.age - 0.25f) };
    }

    const Drawn line = DrawnOf(points, 1.0f);
    pieces.clear();
    MakeRibbonCurve(points, 1.0f, pieces);
    MakeRibbonParts(pieces, parts);
    Expect(line.parts == 1 && line.worst < NEAR && Near(parts[0].colourAtBirth[3], -0.5f) && Near(parts[0].colourAtEnd[3], 1.5f), "a line is one draw, and goes on past it");

    // Up and down again: one break, at the point where it turns.
    for (size_t i = 0; i < points.size(); i++) {
        points[i].age -= 0.25f;
        points[i].colour[3] = i < 4 ? 0.25f * static_cast<float>(i) : 1.0f - 0.125f * static_cast<float>(i - 4);
    }

    points[4].colour[3] = 1.0f;
    const Drawn bent = DrawnOf(points, 1.0f);
    pieces.clear();
    parts.clear();
    MakeRibbonCurve(points, 1.0f, pieces);
    MakeRibbonParts(pieces, parts);
    Expect(bent.parts == 2 && bent.worst < NEAR && parts[0].pieces == 4, "a draw ends where the line breaks");

    // The end of the life between two points has the colour between theirs.
    pieces.clear();
    MakeRibbonCurve(points, 0.475f, pieces);
    Expect(Near(pieces.back().colourTo[3], (points[9].colour[3] + points[10].colour[3]) / 2.0f), "the colour at the end of the life");

    // Less than a step of 8 bits is no break.
    for (size_t i = 0; i < points.size(); i++) {
        points[i].colour[3] = 0.5f + (i % 2 ? 0.4f : 0.0f) / 255.0f;
    }

    Expect(DrawnOf(points, 1.0f).parts == 1, "a draw goes on over what no picture shows");

    // A round fall to nothing: fewer draws than pieces, each colour near, none below 0.
    points = Circle(61, 0.01f, 0.1f);

    for (size_t i = 0; i < points.size(); i++) {
        const float share = std::max(1.0f - static_cast<float>(i) / 50.0f, 0.0f);
        points[i].colour = { 1.0f - share, 0.5f, share, share * share };
    }

    const Drawn round = DrawnOf(points, 1.0f);
    Expect(round.parts > 3 && round.parts < 20 && round.worst < NEAR && round.least > -1.0e-5f, "a colour that bends takes a few draws");
    Expect(round.isWhole && bent.isWhole, "two draws share their point to the last bit, within a curve block and between two");

    // Two points almost of one moment, with two colours.
    points = Circle(5, 0.1f, 0.1f);
    points[1].age = 2.0e-5f;
    points[0].colour[3] = 0.0f;
    pieces.clear();
    parts.clear();
    MakeRibbonCurve(points, 1.0f, pieces);
    MakeRibbonParts(pieces, parts);
    Expect(std::ranges::all_of(parts, [](const RibbonPart& part) { return std::abs(part.colourAtBirth[3]) < 1.0e4f && std::abs(part.colourAtEnd[3]) < 1.0e4f; }), "no line is too steep for the numbers of a block");
}

void CheckRoom() {
    // Three trails of 30 pieces, two curve blocks each, whose colour bends in every piece.
    std::vector<RibbonPoint> points = Circle(31, 0.03f, 0.1f);

    for (size_t i = 0; i < points.size(); i++) {
        points[i].colour[3] = i % 2 ? 1.0f : 0.25f;
    }

    std::vector<RibbonPiece> pieces;
    std::vector<RibbonCut> ribbons(3);

    for (RibbonCut& ribbon : ribbons) {
        ribbon.firstPiece = static_cast<uint32_t>(pieces.size());
        ribbon.pieceCount = MakeRibbonCurve(points, 1.0f, pieces);
    }

    std::vector<RibbonPart> parts;
    const auto cut = [&](uint32_t curves, uint32_t draws, std::array<uint32_t, 3> right) {
        parts.clear();
        CutRibbons(pieces, ribbons, { curves, draws }, parts);
        uint32_t made = 0;

        for (size_t i = 0; i < ribbons.size(); i++) {
            uint32_t held = 0;

            for (uint32_t part = 0; part < ribbons[i].partCount; part++) {
                held += parts[ribbons[i].firstPart + part].pieces;
            }

            if (ribbons[i].partCount != right[i] || (right[i] && held != ribbons[i].pieceCount)) {
                return false;
            }

            made += ribbons[i].partCount;
        }

        return made == parts.size() && made <= draws;
    };

    Expect(cut(6, 90, { 30, 30, 30 }), "with room every ribbon has all of its draws");
    Expect(cut(6, 89, { 2, 30, 30 }), "without it the furthest has one draw for each curve block");
    Expect(cut(6, 33, { 2, 2, 2 }) && cut(6, 6, { 2, 2, 2 }), "then the nearest too");
    Expect(parts[0].pieces == RIBBON_MOST_PIECES && Near(parts[0].colourAtBirth[3], 0.25f) && Near(parts[0].colourAtEnd[3], 0.25f), "on the line from the first colour of the block to the last");
    Expect(cut(6, 5, { 0, 2, 2 }) && cut(5, 90, { 0, 30, 30 }) && cut(3, 90, { 0, 0, 30 }) && cut(0, 0, { 0, 0, 0 }), "and at last the furthest is left out");
}

RibbonLook SomeLook() {
    RibbonLook look;
    look.textures = 3;
    look.layers[0] = { { 0.5f, 0.25f }, { 0.125f, 0.75f }, 41, true, true };
    look.layers[1] = { { 2.0f, 3.0f }, { 0.375f, 0.0f }, 42, false, true };
    look.layers[2] = { { 1.0f, 1.0f }, { 0.0f, 0.0f }, 43, false, false };
    look.softEdge = true;
    return look;
}

void CheckBlocks() {
    const SceneFrame frame = SomeFrame();
    const Matrix& toView = frame.frame.groundToView;
    Bytes look(RIBBON_LOOK_BYTES);
    const RibbonPart part = { 1, { 0.1f, 0.2f, 0.3f, 0.4f }, { 0.5f, 0.6f, 0.7f, 1.5f } };
    Expect(FillRibbonLook(toView, frame.frame.viewToClip, SomeLook(), part, look) && !FillRibbonLook(toView, frame.frame.viewToClip, SomeLook(), part, std::span(look).first(RIBBON_LOOK_BYTES - 1)), "the block of the look");
    Expect(RowIs(look, 1, -1.0f, 0.0f, 0.0f, 0.0f) && RowIs(look, 3, 20.0f, -30.0f, -10.0f, 1.0f), "the rows to view space");
    Expect(RowIsNear(look, 4, 0.0f, 0.0f, 1.25f, 1.0f) && RowIsNear(look, 7, 30.0f, -75.0f, -13.0f, -10.0f), "the rows to clip space");
    Expect(RowIs(look, 8, 0.5f, 0.25f, 0.125f, 0.75f) && RowIs(look, 9, 2.0f, 3.0f, 0.375f, 0.0f) && RowIs(look, 10, 1.0f, 1.0f, 0.0f, 0.0f), "each texture has its own scale and move");
    Expect(RowIs(look, 11, 0.5f, 0.6f, 0.7f, 1.5f) && RowIs(look, 12, 0.1f, 0.2f, 0.3f, 0.4f), "the colours at the end of the life and at birth");
    Bytes pixel(RIBBON_PIXEL_BYTES);
    Expect(FillRibbonPixel(true, pixel) && FloatAt(pixel, 0, 0) > 0.0f && FillRibbonPixel(false, pixel) && FloatAt(pixel, 0, 0) == 0.0f, "the space of the light");
}

struct Records {
    Bytes vertex = Bytes(RECORD_BYTES);
    Bytes pixel = Bytes(RECORD_BYTES);
};

Records RecordsOf(const SceneFrame& frame, const RibbonLook& look) {
    Records records;
    Expect(FillRibbonVertexRecord(frame, SOME_BLOCKS, records.vertex) && FillRibbonPixelRecord(frame, look, SOME_BLOCKS, records.pixel), "the records");
    return records;
}

void CheckRecords() {
    const SceneFrame frame = SomeFrame();
    const Records soft = RecordsOf(frame, SomeLook());
    Expect(AddressAt(soft.vertex, 0) == 0x2000 && AddressAt(soft.vertex, 8) == 0x3000 && AddressAt(soft.pixel, 8) == 0x4000 && AddressAt(soft.pixel, 64) == 0x1000, "the blocks of the records");
    Expect(ImageAt(soft.pixel, 0) == 41 && ImageAt(soft.pixel, 1) == 42 && ImageAt(soft.pixel, 2) == 43 && ImageAt(soft.pixel, 3) == frame.viewDepth, "the pictures");
    Expect(SamplerAt(soft.pixel, 0) == frame.clampBothSampler && SamplerAt(soft.pixel, 1) == frame.clampVSampler && SamplerAt(soft.pixel, 2) == frame.frame.layerSampler && SamplerAt(soft.pixel, 3) == frame.nearestSampler, "their samplers");
    RibbonLook plain = SomeLook();
    plain.textures = 1;
    plain.softEdge = false;
    const Records hard = RecordsOf(frame, plain);
    Expect(ImageAt(hard.pixel, 0) == 41 && ImageAt(hard.pixel, 1) == frame.black && ImageAt(hard.pixel, 3) == frame.black, "one texture and a hard edge name one picture");
    Expect(RibbonTextures(0) == 1 && RibbonTextures(2) == 1 && RibbonTextures(3) == 3, "two textures are drawn as one");
    std::set<uint32_t> entries;

    for (const uint32_t textures : { 1u, 3u }) {
        for (const bool isSoft : { false, true }) {
            const ProgramPair pair = RibbonPrograms(textures, isSoft);
            Expect(pair.vertex.entry == pair.pixel.entry && pair.vertex.stage == Stage::Vertex && pair.pixel.stage == Stage::Pixel, "the two programs of a draw go together");
            entries.insert(pair.vertex.entry);
        }
    }

    Expect(entries.size() == 4, "four pairs of programs");
}

} // namespace

uint32_t RunRibbonChecks() {
    g_failures = 0;
    CheckCurve();
    CheckEnd();
    CheckSteps();
    CheckColours();
    CheckRoom();
    CheckBlocks();
    CheckRecords();
    return g_failures;
}

uint32_t RunRibbonFolderChecks(const std::filesystem::path& folder, const Validator& validator) {
    g_failures = 0;
    std::error_code error;
    uint32_t checked = 0;

    for (const std::filesystem::directory_entry& entry : std::filesystem::recursive_directory_iterator(folder, error)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".bls" || entry.path().stem().string() != RibbonPrograms(1, false).vertex.container) {
            continue;
        }

        const Bytes bytes = ReadFile(entry.path());
        Container container;

        if (!container.Open(bytes, nullptr)) {
            continue;
        }

        for (const uint32_t textures : { 1u, 3u }) {
            for (const bool isSoft : { false, true }) {
                const ProgramPair pair = RibbonPrograms(textures, isSoft);
                const bool isVertex = container.ProgramStage() == Stage::Vertex;
                Bytes program;
                Translation translation;
                std::string message;

                if (!container.Program(isVertex ? pair.vertex.entry : pair.pixel.entry, program, &message) || !Translate(program, {}, translation, &message)) {
                    Expect(false, "a program is in its file and translates");
                    continue;
                }

                checked++;
                Expect(!validator.Available() || validator.Validate(translation.spirv, message), "a program is valid once translated");
                std::set<uint32_t> wanted = isVertex ? std::set<uint32_t>{ 0, 1, 300 } : std::set<uint32_t>{ 1, 8, 100, 200 };

                if (!isVertex && textures == 3) {
                    wanted.insert({ 101, 102, 201, 202 });
                }

                if (!isVertex && isSoft) {
                    wanted.insert({ 103, 203 });
                }

                const Reads reads = ReadsOf(translation.spirv, isVertex ? Stage::Vertex : Stage::Pixel);
                Expect(reads.places == wanted, "a program reads what its record gives and nothing else");

                if (reads.places != wanted) {
                    printf("       %s %u reads:", isVertex ? "vertex" : "pixel", pair.vertex.entry);

                    for (const uint32_t place : reads.places) {
                        printf(" %u", place);
                    }

                    printf("\n");
                }
            }
        }
    }

    Expect(checked == 8, "every program is in the folder");
    printf("programs of the folder for the ribbons: %u checked\n", checked);
    return g_failures;
}

} // namespace ModernProgramsTest
