#include "engine/models/DetailLevels.h"
#include <algorithm>
#include <cmath>
#include "engine/console/GraphicsQuality.h"

// See DetailLevels.h.

namespace DetailLevels {

namespace {

constexpr Setting SETTINGS[] = {
    { "doodadLodScale", "How far the furniture of the newer maps keeps its detail, in hundredths of entityLodDist", &Values::doodadLodScale, 50, 200 },
    { "entityLodDist", "The yards from one level of detail of a newer model to the next", &Values::entityLodDist, 5, 50 },
    { "entityLodOffset", "The yards within which a newer model is always whole", &Values::entityLodOffset, 0, 100, 10.0f },
    { "entityLodDensity", "The triangles for a square yard of a newer model whose levels of detail are as far apart as entityLodDist says: more keeps the detail of all of them farther. At once", &Values::entityLodDensity, 370, 1480, COMMON_DENSITY },
    { "entityShadowFadeScale", "How far the shadows of creatures go. Nothing reads it yet", &Values::entityShadowFadeScale, 10, 50 },
    { "lodObjectCullSize", "The size on the screen under which an object of a newer map is not drawn", &Values::lodObjectCullSize, 5, 35 },
    { "lodObjectCullDist", "The yards within which no object is left out for its size", &Values::lodObjectCullDist, 0, 300, 30.0f },
    { "lodObjectMinSize", "The size an object counts for at least when it is left out for its size", &Values::lodObjectMinSize, 0, 30 },
    { "lodObjectFadeScale", "How slowly an object goes away that is left out for its size", &Values::lodObjectFadeScale, 50, 300 },
    { "lodObjectSizeScale", "Scales the size of all objects when they are left out for their size", &Values::lodObjectSizeScale, 0.5f, 4, 1.0f },
    { "wmoLodDist", "The yards within which a newer building is whole", &Values::wmoLodDist, 250, 1583 },
    { "wmoLodDistScale", "Scales wmoLodDist", &Values::wmoLodDistScale, 0.5f, 4, 1.0f },
    { "wmoLodStep", "How long each coarser level of a newer building lasts, in times the distance within which it is whole. At once", &Values::wmoLodStep, 1, 4, 1.0f },
    { "terrainLodDist", "The yards within which the ground of a newer map is whole", &Values::terrainLodDist, 200, 1583 },
    { "TerrainLodDiv", "How far the coarse ground of a newer map keeps its detail", &Values::terrainLodDiv, 384, 1536 },
    { "horizonStart", "The yards the horizon begins at. Nothing reads it yet", &Values::horizonStart, 400, 4000 },
    { "horizonClip", "How far the horizon goes. Nothing reads it yet", &Values::horizonClip, 1500, 10000 },
};

/// How far a factor goes.
constexpr float LEAST_FACTOR = 0.5f;
constexpr float MOST_FACTOR = 5.0f;

/// The emitters of the bones with this flag, moved by what the file says of the level, stop.
constexpr uint32_t MUTED_BONE = 0x10000;

// Guesses. How the newer client counts these is not known: the names of the settings and the levels of the files say no more than that
// the detail goes away with the distance.

/// The place a finer level comes back at, to the one where it was left: else a model that stands there goes back and forth.
constexpr float COMES_BACK_AT = 0.9f;
/// How far a level of a group may reach past the box of the group, in yards. In the files of the game it is hardly more than 2, and over 200 for
/// a file that holds the whole building.
constexpr float LEVEL_REACH = 10.0f;
/// The second level of the coarse ground begins this many times TerrainLodDiv away, and each of the next twice as far as the one before: what a
/// level is off from the full ground doubles too, so it stays the same on the screen.
constexpr float GROUND_FIRST_STEP = 2.0f;
constexpr float GROUND_NEXT_STEP = 2.0f;
/// The part of lodObjectCullSize over which an object goes away, for a lodObjectFadeScale of 1.
constexpr float FADE_PART = 0.001f;

/// @param first  where level 1 begins; each of the next begins `step` farther
uint32_t LevelAt(float distance, float first, float step, uint32_t count) {
    if (!(distance >= first)) {
        return 0;
    }

    const float level = step > 0.0f ? 1.0f + (distance - first) / step : static_cast<float>(count);
    return level < static_cast<float>(count) ? static_cast<uint32_t>(level) : count - 1;
}

/// @param levelAt  the level at a distance, below count
template <class LevelAtDistance>
uint32_t KeptLevel(const View& view, float distance, uint32_t count, uint32_t shown, LevelAtDistance&& levelAt) {
    if (count <= 1) {
        return 0;
    }

    const auto find = [&](float from) {
        const uint32_t level = levelAt(from);
        return level + std::min(view.coarser, count - 1 - level);
    };

    const uint32_t level = find(distance);
    return level < shown ? std::min(shown, find(distance / COMES_BACK_AT)) : level;
}

uint32_t KeptLevel(const View& view, float distance, float first, float step, uint32_t count, uint32_t shown) {
    return KeptLevel(view, distance, count, shown, [&](float from) { return LevelAt(from, first, step, count); });
}

} // namespace

std::span<const Setting> Settings() {
    return SETTINGS;
}

const Values& Defaults() {
    static const Values s_defaults = [] {
        Values values = {};

        for (const Setting& setting : SETTINGS) {
            const GraphicsQuality::Setting* const levels = GraphicsQuality::FindSetting(setting.name);
            values.*setting.place = levels ? GraphicsQuality::ValueOfQuality(*levels, GraphicsQuality::HIGHEST_LEVEL) : setting.standard;
        }

        return values;
    }();

    return s_defaults;
}

float Factor(float density, float common) {
    if (!(density > 0.0f)) {
        return 1.0f;
    }

    return std::clamp(common / density, LEAST_FACTOR, MOST_FACTOR);
}

uint32_t ModelLevel(const Values& values, const View& view, Kind kind, float density, float distance, uint32_t count, uint32_t shown) {
    // A guess too: that a level lasts as long as the one before, and that the furniture counts from the distance of the creatures.
    const float step = values.entityLodDist * Factor(density, values.entityLodDensity) * (kind == Kind::Doodad ? values.doodadLodScale * 0.01f : 1.0f);
    return KeptLevel(view, distance, values.entityLodOffset + step, step, count, shown);
}

uint32_t GroupLevel(const Values& values, const View& view, float distance, uint32_t count, uint32_t shown) {
    const float first = values.wmoLodDist * values.wmoLodDistScale;
    return KeptLevel(view, distance, first, first * values.wmoLodStep, count, shown);
}

bool HoldsOtherGroups(const C3Vector& bottom, const C3Vector& top, std::span<const C3Vector> corners) {
    return std::ranges::any_of(corners, [&](const C3Vector& corner) {
        return corner.x < bottom.x - LEVEL_REACH || corner.y < bottom.y - LEVEL_REACH || corner.z < bottom.z - LEVEL_REACH
            || corner.x > top.x + LEVEL_REACH || corner.y > top.y + LEVEL_REACH || corner.z > top.z + LEVEL_REACH;
    });
}

uint32_t GroundLevel(const Values& values, const View& view, float distance, uint32_t shown) {
    return KeptLevel(view, distance, GROUND_LEVELS, shown, [&](float from) {
        if (!(from >= values.terrainLodDist)) {
            return 0u;
        }

        uint32_t level = 1;

        for (float next = values.terrainLodDiv * GROUND_FIRST_STEP; level + 1 < GROUND_LEVELS && from >= next; next *= GROUND_NEXT_STEP) {
            level++;
        }

        return level;
    });
}

uint32_t LevelFade::Change(uint32_t shown, uint32_t level, bool isSeen) {
    if (!isSeen) {
        this->share = 1.0f;
        return level;
    }

    if (level == shown) {
        return shown;
    }

    if (!this->IsFading()) {
        this->share = 0.0f;
    } else if (level == this->leaving) {
        this->share = 1.0f - this->share;
    } else {
        return shown;
    }

    this->leaving = shown;
    return level;
}

void LevelFade::Advance(float seconds, float length) {
    if (this->IsFading()) {
        const float share = length > 0.0f ? this->share + std::max(seconds, 0.0f) / std::min(length, LONGEST) : 1.0f;
        this->share = share < 1.0f ? share : 1.0f;
    }
}

bool LevelFade::Waits(bool isMissing, float seconds) {
    this->waited = isMissing ? this->waited + std::max(seconds, 0.0f) : 0.0f;
    return isMissing && this->waited < LONGEST_WAIT;
}

uint32_t MutedBoneFlag(std::span<const uint8_t> particleBoneLevels, uint32_t level) {
    if (!level) {
        return 0;
    }

    // A model may have more levels than its file has places for this: the last one holds for the others.
    const uint32_t place = particleBoneLevels.empty() ? level - 1 : particleBoneLevels[std::min<size_t>(level, particleBoneLevels.size() - 1)];
    return place < 16 ? MUTED_BONE << place : 0;
}

float ShareSeen(const Values& values, float size, float distance, float linesPerYard) {
    if (!(distance > values.lodObjectCullDist)) {
        return 1.0f;
    }

    const float seen = std::max(size, values.lodObjectMinSize) * values.lodObjectSizeScale * linesPerYard / distance;
    const float gone = values.lodObjectCullSize;

    if (seen < gone) {
        return 0.0f;
    }

    // Whole for what is no number.
    const float fade = gone * values.lodObjectFadeScale * FADE_PART;
    const float share = (seen - gone) / fade;
    return fade > 0.0f && share < 1.0f ? share : 1.0f;
}

} // namespace DetailLevels
