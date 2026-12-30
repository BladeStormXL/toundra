#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>
#include "engine/math/C2Vector.h"
#include "engine/math/geometry/CAaRect.h"

struct ZoneLightPointRow;
struct ZoneLightRow;

/**
 * The parts of a map that have a light of their own by their outline: a line around them on the ground, between two heights. Numbers alone:
 * ZoneLights has those of the loaded map.
 */
namespace ZoneOutlines {

/// The most lights of outlines one place takes.
inline constexpr uint32_t MOST = 5;
/// How far on each side of the line the light comes and goes, in yards.
inline constexpr float MARGIN = 50.0f;
/// The depth from which the light is whole. 0 is the outer side of the margin.
inline constexpr float FULL_DEPTH = 2.0f * MARGIN;

/** One part of a map. */
struct Outline {
    uint32_t id = 0;
    int32_t lightId = 0;
    /// Nothing at these heights and past them.
    float low = 0.0f;
    float high = 0.0f;
    /// In order around it, as OnGround gives them.
    std::vector<C2Vector> points;
    /// Of the points, with the margin around them.
    CAaRect bounds = {};
    float area = 0.0f;
};

/** The light of an outline at a place. */
struct Chosen {
    int32_t lightId = 0;
    /// From 0 to FULL_DEPTH and more.
    float depth = 0.0f;
};

/** A place of the world on the ground, in yards from the corner of the map its files start at: x to the east, y to the south. */
C2Vector OnGround(float x, float y);

/** Works out the bounds and the area from the points. */
void Measure(Outline& outline);

/**
 * The outline of a row.
 *
 * @param points  those of the row, in any order
 * @return none when it has fewer than three points, or a point or a height that is no place, or no room between its heights
 */
std::optional<Outline> MakeOutline(const ZoneLightRow& row, std::vector<const ZoneLightPointRow*> points);

/**
 * Puts outlines in the order they are blended in, the largest first: one that is inside another then shows over it. The files have small
 * ones with a lower number than the one around them and small ones with a higher number, so the number alone does not say it.
 */
void Sort(std::vector<Outline>& outlines);

/**
 * How deep a place is in an outline: FULL_DEPTH from the margin inside the line on, half of it on the line, 0 the margin outside it. Under the
 * top and over the bottom the light comes over the same length, but all of it inside: the files have outlines of the same line one over the
 * other that share 100 yards of height, and in the middle of those both are whole. One that is less high than twice that length is whole in the
 * middle of its height.
 *
 * @param place  as OnGround gives it
 */
float DepthAt(const Outline& outline, const C2Vector& place, float height);

/**
 * The lights of a place. Where there are more than MOST those with the least part in the blend are left out: one that a later one
 * covers wholly has none, however deep the place is in it. The others then give up as much as the best of those had, to what is under them
 * all, so that the light does not jump where one takes the place of another.
 *
 * @param outlines  in the order of the blend
 * @param chosen    in the same order
 * @return how many
 */
uint32_t Choose(std::span<const Outline> outlines, const C2Vector& place, float height, std::span<Chosen, MOST> chosen);

} // namespace ZoneOutlines
