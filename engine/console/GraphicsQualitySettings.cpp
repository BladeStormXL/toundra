#include <cstdlib>
#include <string>
#include "engine/base/Jobs.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/GraphicsQuality.h"
#include "engine/console/IConsole.h"
#include "engine/storm/storm.h"

// The table of GraphicsQuality.h in the console and in the file of the settings.

namespace GraphicsQuality {

namespace {

constexpr const char* QUALITY = "graphicsQuality";

/// Whether the file of the settings has never known graphicsQuality.
bool s_isFirstStart = false;
/// While the choices are set from here: they give nothing by themselves.
bool s_isSetting = false;

/// Whether the setting has what its line in the file says. Only a line gives a value to come back to (m_resetValue), and one the setting refused is
/// not its value.
bool IsKept(const CVar* setting) {
    return setting && setting->m_resetValue.m_str && !SStrCmpI(setting->m_resetValue.m_str, setting->m_stringValue.m_str, STORM_MAX_STR);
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
    const CVar& quality = Make(QUALITY, "How well the world is drawn (0-9): it moves all the graphics choices at once", HIGHEST_LEVEL);
    s_isFirstStart = !IsKept(&quality);

    for (const Choice& choice : Choices()) {
        const CVar& cvar = Make(choice.name, choice.help, choice.levels - 1);

        if (s_isFirstStart || !IsKept(&cvar)) {
            Set(choice.name, choice.ofQuality[quality.m_intValue]);
        }
    }

    s_isSetting = false;
}

void Fill() {
    JOBS_ASSERT_SERIAL();
    const CVar& quality = *CVar::Lookup(QUALITY);

    for (const Setting& setting : Settings()) {
        if (s_isFirstStart || !IsKept(CVar::Lookup(setting.name))) {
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
