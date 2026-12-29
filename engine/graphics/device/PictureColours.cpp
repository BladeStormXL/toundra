#include "engine/graphics/device/PictureColours.h"
#include <algorithm>
#include <cstddef>

namespace {

/// How far the ends of the two settings go to each side. The newer client's own numbers are not known: with these the interface can still be read
/// at both ends, by who has to find the way back.
constexpr float MOST_CONTRAST_CHANGE = 0.5f;
constexpr float MOST_BRIGHTNESS_CHANGE = 0.25f;

/// By ColourBlindness. The tables of the newer client are not in its programs and not known: until they are, all colours count as seen, and
/// the picture stays as it is.
constexpr std::array<SeenColours, static_cast<size_t>(ColourBlindness::Last)> SEEN_COLOURS = { ColourHelp::ALL_SEEN, ColourHelp::ALL_SEEN, ColourHelp::ALL_SEEN, ColourHelp::ALL_SEEN };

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
