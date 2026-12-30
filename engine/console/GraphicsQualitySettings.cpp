#include <algorithm>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "engine/base/Jobs.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/GraphicsQuality.h"
#include "engine/console/Types.h"

// The table of GraphicsQuality.h in the console and in the file of the settings.

namespace GraphicsQuality {

namespace {

constexpr const char* QUALITY = "graphicsQuality";

/// While the choices are set from here: they give nothing by themselves.
bool s_isSetting = false;

/// What stands before the name of a setting in the set for raids.
constexpr std::string_view FOR_RAIDS = "RAID";

/// Read once, as the game starts: a value for raids alone would never act.
constexpr std::string_view ONLY_AT_START[] = { "shadowLevel", "componentTextureLevel" };

/// The line that says which table wrote the file. A file without it is older than the values of GROWN.
constexpr const char* TABLE_VERSION = "graphicsTableVersion";
constexpr const char* TABLE_VERSION_NOW = "1";

/// A setting that goes farther than it did. Its former end in an older file is what a level gave that gives more now, and no choice of the player:
/// it takes the value of that level, once.
struct Grown {
    std::string_view name;
    float formerEnd;
};

constexpr Grown GROWN[] = { { "farclip", 1583.0f } };

bool s_isOlderFile = false;

/// One of the two sets of settings.
struct SettingSet {
    bool isForRaids;
    /// The level of its quality when nothing is chosen, by the card.
    uint32_t level;
    /// Whether the file of the settings has never known its quality.
    bool isFirstStart = false;
    /// What the file says of each of Settings(), in their order.
    std::vector<std::optional<std::string>> lines = {};

    bool Has(const Setting& setting) const { return !this->isForRaids || std::ranges::find(ONLY_AT_START, setting.name) == std::end(ONLY_AT_START); }

    /// What the set calls graphicsQuality, a choice or a setting.
    std::string NameOf(const char* name) const {
        if (!this->isForRaids) {
            return name;
        }

        return FindChoice(name) ? "raidG" + std::string(name + 1) : std::string(FOR_RAIDS) + name;
    }
};

SettingSet s_usual = { false, HIGHEST_LEVEL };
SettingSet s_raids = { true, RAID_LEVEL };

bool s_isOnMapForRaids = false;
/// Whether the values of s_raids act.
bool s_usesRaids = false;

/// The value of a setting on which only the file has a word yet: a line alone gives it one to come back to (m_resetValue). Of two lines the last holds.
std::optional<std::string> LineOf(const std::string& name) {
    const CVar* const setting = CVar::Lookup(name.c_str());
    return setting && setting->m_resetValue.m_str && setting->m_stringValue.m_str ? std::optional<std::string>(setting->m_stringValue.m_str) : std::nullopt;
}

/// Whether the setting has taken what its line says, now that it is made: it may refuse it, or be worth the nearest of its limits.
bool IsKept(const CVar* setting, const std::optional<std::string>& line) {
    return setting && line && (setting->m_limits ? setting->m_limits->Corrected(line->c_str()) : line) == setting->m_stringValue.m_str;
}

/// Whether a line of an older file is the former end of a setting whose level gives more now.
bool IsFormerEnd(const Setting& setting, const std::optional<std::string>& line, float ofLevel) {
    const auto grown = std::ranges::find(GROWN, setting.name, &Grown::name);
    return s_isOlderFile && line && grown != std::end(GROWN) && strtof(line->c_str(), nullptr) == grown->formerEnd && ofLevel > grown->formerEnd;
}

void Set(const std::string& name, float value) {
    const std::string text = Text(value);

    if (CVar* const setting = CVar::Lookup(name.c_str())) {
        setting->Set(text.c_str(), true, false, false, true);
    } else {
        // As a line of the file would: who makes the setting later finds it.
        CVar::Register(name.c_str(), "", CVAR_FLAGS::CVAR_NONE, text.c_str(), nullptr, CATEGORY_DEFAULT, true, nullptr, false);
    }
}

void SetChoice(const SettingSet& set, const Choice& choice, uint32_t level) {
    Set(set.NameOf(choice.name), static_cast<float>(level));

    for (const Setting& setting : Settings()) {
        if (setting.choice == &choice && set.Has(setting)) {
            Set(set.NameOf(setting.name), ValueAt(setting, level));
        }
    }
}

void SetQuality(const SettingSet& set, uint32_t quality) {
    for (const Choice& choice : Choices()) {
        SetChoice(set, choice, choice.ofQuality[quality]);
    }

    for (const Setting& setting : Settings()) {
        if (!setting.choice && set.Has(setting)) {
            Set(set.NameOf(setting.name), ValueAt(setting, quality));
        }
    }
}

/// Once more the same level is a choice too: it takes back what was changed alone.
bool Choose(CVar* cvar, const char*, const char* text, void* arg) {
    if (s_isSetting) {
        return true;
    }

    // Within the limits: they are looked at first.
    const uint32_t level = strtoul(text, nullptr, 10);
    s_isSetting = true;

    const SettingSet& set = *static_cast<const SettingSet*>(arg);
    const auto choice = std::ranges::find_if(Choices(), [&](const Choice& one) { return cvar == CVar::Lookup(set.NameOf(one.name).c_str()); });

    if (choice != Choices().end()) {
        SetChoice(set, *choice, level);
    } else {
        SetQuality(set, level);
    }

    s_isSetting = false;
    return true;
}

CVar& Make(SettingSet& set, const char* name, const char* help, uint32_t level, uint32_t highest) {
    return *CVar::Register(set.NameOf(name).c_str(), help, CVAR_FLAGS::CVAR_ARCHIVE | CVAR_FLAGS::CVAR_ALWAYS_WRITTEN, Text(static_cast<float>(level)).c_str(), Choose, CATEGORY_GRAPHICS, false, &set, false, CVarLimits::Whole(0, static_cast<int32_t>(highest)));
}

/// Makes the quality and the choices of a set. @param level  of its quality, where the file has none
void MakeChoices(SettingSet& set, uint32_t level) {
    set.lines.clear();

    for (const Setting& setting : Settings()) {
        set.lines.push_back(set.Has(setting) ? LineOf(set.NameOf(setting.name)) : std::nullopt);
    }

    // A line that is no level becomes that of the set: what else the file says is still the player's.
    set.isFirstStart = !LineOf(set.NameOf(QUALITY));
    const CVar& quality = Make(set, QUALITY, set.isForRaids ? "graphicsQuality for raids and battlegrounds, with RAIDsettingsEnabled (0-9)" : "How well the world is drawn (0-9): it moves all the graphics choices at once", set.level, HIGHEST_LEVEL);

    if (set.isFirstStart) {
        Set(set.NameOf(QUALITY), static_cast<float>(level));
    }

    for (const Choice& choice : Choices()) {
        const std::string name = set.NameOf(choice.name);
        const std::optional<std::string> line = LineOf(name);
        const CVar& cvar = Make(set, choice.name, set.isForRaids ? "The choice of the same name for raids and battlegrounds, with RAIDsettingsEnabled" : choice.help, choice.ofQuality[set.level], choice.levels - 1);

        if (set.isFirstStart || !IsKept(&cvar, line)) {
            Set(name, choice.ofQuality[quality.m_intValue]);
        }
    }
}

/// Gives the settings of a set what the file lacks.
void FillSettings(const SettingSet& set) {
    const CVar& quality = *CVar::Lookup(set.NameOf(QUALITY).c_str());

    for (size_t i = 0; i < set.lines.size(); i++) {
        const Setting& setting = Settings()[i];
        const std::string name = set.NameOf(setting.name);

        const CVar& level = setting.choice ? *CVar::Lookup(set.NameOf(setting.choice->name).c_str()) : quality;
        const float ofLevel = ValueAt(setting, static_cast<uint32_t>(level.m_intValue));

        if (set.Has(setting) && (set.isFirstStart || !IsKept(CVar::Lookup(name.c_str()), set.lines[i]) || IsFormerEnd(setting, set.lines[i], ofLevel))) {
            Set(name, ofLevel);
        }
    }
}

/// Has the settings take the values of the set for raids, or their own again.
void ChooseSet(bool isWanted) {
    const bool uses = isWanted && s_isOnMapForRaids;

    if (uses == s_usesRaids) {
        return;
    }

    s_usesRaids = uses;

    for (const Setting& setting : Settings()) {
        CVar* const usual = CVar::Lookup(setting.name);
        const CVar* const raids = s_raids.Has(setting) ? CVar::Lookup(s_raids.NameOf(setting.name).c_str()) : nullptr;

        if (usual && raids) {
            usual->Use(uses ? raids->m_stringValue.m_str : nullptr);
        }
    }
}

bool SwitchRaids(CVar*, const char*, const char* text, void*) {
    ChooseSet(strtoul(text, nullptr, 10) != 0);
    return true;
}

/// A setting of the set for raids has another value.
bool ChangeForRaids(CVar* cvar, const char*, const char* text, void*) {
    const Setting* const setting = FindSetting(std::string_view(cvar->m_key.m_str).substr(FOR_RAIDS.size()));

    if (CVar* const usual = s_usesRaids && setting ? CVar::Lookup(setting->name) : nullptr) {
        usual->Use(text);
    }

    return true;
}

/// Those of the set for raids: nobody else makes them. They go as far as the settings they stand for.
void MakeSettingsForRaids() {
    for (const Setting& setting : Settings()) {
        if (s_raids.Has(setting)) {
            CVar::Register(s_raids.NameOf(setting.name).c_str(), "The setting of the same name for raids and battlegrounds, with RAIDsettingsEnabled", CVAR_FLAGS::CVAR_ARCHIVE | CVAR_FLAGS::CVAR_ALWAYS_WRITTEN, Text(ValueOfQuality(setting, s_raids.level)).c_str(),
                ChangeForRaids, CATEGORY_GRAPHICS, false, nullptr, false, CVar::Lookup(setting.name)->GetLimits());
        }
    }
}

} // namespace

void Register(uint32_t cardLevel, bool isFirstStart) {
    const bool isUntouched = std::ranges::none_of(Settings(), [](const Setting& setting) { return LineOf(setting.name).has_value(); })
        && std::ranges::none_of(Choices(), [](const Choice& choice) { return LineOf(choice.name).has_value(); });
    JOBS_ASSERT_SERIAL();
    s_isSetting = true;
    s_isOnMapForRaids = false;
    s_usesRaids = false;
    s_isOlderFile = !LineOf(TABLE_VERSION);
    s_usual.level = std::min(cardLevel, HIGHEST_LEVEL);
    s_raids.level = std::min(RAID_LEVEL, s_usual.level);
    MakeChoices(s_usual, isFirstStart && isUntouched ? s_usual.level : HIGHEST_LEVEL);
    MakeChoices(s_raids, std::min(RAID_LEVEL, static_cast<uint32_t>(CVar::Lookup(QUALITY)->m_intValue)));
    s_isSetting = false;
}

void Fill() {
    JOBS_ASSERT_SERIAL();
    FillSettings(s_usual);

    for (const Setting& setting : Settings()) {
        CVar& cvar = *CVar::Lookup(setting.name);
        cvar.m_defaultValue.Copy(Text(ValueOfQuality(setting, s_usual.level)).c_str());
        cvar.m_flags |= CVAR_FLAGS::CVAR_ALWAYS_WRITTEN;
    }

    MakeSettingsForRaids();
    FillSettings(s_raids);
    CVar::Register(TABLE_VERSION, "Which table of the graphics settings wrote this file. Nothing to change", CVAR_FLAGS::CVAR_ARCHIVE | CVAR_FLAGS::CVAR_ALWAYS_WRITTEN, TABLE_VERSION_NOW, nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(0, 1000));
    CVar::Register("RAIDsettingsEnabled", "Raids and battlegrounds have graphics settings of their own, those with RAID or raidGraphics in their names (0-1). At once", CVAR_FLAGS::CVAR_ARCHIVE, "0", SwitchRaids, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Switch());
}

void EnterMap(bool isForRaids) {
    JOBS_ASSERT_SERIAL();
    s_isOnMapForRaids = isForRaids;
    const CVar* const isWanted = CVar::Lookup("RAIDsettingsEnabled");
    ChooseSet(isWanted && isWanted->m_intValue != 0);
}

void Restore() {
    JOBS_ASSERT_SERIAL();
    s_isSetting = true;

    for (const SettingSet* const set : { &s_usual, &s_raids }) {
        Set(set->NameOf(QUALITY), static_cast<float>(set->level));
        SetQuality(*set, set->level);
    }

    s_isSetting = false;
}

} // namespace GraphicsQuality
