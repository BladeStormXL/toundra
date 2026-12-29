#include "engine/graphics/device/PictureColours.h"
#include <algorithm>
#include <cstddef>

namespace {

/// How far the ends of the two settings go to each side. The newer client's own numbers are not known: with these the interface can still be read
/// at both ends, by who has to find the way back.
constexpr float MOST_CONTRAST_CHANGE = 0.5f;
constexpr float MOST_BRIGHTNESS_CHANGE = 0.25f;

/// By ColourBlindness: what each kind sees of a colour, with none of the light they lack. From "A Physiologically-based Model for Simulation of Color
/// Vision Deficiency", Machado, Oliveira and Fernandes, 2009, at full severity. Published numbers: they are not measured on the newer client, whose
/// own are not in its programs. They are meant for linear light and are used on the picture as it is stored, so the help is approximate.
constexpr std::array<SeenColours, static_cast<size_t>(ColourBlindness::Last)> SEEN_COLOURS = { {
    ColourHelp::ALL_SEEN,
    { 0.152286f, 1.052583f, -0.204868f, 0.114503f, 0.786281f, 0.099216f, -0.003882f, -0.048116f, 1.051998f },
    { 0.367322f, 0.860646f, -0.227968f, 0.280085f, 0.672501f, 0.047413f, -0.011820f, 0.042940f, 0.968881f },
    { 1.255528f, -0.076749f, -0.178779f, -0.078411f, 0.930809f, 0.147602f, 0.004733f, 0.691367f, 0.303900f },
} };

/// From -1 to 1, 0 for what changes nothing.
float SideOf(float level) {
    return (std::clamp(level, 0.0f, PictureColours::MOST_LEVEL) - PictureColours::NEUTRAL_LEVEL) / PictureColours::NEUTRAL_LEVEL;
}

} // namespace

ColourCorrection CorrectionOf(const PictureColours& colours) {
    return { 1.0f + SideOf(colours.contrast) * MOST_CONTRAST_CHANGE, SideOf(colours.brightness) * MOST_BRIGHTNESS_CHANGE, colours.gamma };
}

ColourHelp HelpOf(const PictureColours& colours) {
    if (colours.blindness <= static_cast<int32_t>(ColourBlindness::None) || colours.blindness >= static_cast<int32_t>(ColourBlindness::Last)) {
        return {};
    }

    return { SEEN_COLOURS[static_cast<size_t>(colours.blindness)], std::clamp(colours.blindnessStrength, 0.0f, 1.0f) };
}
