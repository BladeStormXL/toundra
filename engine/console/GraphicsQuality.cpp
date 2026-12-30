#include "engine/console/GraphicsQuality.h"

#include <algorithm>
#include <cctype>
#include <charconv>

// The table. See GraphicsQuality.h; what makes settings of it is in GraphicsQualitySettings.cpp.

namespace GraphicsQuality {

namespace {

enum ChoiceNumber : uint32_t {
    VIEW_DISTANCE,
    ENVIRONMENT_DETAIL,
    GROUND_CLUTTER,
    SHADOW_QUALITY,
    AMBIENT_OCCLUSION,
    LIQUID_DETAIL,
    DEPTH_EFFECTS,
    COMPUTE_EFFECTS,
    PARTICLE_DENSITY,
    PROJECTED_TEXTURES,
    TEXTURE_RESOLUTION,
    OUTLINE_MODE,
    SPELL_DENSITY,
};

// The levels each choice has, and what the highest of them gives, are known. What graphicsQuality gives below 9 is a guess: 6 is taken for the
// defaults of the newer client, which has 6 for graphicsQuality itself, 0 has all at 0, and the steps between are even.
constexpr Choice CHOICES[] = {
    { "graphicsViewDistance", "How far the world is seen, and how far the newer creatures, buildings and grounds keep their detail (0-9)", 10, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9 } },
    { "graphicsEnvironmentDetail", "How much detail what stands on the maps keeps, and how small it may be (0-9)", 10, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9 } },
    { "graphicsGroundClutter", "How far there is grass, and how much (0-9)", 10, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9 } },
    { "graphicsShadowQuality", "The shadows of the sun (0-5), 0 for none", 6, { 0, 1, 1, 2, 2, 3, 3, 4, 4, 5 } },
    { "graphicsSSAO", "How fine the occlusion of the corners is (0-4), 0 for none", 5, { 0, 1, 1, 2, 2, 3, 3, 3, 4, 4 } },
    { "graphicsLiquidDetail", "What the water mirrors, and its ripples (0-3)", 4, { 0, 0, 1, 1, 1, 2, 2, 2, 3, 3 } },
    { "graphicsDepthEffects", "What is seen bent through water and particles, mist that fades near the ground, and the rays of the sun (0-3)", 4, { 0, 1, 1, 2, 2, 3, 3, 3, 3, 3 } },
    { "graphicsComputeEffects", "How fine the lit fog is (0-4), 0 for none", 5, { 0, 1, 1, 2, 2, 3, 3, 3, 4, 4 } },
    { "graphicsParticleDensity", "How many particles there are, those of the weather too (0-5)", 6, { 0, 1, 1, 2, 3, 3, 4, 4, 5, 5 } },
    { "graphicsProjectedTextures", "The pictures that spells lay on the ground (0-1)", 2, { 0, 0, 0, 1, 1, 1, 1, 1, 1, 1 } },
    { "graphicsTextureResolution", "How large the textures are (0-2)", 3, { 0, 0, 1, 1, 1, 2, 2, 2, 2, 2 } },
    { "graphicsOutlineMode", "The lines around what the pointer is over, the target, and what can be looted or used (0-2), 0 for none", 3, { 0, 0, 1, 1, 1, 2, 2, 2, 2, 2 } },
    { "graphicsSpellDensity", "How much is seen of the spells of the other players of the group or raid (0-2): the essential, less, everything", 3, { 0, 1, 1, 1, 1, 1, 1, 1, 1, 2 } },
};

constexpr const Choice* Of(ChoiceNumber number) {
    return &CHOICES[number];
}

constexpr const Choice* BY_QUALITY = nullptr;

/// The grass of the highest level, which only the programs of the newer client draw so far and so thick.
constexpr float MOST_GRASS_DIST = 320.0f;
constexpr float MOST_GRASS_DENSITY = 256.0f;

constexpr Setting SETTINGS[] = {
    // Ours at the three lowest levels, where the newer client has 1500, 2000 and 3000: up to 1583 all the ground is there whole
    // (World::ValidateFarClip), which a weak card has no time for. Past it only the coarse ground of the newer maps goes on.
    { "farclip", Of(VIEW_DISTANCE), { 550.0f / 3.0f, 600, 1000, 5000, 6000, 6000, 7000, 8000, 8000, 10000 } },
    { "horizonStart", Of(VIEW_DISTANCE), { 400, 600, 800, 1000, 1400, 1700, 1900, 2400, 3000, 4000 } },
    { "horizonClip", Of(VIEW_DISTANCE), { 1500, 2000, 3000, 5000, 6000, 6000, 7000, 8000, 8000, 10000 } },
    { "entityLodDist", Of(VIEW_DISTANCE), { 5, 5, 5, 7, 8, 8, 10, 10, 10, 10 } },
    { "entityShadowFadeScale", Of(VIEW_DISTANCE), { 10, 10, 10, 15, 20, 20, 25, 30, 40, 50 } },
    { "wmoLodDist", Of(VIEW_DISTANCE), { 250, 250, 300, 300, 350, 350, 400, 400, 400, 400 } },
    { "terrainLodDist", Of(VIEW_DISTANCE), { 200, 225, 250, 350, 400, 500, 500, 600, 650, 650 } },
    { "TerrainLodDiv", Of(VIEW_DISTANCE), { 384, 384, 384, 512, 512, 512, 512, 768, 768, 768 } },

    { "doodadLodScale", Of(ENVIRONMENT_DETAIL), { 50, 50, 75, 75, 100, 100, 100, 125, 150, 150 } },
    { "lodObjectCullSize", Of(ENVIRONMENT_DETAIL), { 35, 30, 27, 22, 20, 19, 18, 17, 16, 14 } },
    { "lodObjectFadeScale", Of(ENVIRONMENT_DETAIL), { 50, 50, 80, 80, 90, 90, 100, 110, 125, 150 } },
    { "lodObjectMinSize", Of(ENVIRONMENT_DETAIL), { 0, 0, 0, 0, 0, 0, 0, 0, 30, 20 } },
    // Ours, for the models of the stock files: a hundredth of doodadLodScale, which has the same ends.
    { "environmentDetail", Of(ENVIRONMENT_DETAIL), { 0.5f, 0.5f, 0.75f, 0.75f, 1, 1, 1, 1.25f, 1.5f, 1.5f } },

    { "groundEffectDist", Of(GROUND_CLUTTER), { 40, 55, 70, 110, 160, 185, 200, 260, 300, MOST_GRASS_DIST } },
    { "groundEffectDensity", Of(GROUND_CLUTTER), { 16, 16, 16, 40, 64, 80, 80, 128, 128, MOST_GRASS_DENSITY } },

    // The newer client has other kinds of shadows past 1, up to 4.
    { "shadowMode", Of(SHADOW_QUALITY), { 0, 1, 1, 1, 1, 1 } },
    { "shadowTextureSize", Of(SHADOW_QUALITY), { 1024, 1024, 1024, 2048, 2048, 2048 } },
    { "shadowNumCascades", Of(SHADOW_QUALITY), { 1, 1, 3, 3, 3, 4 } },
    { "shadowBlendCascades", Of(SHADOW_QUALITY), { 0, 0, 1, 1, 1, 1 } },
    { "shadowSoft", Of(SHADOW_QUALITY), { 0, 0, 0, 0, 1, 1 } },
    // Ours: the kind of map that gives what the lines above ask for, and what a weak card does without.
    { "extShadowQuality", Of(SHADOW_QUALITY), { 0, 1, 3, 4, 4, 5 } },
    { "mapShadows", Of(SHADOW_QUALITY), { 0, 1, 1, 1, 1, 1 } },
    { "modernGroundLightScale", Of(SHADOW_QUALITY), { 0.5f, 0.5f, 1, 1, 1, 1 } },

    { "ssao", Of(AMBIENT_OCCLUSION), { 0, 1, 2, 3, 4 } },

    { "waterDetail", Of(LIQUID_DETAIL), { 0, 1, 2, 3 } },
    { "reflectionMode", Of(LIQUID_DETAIL), { 0, 2, 2, 3 } },
    // Ours: the scene drawn a second time, for the water of the highest reflectionMode alone.
    { "modernWaterMirror", Of(LIQUID_DETAIL), { 0, 1, 1, 1 } },
    { "rippleDetail", Of(LIQUID_DETAIL), { 0, 0, 1, 2 } },

    { "DepthBasedOpacity", Of(DEPTH_EFFECTS), { 0, 1, 1, 1 } },
    { "refraction", Of(DEPTH_EFFECTS), { 0, 0, 1, 2 } },
    { "sunShafts", Of(DEPTH_EFFECTS), { 0, 0, 1, 2 } },

    { "volumeFogLevel", Of(COMPUTE_EFFECTS), { 0, 1, 2, 3, 4 } },

    // In hundredths there, and 0 at the lowest: this client takes no less than a tenth.
    { "particleDensity", Of(PARTICLE_DENSITY), { 0.1f, 0.1f, 0.25f, 0.5f, 0.8f, 1 } },
    { "weatherDensity", Of(PARTICLE_DENSITY), { 0, 0, 1, 1, 3, 3 } },
    // Ours, for the ribbons of the newer models and the trails of weapons. The same at every level until it is known what they cost.
    { "ribbonEdgesPerLife", Of(PARTICLE_DENSITY), { 8, 8, 8, 8, 8, 8 } },
    { "ribbonKeysPerSecond", Of(PARTICLE_DENSITY), { 30, 30, 30, 30, 30, 30 } },
    { "weaponTrailEdgeTime", Of(PARTICLE_DENSITY), { 10, 10, 10, 10, 10, 10 } },

    { "projectedTextures", Of(PROJECTED_TEXTURES), { 0, 1 } },

    // worldBaseMip there, with a third size at the lowest level. The two others count in their own way: how small the pictures of the ground may
    // be, and how many sizes the textures of a character keep.
    { "baseMip", Of(TEXTURE_RESOLUTION), { 1, 1, 0 } },
    { "shadowLevel", Of(TEXTURE_RESOLUTION), { 1, 1, 0 } },
    { "componentTextureLevel", Of(TEXTURE_RESOLUTION), { 8, 8, 9 } },

    { "OutlineEngineMode", Of(OUTLINE_MODE), { 0, 1, 2 } },

    { "spellVisualDensityFilterSetting", Of(SPELL_DENSITY), { 1, 2, 4 } },

    // Ours: in no choice of the newer client. They are what a weak card needs at the lowest levels.
    { "localLights", BY_QUALITY, { 0, 1, 1, 1, 1, 1, 1, 1, 1, 1 } },
    { "specular", BY_QUALITY, { 0, 1, 1, 1, 1, 1, 1, 1, 1, 1 } },
    { "modernReflections", BY_QUALITY, { 0, 1, 1, 1, 1, 1, 1, 1, 1, 1 } },
    { "modernMaterialLayers", BY_QUALITY, { 0, 1, 1, 1, 1, 1, 1, 1, 1, 1 } },
    { "textureFilteringMode", BY_QUALITY, { 0, 5, 5, 5, 5, 5, 5, 5, 5, 5 } },
    { "ffxAntiAliasingMode", BY_QUALITY, { 0, 4, 4, 4, 4, 4, 4, 4, 4, 4 } },
    { "RenderFormat", BY_QUALITY, { 0, 1, 1, 1, 1, 1, 1, 1, 1, 1 } },
};

struct Further {
    const char* name;
    Range range;
};

/// Where who reads a setting takes more than its levels give.
constexpr Further FURTHER[] = {
    { "environmentDetail", { 0.5f, 2.0f } },
    // Half of the most the full ground is there for.
    { "groundEffectDist", { 0.0f, 791.5f } },
    { "shadowSoft", { 0.0f, 2.0f } },
    { "shadowTextureSize", { 256.0f, 4096.0f } },
    { "modernGroundLightScale", { 0.25f, 1.0f } },
};

bool IsSame(std::string_view one, std::string_view other) {
    return std::ranges::equal(one, other, [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
}

} // namespace

std::span<const Choice> Choices() {
    return CHOICES;
}

std::span<const Setting> Settings() {
    return SETTINGS;
}

const Choice* FindChoice(std::string_view name) {
    const auto found = std::ranges::find_if(CHOICES, [name](const Choice& choice) { return IsSame(choice.name, name); });
    return found != std::end(CHOICES) ? found : nullptr;
}

const Setting* FindSetting(std::string_view name) {
    const auto found = std::ranges::find_if(SETTINGS, [name](const Setting& setting) { return IsSame(setting.name, name); });
    return found != std::end(SETTINGS) ? found : nullptr;
}

float ValueAt(const Setting& setting, uint32_t level) {
    return setting.values[std::min(level, setting.choice ? setting.choice->levels - 1 : HIGHEST_LEVEL)];
}

float ValueOfQuality(const Setting& setting, uint32_t quality) {
    quality = std::min(quality, HIGHEST_LEVEL);
    return ValueAt(setting, setting.choice ? setting.choice->ofQuality[quality] : quality);
}

// Never with an exponent: who reads a whole number stops there.
std::string Text(float value) {
    char text[64];
    return { text, std::to_chars(text, std::end(text), value, std::chars_format::fixed).ptr };
}

std::optional<Range> RangeOf(std::string_view name) {
    if (IsSame(name, "graphicsQuality")) {
        return Range{ 0.0f, static_cast<float>(HIGHEST_LEVEL) };
    }

    if (const Choice* const choice = FindChoice(name)) {
        return Range{ 0.0f, static_cast<float>(choice->levels - 1) };
    }

    if (const auto further = std::ranges::find_if(FURTHER, [name](const Further& one) { return IsSame(one.name, name); }); further != std::end(FURTHER)) {
        return further->range;
    }

    if (const Setting* const setting = FindSetting(name)) {
        const auto [least, most] = std::ranges::minmax(std::span(setting->values).first(setting->choice ? setting->choice->levels : LEVELS));
        return Range{ least, most };
    }

    return std::nullopt;
}

} // namespace GraphicsQuality
