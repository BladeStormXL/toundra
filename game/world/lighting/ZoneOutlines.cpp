#include "game/world/lighting/ZoneOutlines.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include "game/data/db2/LightRows.h"
#include "game/world/map/MapDefs.h"

namespace {

/// No map is as large, and the squares of such numbers still have room in a float.
constexpr float MOST_YARDS = 1.0e6f;

bool IsPlace(float value) {
    // The other way round, a number that is none would pass.
    return std::abs(value) <= MOST_YARDS;
}

float SquaredDistanceToEdge(const C2Vector& a, const C2Vector& b, const C2Vector& point) {
    const float px = point.x - a.x;
    const float py = point.y - a.y;
    const float ex = b.x - a.x;
    const float ey = b.y - a.y;
    const float t = (ey * py + ex * px) / (ey * ey + ex * ex);

    if (t < 0.0f) {
        return px * px + py * py;
    }

    // An edge without a length has no t, and its end is as good as its start.
    const float dx = t <= 1.0f ? point.x - (ex * t + a.x) : point.x - b.x;
    const float dy = t <= 1.0f ? point.y - (ey * t + a.y) : point.y - b.y;
    return dx * dx + dy * dy;
}

/// From a place to the line around it: less than 0 inside.
float SignedDistance(const std::vector<C2Vector>& points, const C2Vector& place) {
    float nearest = FLT_MAX;
    bool isInside = false;
    const C2Vector* previous = &points.back();

    for (const C2Vector& current : points) {
        nearest = std::min(nearest, SquaredDistanceToEdge(current, *previous, place));
        const bool crosses = (place.y > current.y && place.y <= previous->y) || (place.y > previous->y && place.y <= current.y);

        if (crosses && (place.y - current.y) / (previous->y - current.y) * (previous->x - current.x) + current.x < place.x) {
            isInside = !isInside;
        }

        previous = &current;
    }

    const float distance = std::sqrt(nearest);
    return isInside ? -distance : distance;
}

} // namespace

C2Vector ZoneOutlines::OnGround(float x, float y) {
    return C2Vector(-(y - HALF_WORLD_SIZE), -(x - HALF_WORLD_SIZE));
}

void ZoneOutlines::Measure(Outline& outline) {
    outline.bounds = { FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX };
    double twice = 0.0;

    for (size_t i = 0; i < outline.points.size(); i++) {
        const C2Vector& point = outline.points[i];
        const C2Vector& next = outline.points[(i + 1) % outline.points.size()];
        outline.bounds.minX = std::min(outline.bounds.minX, point.x);
        outline.bounds.minY = std::min(outline.bounds.minY, point.y);
        outline.bounds.maxX = std::max(outline.bounds.maxX, point.x);
        outline.bounds.maxY = std::max(outline.bounds.maxY, point.y);
        twice += static_cast<double>(point.x) * next.y - static_cast<double>(next.x) * point.y;
    }

    outline.bounds.minX -= MARGIN;
    outline.bounds.minY -= MARGIN;
    outline.bounds.maxX += MARGIN;
    outline.bounds.maxY += MARGIN;
    outline.area = static_cast<float>(std::abs(twice) * 0.5);
}

std::optional<ZoneOutlines::Outline> ZoneOutlines::MakeOutline(const ZoneLightRow& row, std::vector<const ZoneLightPointRow*> points) {
    if (points.size() < 3 || !IsPlace(row.low) || !IsPlace(row.high) || row.low >= row.high) {
        return std::nullopt;
    }

    std::sort(points.begin(), points.end(), [](const ZoneLightPointRow* a, const ZoneLightPointRow* b) { return a->order != b->order ? a->order < b->order : a->id < b->id; });
    Outline outline;
    outline.id = row.id;
    outline.lightId = row.lightId;
    outline.low = row.low;
    outline.high = row.high;
    outline.points.reserve(points.size());

    for (const ZoneLightPointRow* point : points) {
        if (!IsPlace(point->position[0]) || !IsPlace(point->position[1])) {
            return std::nullopt;
        }

        outline.points.push_back(OnGround(point->position[0], point->position[1]));
    }

    Measure(outline);
    return outline;
}

void ZoneOutlines::Sort(std::vector<Outline>& outlines) {
    std::sort(outlines.begin(), outlines.end(), [](const Outline& a, const Outline& b) { return a.area != b.area ? a.area > b.area : a.id < b.id; });
}

float ZoneOutlines::DepthAt(const Outline& outline, const C2Vector& place, float height) {
    const CAaRect& bounds = outline.bounds;

    if (!(place.x >= bounds.minX && place.x <= bounds.maxX && place.y >= bounds.minY && place.y <= bounds.maxY && height > outline.low && height < outline.high)) {
        return 0.0f;
    }

    const float margin = std::min(MARGIN, 0.5f * (outline.high - outline.low));
    const float inHeight = std::min(height - outline.low, outline.high - height) / margin * FULL_DEPTH;
    return std::max(std::min(MARGIN - SignedDistance(outline.points, place), inHeight), 0.0f);
}

uint32_t ZoneOutlines::Choose(std::span<const Outline> outlines, const C2Vector& place, float height, std::span<Chosen, MOST> chosen) {
    float parts[MOST] = {};
    uint32_t count = 0;
    // What the lights blended later leave to those before them: from the last to the first the part of each is known at once.
    float left = 1.0f;
    float mostLeftOut = 0.0f;

    for (size_t i = outlines.size(); i-- > 0 && left > 0.0f;) {
        const float depth = DepthAt(outlines[i], place, height);

        if (depth <= 0.0f) {
            continue;
        }

        const float weight = std::min(depth / FULL_DEPTH, 1.0f);
        const float part = left * weight;
        left *= 1.0f - weight;

        if (count == MOST) {
            const auto least = static_cast<uint32_t>(std::min_element(parts, parts + MOST) - parts);

            if (part <= parts[least]) {
                mostLeftOut = std::max(mostLeftOut, part);
                continue;
            }

            mostLeftOut = std::max(mostLeftOut, parts[least]);
            std::copy(parts + least + 1, parts + MOST, parts + least);
            std::copy(chosen.begin() + least + 1, chosen.end(), chosen.begin() + least);
            count--;
        }

        parts[count] = part;
        chosen[count++] = { outlines[i].lightId, depth };
    }

    if (mostLeftOut > 0.0f) {
        // Each gives up as much as the best of those left out had: where one takes the place of another both have nothing, and nothing jumps.
        uint32_t kept = 0;
        left = 1.0f;

        for (uint32_t i = 0; i < count; i++) {
            const float part = parts[i] - mostLeftOut;

            if (part > 0.0f) {
                chosen[kept++] = { chosen[i].lightId, part / left * FULL_DEPTH };
                left -= part;
            }
        }

        count = kept;
    }

    std::reverse(chosen.begin(), chosen.begin() + count);
    return count;
}
