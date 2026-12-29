#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include "engine/models/data/ModelData.h"

/**
 * How the particles of a newer file fade near what is behind them, and by their distance.
 *
 * The programs show what each number does and its unit: a share of clamp((depth behind - depth) * rate, 0, 1) for each corner, a form of that
 * curve from the power 1.2 to the power 0.7, and one over the distance where all is gone. They do not show which emitters are soft, nor where
 * the numbers come from. That the flag of the model decides fits all files read: only models with emitters have it. The length by the size of
 * the particle fits a rate given by corner. The two ends of the length, the two angles and the least distance are not shown by anything.
 */
namespace ParticleEdges {
    /// What the player wants.
    enum class Rule : uint8_t {
        /// Every blended emitter is soft over one yard.
        OneYard,
        ByFile,
        /// And they fade near the eye and far away.
        ByFileAndDistance,
    };

    /// The rule where the player chose none, as the text of the setting.
    constexpr char DEFAULT_RULE[] = "1";

    /// No particle is gone nearer than this, in yards, where the player chose nothing.
    constexpr float LEAST_FARTHEST = 1000.0f;

    struct Settings {
        Rule rule = static_cast<Rule>(DEFAULT_RULE[0] - '0');
        /// How far the world is drawn, in yards.
        float farClip = 0.0f;
        /// No particle is gone nearer than this, in yards.
        float leastFarthest = LEAST_FARTHEST;
    };

    /// The yards a soft edge takes, at least and at most.
    constexpr float SHORTEST = 0.01f;
    constexpr float LONGEST = 2.5f;
    /// The eye looks down this much, as the sine of the angle, where the form of the edge starts to change, and one over what is left until
    /// it is changed whole: 45 and 75 degrees.
    constexpr float FORM_STARTS = 0.70710677f;
    constexpr float FORM_SLOPE = 3.8637033f;
    /// @param modelFlags    ModelData::flags of the file the emitter is of
    /// @param emitterFlags  ModelEmitter::flags. One laid flat on the ground is as near to it everywhere, and would not be seen
    constexpr bool IsSoft(Rule rule, uint32_t modelFlags, uint32_t emitterFlags) {
        constexpr uint32_t ON_THE_GROUND = ModelEmitter::F_USE_BILLBOARD_AXIS | ModelEmitter::F_PROJECT;
        return rule == Rule::OneYard || ((modelFlags & ModelData::F_SOFT_PARTICLES) && (emitterFlags & ON_THE_GROUND) != ON_THE_GROUND);
    }

    /// One over the yards in which a particle fades, from half its width and half its height.
    inline float Rate(Rule rule, float halfWidth, float halfHeight) {
        if (rule == Rule::OneYard) {
            return 1.0f;
        }

        const float length = std::sqrt(halfWidth * halfHeight);
        // What is no number is taken as the shortest.
        return 1.0f / (length > SHORTEST ? std::min(length, LONGEST) : SHORTEST);
    }

    /// The form of the edge, 0 to 1. @param up  how much the eye looks up: the height of its direction, of length 1
    constexpr float Form(float up) {
        const float form = (-up - FORM_STARTS) * FORM_SLOPE;
        // What is no number changes nothing.
        return form > 0.0f ? std::min(form, 1.0f) : 0.0f;
    }

    /// One over the distance where a particle is gone.
    constexpr float OneOverFarthest(float farClip, float least = LEAST_FARTHEST) {
        return 1.0f / std::max(least, farClip);
    }

    /// What is the same for all particles of a view.
    struct OfView {
        float form = 0.0f;
        /// 0: they do not fade by their distance.
        float oneOverFarthest = 0.0f;
    };

    /// A window has no depth to be soft against, and what it shows is as near as it is.
    constexpr OfView FindView(const Settings& settings, float up, bool isWindow) {
        if (isWindow || settings.rule == Rule::OneYard) {
            return {};
        }

        return { Form(up), settings.rule == Rule::ByFileAndDistance ? OneOverFarthest(settings.farClip, settings.leastFarthest) : 0.0f };
    }
}
