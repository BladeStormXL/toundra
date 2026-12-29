#include "game/app/FirstFiles.h"
#include <algorithm>

namespace {

struct Rule {
    /// In lower case, with its last separator.
    std::string_view folder;
    /// Empty: every file of the folder and of those below it.
    std::string_view extension;
    FirstFiles::Part part;
};

/**
 * The first rule that fits a file counts; one that no rule fits is for later. The sizes are those of a storage with the whole game and
 * the newer bodies of the characters, as they are sent: 802 MB in all of 16.4 GB.
 */
constexpr Rule RULES[] = {
    { "shaders\\", "", FirstFiles::Part::Programs }, // 123 MB
    { "dbfilesclient\\", "", FirstFiles::Part::Start }, // 18 MB
    { "fonts\\", "", FirstFiles::Part::Start }, // 0.2 MB
    // The ways of the camera in the films of the game: the first one plays when a new character enters the world.
    { "cameras\\", "", FirstFiles::Part::Start }, // less than 0.1 MB
    // Which zone is where on a map, and the names of the pictures of the small map: read once, on the way into the world.
    { "interface\\worldmap\\", ".zmp", FirstFiles::Part::Start }, // 0.1 MB
    { "textures\\minimap\\", ".trs", FirstFiles::Part::Start }, // 0.3 MB
    // The maps of the zones: each is asked for when the player opens it.
    { "interface\\worldmap\\", "", FirstFiles::Part::Rest }, // 128 MB
    { "interface\\", "", FirstFiles::Part::Start }, // 222 MB
    // The bodies of the characters. Of their skins, hair and faces (943 MB) a character needs a few small files, and of their rarer
    // movements (119 MB) none: these come when they are read.
    { "character\\", ".m2", FirstFiles::Part::Start }, // 225 MB
    { "character\\", ".skel", FirstFiles::Part::Start }, // 166 MB
    { "character\\", ".skin", FirstFiles::Part::Start }, // 48 MB
    { "character\\", ".bone", FirstFiles::Part::Start }, // 0.3 MB
};

bool IsSame(char a, char lower) {
    return (a >= 'A' && a <= 'Z' ? static_cast<char>(a - 'A' + 'a') : a) == lower;
}

bool Fits(std::string_view name, const Rule& rule) {
    return name.size() >= rule.folder.size() + rule.extension.size() && std::equal(rule.folder.begin(), rule.folder.end(), name.begin(), [](char lower, char a) { return IsSame(a, lower); }) &&
           std::equal(rule.extension.begin(), rule.extension.end(), name.end() - static_cast<std::ptrdiff_t>(rule.extension.size()), [](char lower, char a) { return IsSame(a, lower); });
}

} // namespace

FirstFiles::Part FirstFiles::PartOf(std::string_view name) {
    const auto rule = std::ranges::find_if(RULES, [name](const Rule& one) { return Fits(name, one); });
    return rule == std::end(RULES) ? Part::Rest : rule->part;
}
