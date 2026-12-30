#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

struct LightSkyboxRow;

namespace DayNight {

/** A skybox of the light of a place, and how much of it is seen. */
struct SkyboxBlend {
    /// 0 for a place that is free. The free ones come after the others.
    uint32_t m_id;
    float m_weight;
    /// The row of the id. The 3.3.5 file and the newer one may both have a row of one id: the id alone does not say which.
    const LightSkyboxRow* m_row = nullptr;
};

/// The most skyboxes at one place.
inline constexpr size_t SKYBOX_BLENDS = 3;

/** Adds a part of a skybox to those that are there, which stay as they are. One there is no place for is left out. */
inline void AddSkybox(std::span<SkyboxBlend, SKYBOX_BLENDS> blends, const SkyboxBlend& skybox, float part) {
    if (!skybox.m_id || part <= 0.0f) {
        return;
    }

    for (SkyboxBlend& blend : blends) {
        if (blend.m_id == skybox.m_id && blend.m_row == skybox.m_row) {
            blend.m_weight = std::min(blend.m_weight + part, 1.0f);
            return;
        }

        if (!blend.m_id) {
            blend = { skybox.m_id, part, skybox.m_row };
            return;
        }
    }
}

/**
 * Puts a light over those that are there: each skybox loses the part the light takes, as the colours do, whether the light has a skybox or
 * not. Where there is one more than there are places all give up as much as the least of them has, so that nothing jumps where one takes the
 * place of another.
 *
 * @param skybox  that of the light, with the id 0 when it has none
 */
inline void CoverSkyboxes(std::span<SkyboxBlend, SKYBOX_BLENDS> blends, const SkyboxBlend& skybox, float part) {
    const auto freeEmpty = [&] {
        const auto end = std::remove_if(blends.begin(), blends.end(), [](const SkyboxBlend& blend) { return !blend.m_id || blend.m_weight <= 0.0f; });
        std::fill(end, blends.end(), SkyboxBlend{ 0, 0.0f, nullptr });
    };

    for (SkyboxBlend& blend : blends) {
        blend.m_weight *= 1.0f - part;
    }

    freeEmpty();
    const bool isThere = std::any_of(blends.begin(), blends.end(), [&](const SkyboxBlend& blend) { return blend.m_id == skybox.m_id && blend.m_row == skybox.m_row; });

    if (skybox.m_id && !isThere && blends.back().m_id) {
        float least = part;

        for (const SkyboxBlend& blend : blends) {
            least = std::min(least, blend.m_weight);
        }

        for (SkyboxBlend& blend : blends) {
            blend.m_weight -= least;
        }

        part -= least;
        freeEmpty();
    }

    AddSkybox(blends, skybox, part);
}

} // namespace DayNight
