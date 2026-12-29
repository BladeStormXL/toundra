#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

/**
 * How well the world is drawn, in one table: the choices of the player (graphicsShadowQuality, graphicsViewDistance...), each a number of levels
 * where 0 is the lowest and the last one is all there is, and what each level gives to the settings. The names and the values are those of the
 * newer client, but for the lines marked as ours. graphicsQuality, 0 to 9, moves all choices at once.
 *
 * A choice gives its values once, when it is made. What the player then changes alone stays so until the choice is made again. All of it is
 * written in the file of the settings, so that a setting without a line there is one it never knew: it takes the value of its level. In a file
 * without graphicsQuality everything is put at the highest level.
 *
 * There is a second set of all of it for raids and battlegrounds, where many are drawn at once: RAIDgraphicsQuality, raidGraphicsShadowQuality...
 * and RAIDfarclip..., as in the newer client. With RAIDsettingsEnabled its values act there in place of those of the settings themselves. Each name
 * is of one set, wherever the player is: what is changed in the other set waits. The settings that act from the next start on have none for raids.
 *
 * The settings belong to who reads them; this only sets them by name. The table can be asked from any thread, the rest is for the main thread.
 */
namespace GraphicsQuality {

/// The levels of graphicsQuality. A choice has as many or fewer.
constexpr uint32_t LEVELS = 10;
constexpr uint32_t HIGHEST_LEVEL = LEVELS - 1;
/// That of RAIDgraphicsQuality until the player chooses, or that of graphicsQuality where it is lower.
constexpr uint32_t RAID_LEVEL = 6;

struct Choice {
    const char* name;
    const char* help;
    uint32_t levels;
    /// The level graphicsQuality gives it, by its own.
    uint8_t ofQuality[LEVELS];
};

struct Setting {
    const char* name;
    /// The one of Choices() that sets it, or none: graphicsQuality does itself.
    const Choice* choice;
    /// By the level of what sets it. Past the last level of its choice they mean nothing.
    float values[LEVELS];
};

/// All but graphicsQuality.
std::span<const Choice> Choices();
std::span<const Setting> Settings();

/// @return null for one that is not in the table
const Choice* FindChoice(std::string_view name);
const Setting* FindSetting(std::string_view name);

/// What a setting is worth at a level of what sets it; the last one for a level past it.
float ValueAt(const Setting& setting, uint32_t level);
/// What it is worth at a level of graphicsQuality.
float ValueOfQuality(const Setting& setting, uint32_t quality);
/// A value as the settings are written: read again it is the same.
std::string Text(float value);

struct Range {
    float least;
    float most;
};

/// How far a setting of the table, a choice or graphicsQuality goes: for whoever shows a slider. Nothing for another name.
std::optional<Range> RangeOf(std::string_view name);

/**
 * Makes graphicsQuality and the choices, before the settings that are read by the name of a choice.
 *
 * @param cardLevel  the level of graphicsQuality for the card there is: that of the defaults, and of a first start
 * @param isFirstStart  the game has never run here. Where the file has a line for anything of the table all the same, or without a first start, a file that
 * lacks graphicsQuality gets the highest
 */
void Register(uint32_t cardLevel = HIGHEST_LEVEL, bool isFirstStart = false);
/// Gives the settings what the file lacks, once all of them are there. One that is made later finds its value waiting.
void Fill();
/// The level of the card again, whatever was changed, and that of raids.
void Restore();

/// Says whether the player is on a map of raids or battlegrounds from now on, before that map is loaded: the set of settings changes with it.
void EnterMap(bool isForRaids);

} // namespace GraphicsQuality
