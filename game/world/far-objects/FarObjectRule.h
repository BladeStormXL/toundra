#pragma once

#include <algorithm>

/**
 * Which of the two projections of the picture shows a far object. The main one goes to `end`, the horizon from there on, and what crosses it
 * is drawn in both: neither shows the whole of it.
 *
 * The full tiles stand in the main projection alone. So the far object is all there is past the end, and before it, it stands in for the near
 * one until that one can be drawn.
 */
struct FarObjectSides {
    bool horizon = false;
    bool main = false;

    /**
     * @param nearest, farthest  from the eye along the way it looks, to the first and the last of the box of the object
     * @param isNearDrawn        the full tiles have the object, and it can be drawn now, or they are there and leave it out
     */
    static constexpr FarObjectSides Of(float nearest, float farthest, float end, bool isNearDrawn) {
        return { .horizon = farthest > end, .main = nearest < end && farthest > 0.0f && !isNearDrawn };
    }
};

/// Of a far object: what fades to less is not drawn.
constexpr float LEAST_SEEN = 0.01f;
/// The last part of the reach, over which objects go away where no fog hides its end, and of the full tiles, over which small buildings do past
/// them.
constexpr float FAR_EDGE = 0.05f;

/// Where objects begin to go away before the end of the reach, past the full tiles.
constexpr float FarEdge(float nearEnd, float reach) {
    return std::max(reach * (1.0f - FAR_EDGE), nearEnd);
}

/// How much is left of an object there.
constexpr float ShareAtFarEdge(float distance, float nearEnd, float reach) {
    const float start = FarEdge(nearEnd, reach);
    return distance <= start ? 1.0f : distance >= reach ? 0.0f : (reach - distance) / (reach - start);
}

/**
 * How much of a far building is drawn. The full tiles show a building however small it is: here it goes away little by little from their end on.
 *
 * @param seen      by its size on the screen (DetailLevels::ShareSeen)
 * @param distance  from the eye to its middle
 * @param nearEnd   that of the full tiles
 */
constexpr float FarBuildingShare(float seen, float distance, float nearEnd, float reach) {
    const float gone = (distance - nearEnd) / (nearEnd * FAR_EDGE);
    return std::min(std::max(seen, std::clamp(1.0f - gone, 0.0f, 1.0f)), ShareAtFarEdge(distance, nearEnd, reach));
}

/**
 * Whether a building of the low detail of the map is left out, because the far objects draw the same one. It stays where they do not: with a
 * number they do not list, for as long as its parts are on their way or when it has none, and where it is too small or too far for them. So one
 * of the two is there at any distance, and never both.
 *
 * @param share  FarBuildingShare of the far one
 */
constexpr bool LeavesOutLowDetail(bool isListed, bool hasParts, float share) {
    return isListed && hasParts && share > LEAST_SEEN;
}
