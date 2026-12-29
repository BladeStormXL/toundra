#pragma once

#include <array>
#include <cstdint>

/**
 * What the player asks of the colours of the finished picture, the interface included. At the defaults it stays as it is.
 */
struct PictureColours {
    /// Of `brightness` and `contrast`: from 0 to MOST_LEVEL, NEUTRAL_LEVEL changes nothing.
    static constexpr float MOST_LEVEL = 100.0f;
    static constexpr float NEUTRAL_LEVEL = 50.0f;

    float brightness = NEUTRAL_LEVEL;
    float contrast = NEUTRAL_LEVEL;
    /// The power of each colour, from 0 to 1: over 1 is darker.
    float gamma = 1.0f;
    /// ColourBlindness.
    int32_t blindness = 0;
    /// 0 to 1.
    float blindnessStrength = 0.5f;
};

/// What a player does not see: red, green or blue.
enum class ColourBlindness : int32_t {
    None,
    Protanopia,
    Deuteranopia,
    Tritanopia,
    Last,
};

/// Each colour becomes ((colour - 0.5) * contrast + 0.5 + brightness) ^ power, held from 0 to 1 before the power and after.
struct ColourCorrection {
    float contrast = 1.0f;
    float brightness = 0.0f;
    float power = 1.0f;

    bool operator==(const ColourCorrection& other) const { return this->contrast == other.contrast && this->brightness == other.brightness && this->power == other.power; }
    bool operator!=(const ColourCorrection& other) const { return !(*this == other); }
    bool ChangesPicture() const { return *this != ColourCorrection(); }
};

/// Row by row: the red, the green and the blue somebody sees, each from the three that are shown.
using SeenColours = std::array<float, 9>;

/// What somebody does not see of a colour is added to those they do see.
struct ColourHelp {
    static constexpr SeenColours ALL_SEEN = { 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f };

    SeenColours seen = ALL_SEEN;
    /// From 0, all is seen, to 1.
    float strength = 0.0f;

    bool operator==(const ColourHelp& other) const { return this->seen == other.seen && this->strength == other.strength; }
    bool operator!=(const ColourHelp& other) const { return !(*this == other); }
    bool ChangesPicture() const { return this->strength > 0.0f && this->seen != ALL_SEEN; }
};

ColourCorrection CorrectionOf(const PictureColours& colours);
ColourHelp HelpOf(const PictureColours& colours);
