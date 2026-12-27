#include <cstdlib>
#include <optional>
#include <string>
#include <vector>
#include "engine/base/Jobs.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/GraphicsQuality.h"
#include "engine/console/IConsole.h"

// The table of GraphicsQuality.h in the console and in the file of the settings.

namespace GraphicsQuality {

namespace {

constexpr const char* QUALITY = "graphicsQuality";

/// Whether the file of the settings has never known graphicsQuality.
bool s_isFirstStart = false;
/// While the choices are set from here: they give nothing by themselves.
bool s_isSetting = false;

/// What the file says of each of Settings(), in their order.
std::vector<std::optional<std::string>> s_lines;

/// The value of a setting on which only the file has a word yet: a line alone gives it one to come back to (m_resetValue). Of two lines the last holds.
std::optional<std::string> LineOf(const char* name) {
    const CVar* const setting = CVar::Lookup(name);
    return setting && setting->m_resetValue.m_str && setting->m_stringValue.m_str ? std::optional<std::string>(setting->m_stringValue.m_str) : std::nullopt;
}

/// Whether the setting has taken what its line says, now that it is made: it may refuse it.
bool IsKept(const CVar* setting, const std::optional<std::string>& line) {
    return setting && line && *line == setting->m_stringValue.m_str;
}

void Set(const char* name, float value) {
    const std::string text = Text(value);

    if (CVar* const setting = CVar::Lookup(name)) {
        setting->Set(text.c_str(), true, false, false, true);
    } else {
        // As a line of the file would: who makes the setting later finds it.
        CVar::Register(name, "", CVAR_FLAGS::CVAR_NONE, text.c_str(), nullptr, CATEGORY_DEFAULT, true, nullptr, false);
    }
}

void SetChoice(const Choice& choice, uint32_t level) {
    Set(choice.name, static_cast<float>(level));

    for (const Setting& setting : Settings()) {
        if (setting.choice == &choice) {
            Set(setting.name, ValueAt(setting, level));
        }
    }
}

void SetQuality(uint32_t quality) {
    for (const Choice& choice : Choices()) {
        SetChoice(choice, choice.ofQuality[quality]);
    }

    for (const Setting& setting : Settings()) {
        if (!setting.choice) {
            Set(setting.name, ValueAt(setting, quality));
        }
    }
}

/// Once more the same level is a choice too: it takes back what was changed alone.
bool Choose(CVar* cvar, const char*, const char* text, void*) {
    const Choice* const choice = FindChoice(cvar->m_key.m_str);
    const uint32_t highest = choice ? choice->levels - 1 : HIGHEST_LEVEL;
    char* end = nullptr;
    const long level = text ? strtol(text, &end, 10) : -1;

    if (end == text || level < 0 || level > static_cast<long>(highest)) {
        ConsoleWriteA("The level is from 0 to %u.", DEFAULT_COLOR, highest);
        return false;
    }

    if (s_isSetting) {
        return true;
    }

    s_isSetting = true;

    if (choice) {
        SetChoice(*choice, static_cast<uint32_t>(level));
    } else {
        SetQuality(static_cast<uint32_t>(level));
    }

    s_isSetting = false;
    return true;
}

CVar& Make(const char* name, const char* help, uint32_t highest) {
    return *CVar::Register(name, help, CVAR_FLAGS::CVAR_ARCHIVE | CVAR_FLAGS::CVAR_ALWAYS_WRITTEN, Text(static_cast<float>(highest)).c_str(), Choose, CATEGORY_GRAPHICS, false, nullptr, false);
}

} // namespace

void Register() {
    JOBS_ASSERT_SERIAL();
    s_isSetting = true;
    s_lines.clear();

    for (const Setting& setting : Settings()) {
        s_lines.push_back(LineOf(setting.name));
    }

    const std::optional<std::string> qualityLine = LineOf(QUALITY);
    const CVar& quality = Make(QUALITY, "How well the world is drawn (0-9): it moves all the graphics choices at once", HIGHEST_LEVEL);
    // A level there is not has become the highest: what else the file says is still the player's.
    s_isFirstStart = !qualityLine;

    for (const Choice& choice : Choices()) {
        const std::optional<std::string> line = LineOf(choice.name);
        const CVar& cvar = Make(choice.name, choice.help, choice.levels - 1);

        if (s_isFirstStart || !IsKept(&cvar, line)) {
            Set(choice.name, choice.ofQuality[quality.m_intValue]);
        }
    }

    s_isSetting = false;
}

void Fill() {
    JOBS_ASSERT_SERIAL();
    const CVar& quality = *CVar::Lookup(QUALITY);

    for (size_t i = 0; i < s_lines.size(); i++) {
        const Setting& setting = Settings()[i];

        if (s_isFirstStart || !IsKept(CVar::Lookup(setting.name), s_lines[i])) {
            const CVar& level = setting.choice ? *CVar::Lookup(setting.choice->name) : quality;
            Set(setting.name, ValueAt(setting, static_cast<uint32_t>(level.m_intValue)));
        }

        CVar& cvar = *CVar::Lookup(setting.name);
        cvar.m_defaultValue.Copy(Text(ValueOfQuality(setting, HIGHEST_LEVEL)).c_str());
        cvar.m_flags |= CVAR_FLAGS::CVAR_ALWAYS_WRITTEN;
    }
}

void Restore() {
    JOBS_ASSERT_SERIAL();
    s_isSetting = true;
    Set(QUALITY, static_cast<float>(HIGHEST_LEVEL));
    SetQuality(HIGHEST_LEVEL);
    s_isSetting = false;
}

} // namespace GraphicsQuality
