#pragma once

#include <array>
#include <cstdint>
#include "engine/graphics/device/modern-programs/SunRays.h"

class CGxTex;

/** A corner of the glare of the sun. */
struct SunGlareCorner {
    ModernPrograms::Vector3 place;
    /// Red to alpha: ModernPrograms::SunGlareColour.
    std::array<float, 4> colour = {};
    ModernPrograms::Vector2 texel;
};

/** The glare of a view, with its rays. It is read during the call alone. */
struct SunRaysView {
    ModernPrograms::SunRaySettings settings;
    /// Those of SunRaysRenderer::Find.
    ModernPrograms::SunRayValues values;
    /// One that has rays.
    ModernPrograms::SunRayChoice choice;
    /// Whole triangles.
    std::array<SunGlareCorner, 6> corners;
    /// From the space of the corners to the clip space of the game.
    ModernPrograms::Matrix toClip;
    CGxTex* texture = nullptr;
};

/**
 * Draws the glare of the sun with its rays, by the programs of the player's files (modern-programs/SunRays.h).
 *
 * It never waits: while something is missing the caller draws the glare it has without them. It takes no memory before the first view with
 * rays. Some seconds after the last one it gives back its pictures, and them alone: the records of the draws, some kilobytes, and the
 * pipelines stay as long as the device. On the main thread, outside of jobs.
 */
class SunRaysRenderer {
    public:
    enum class State : uint8_t {
        Ready,
        /// The programs or their pipelines are on their way, or the card has no memory for now.
        Loading,
        /// The setting has no rays, the player has no such programs, the card refused them, or the view is not all of the picture.
        Refused,
    };

    struct Found {
        State state = State::Refused;
        /// What the choice is made with. They differ with the depth the rays can be made from.
        ModernPrograms::SunRayValues values;
    };

    /**
     * Asks for what the rays need in the view being drawn. No memory is taken.
     *
     * @param skyDepth  the number of the depth buffer from which on nothing but the sky was drawn
     */
    virtual Found Find(const ModernPrograms::SunRaySettings& settings, float skyDepth) = 0;
    /**
     * Draws over the back buffer: after all that hides the sun, the mountains of the horizon too, and before what works on the finished
     * picture. In the viewport and the scissor of now.
     *
     * @return false when nothing was drawn
     */
    virtual bool Draw(const SunRaysView& view) = 0;
    /// For the tools: what its pictures take.
    virtual uint64_t Bytes() const = 0;

    protected:
    ~SunRaysRenderer() = default;
};
