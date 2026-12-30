#pragma once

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

/**
 * Whether a building of the low detail of the map is left out, because the far objects have the same one. It stays where they do not show it: with
 * a number they do not list, for as long as its parts are on their way or when it has none, and from where it begins to go away with the distance
 * on.
 *
 * @param distance  from the eye to the middle of the far one
 * @param edge      where the far objects begin to go away
 */
constexpr bool LeavesOutLowDetail(bool isListed, bool hasParts, float distance, float edge) {
    return isListed && hasParts && distance <= edge;
}
