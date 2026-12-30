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
