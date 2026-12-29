// See CMakeLists.txt. The settings here are made as the client makes them, without what reads them: their names, their defaults of before the table,
// and what they refuse.
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <source_location>
#include <string>
#include <string_view>
#include <vector>
#include "engine/console/ConsoleCommand.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/GraphicsQuality.h"
#include "engine/console/IConsole.h"
#include "engine/console/OldClientFile.h"
#include "engine/console/Types.h"
#include "engine/console/UnreadSettings.h"
#include "engine/core/files/SFile2-Core.h"
#include "game/app/ClientStorage.h"
#include "game/app/ServerFile.h"
#include "game/entities/units/Units.h"
#include "game/sound/SoundInterface2.h"
#include "game/ui/framework/GameUI.h"
#include "game/world/WorldParam.h"
#include "game/world/shadows/ShadowQuery.h"
#include "tools/ext-tables-test/SilentDevice.h"

namespace {

using namespace GraphicsQuality;

/// The name of a setting and the text it has in a file.
using Lines = std::map<std::string, std::string>;

uint32_t s_checks = 0;
uint32_t s_failed = 0;

void Expect(bool holds, std::string_view what, const std::string& name = {}, std::source_location place = std::source_location::current()) {
    s_checks++;

    if (!holds) {
        s_failed++;
        printf("line %u: %.*s %s\n", static_cast<unsigned>(place.line()), static_cast<int>(what.size()), what.data(), name.c_str());
    }
}

struct Accepted {
    const char* name;
    float least;
    float most;
    /// What the old client has for it when the file has no line, or null for a setting it does not know.
    const char* ofOldClient = nullptr;
    /// Made by the client before the table fills the settings, or after.
    bool isLate = false;
};

/// The settings of the table, with what those who read them take.
constexpr Accepted ACCEPTED[] = {
    { "farclip", 550.0f / 3.0f, 1583, "350" },
    { "horizonStart", 400, 4000 },
    { "horizonClip", 1500, 10000 },
    { "entityLodDist", 5, 50 },
    { "entityShadowFadeScale", 10, 50 },
    { "wmoLodDist", 250, 1583 },
    { "terrainLodDist", 200, 1583 },
    { "TerrainLodDiv", 384, 1536 },
    { "doodadLodScale", 50, 200 },
    { "lodObjectCullSize", 5, 35 },
    { "lodObjectFadeScale", 50, 300 },
    { "lodObjectMinSize", 0, 30 },
    { "environmentDetail", 0.5f, 2, "1.0" },
    { "groundEffectDist", 0, 320, "70.0" },
    { "groundEffectDensity", 16, 256, "16" },
    { "shadowMode", 0, 1 },
    { "shadowTextureSize", 256, 4096, nullptr, true },
    { "shadowNumCascades", 1, 4, nullptr, true },
    { "shadowBlendCascades", 0, 1 },
    { "shadowSoft", 0, 2, nullptr, true },
    { "extShadowQuality", 0, 5, "0" },
    { "mapShadows", 0, 1, "1" },
    { "modernGroundLightScale", 0.25f, 1 },
    { "ssao", 0, 4 },
    { "waterDetail", 0, 3 },
    { "reflectionMode", 0, 3 },
    { "modernWaterMirror", 0, 1 },
    { "rippleDetail", 0, 2 },
    { "DepthBasedOpacity", 0, 1 },
    { "refraction", 0, 2 },
    { "sunShafts", 0, 2 },
    { "volumeFogLevel", 0, 4 },
    { "particleDensity", 0.1f, 1, "1.0" },
    { "weatherDensity", 0, 3, "2", true },
    { "ribbonEdgesPerLife", 2, 32 },
    { "ribbonKeysPerSecond", 10, 60 },
    { "weaponTrailEdgeTime", 5, 50 },
    { "projectedTextures", 0, 1, "0" },
    { "baseMip", 0, 1, "0" },
    { "shadowLevel", 0, 1, "1" },
    { "componentTextureLevel", 1, 9, "8" },
    { "localLights", 0, 1 },
    { "specular", 0, 1, "0" },
    { "modernReflections", 0, 1 },
    { "modernMaterialLayers", 0, 1 },
    { "textureFilteringMode", 0, 5, "1" },
    { "ffxAntiAliasingMode", 0, 4 },
    { "RenderFormat", 0, 1 },
};

const Accepted* FindAccepted(std::string_view name) {
    const auto found = std::ranges::find(ACCEPTED, name, &Accepted::name);
    return found != std::end(ACCEPTED) ? found : nullptr;
}

/// The lowest settings a weak card was measured with, on maps and buildings of both kinds.
constexpr std::pair<const char*, float> LEAST[] = {
    { "farclip", 184 }, { "environmentDetail", 0.5f }, { "groundEffectDensity", 16 }, { "groundEffectDist", 70 }, { "ssao", 0 }, { "shadowMode", 0 }, { "localLights", 0 }, { "extShadowQuality", 0 },
    { "mapShadows", 0 }, { "modernReflections", 0 }, { "modernMaterialLayers", 0 }, { "specular", 0 }, { "textureFilteringMode", 0 }, { "particleDensity", 0.1f }, { "ffxAntiAliasingMode", 0 }, { "RenderFormat", 0 },
};

// ---- The file

const std::filesystem::path CONFIG = "WTF/Config.wtf";

Lines ReadLines() {
    Lines lines;
    std::ifstream file(CONFIG);

    for (std::string line; std::getline(file, line);) {
        const size_t name = line.find("SET ");
        const size_t open = line.find('"');
        const size_t close = line.rfind('"');

        if (name == 0 && open != std::string::npos && close > open) {
            lines[line.substr(4, open - 5)] = line.substr(open + 1, close - open - 1);
        }
    }

    return lines;
}

void WriteLines(const Lines& lines) {
    std::filesystem::create_directories(CONFIG.parent_path());
    std::ofstream file(CONFIG);

    for (const auto& [name, value] : lines) {
        file << "SET " << name << " \"" << value << "\"\n";
    }
}

/// What the old client leaves of the file after a start and an end: a value it refuses becomes its default, a line with its default is left out, one it
/// does not know stays.
void RunOldClient() {
    Lines lines = ReadLines();

    for (const Accepted& setting : ACCEPTED) {
        const auto line = setting.ofOldClient ? lines.find(setting.name) : lines.end();

        if (line == lines.end()) {
            continue;
        }

        const float value = strtof(line->second.c_str(), nullptr);
        const float most = std::string_view(setting.name) == "groundEffectDist" ? 140.0f : setting.most;

        if (value < setting.least || value > most || line->second == setting.ofOldClient) {
            lines.erase(line);
        }
    }

    WriteLines(lines);
}

// ---- The client

bool Accept(CVar* cvar, const char*, const char* text, void*) {
    const Accepted& setting = *FindAccepted(cvar->m_key.m_str);
    const float value = strtof(text, nullptr);
    return value >= setting.least && value <= setting.most;
}

void Make(const Accepted& setting) {
    CVar::Register(setting.name, "", CVAR_FLAGS::CVAR_ARCHIVE, setting.ofOldClient ? setting.ofOldClient : Text(setting.most).c_str(), Accept, CATEGORY_GRAPHICS, false, nullptr, false);
}

void Start() {
    CVar::Initialize("Config.wtf");
    OldClientFile::Read();
    Register();

    for (const Accepted& setting : ACCEPTED) {
        if (!setting.isLate) {
            Make(setting);
        }
    }

    Fill();

    for (const Accepted& setting : ACCEPTED) {
        if (setting.isLate) {
            Make(setting);
        }
    }
}

void End() {
    CVar::Destroy();
}

std::string Value(const char* name) {
    const CVar* const cvar = CVar::LookupRegistered(name);
    return cvar && cvar->m_stringValue.m_str ? cvar->m_stringValue.m_str : "";
}

void Type(const char* name, const char* value) {
    CVar::Lookup(name)->Set(value, true, false, false, true);
}

/// Whether all is as graphicsQuality gives it, but for one setting.
void ExpectQuality(uint32_t quality, std::string_view what, std::string_view except = {}, std::source_location place = std::source_location::current()) {
    Expect(Value("graphicsQuality") == std::to_string(quality), what, "graphicsQuality", place);

    for (const Choice& choice : Choices()) {
        Expect(Value(choice.name) == std::to_string(choice.ofQuality[quality]), what, choice.name, place);
    }

    for (const Setting& setting : Settings()) {
        Expect(setting.name == except || Value(setting.name) == Text(ValueOfQuality(setting, quality)), what, setting.name, place);
    }
}

// ---- The checks

void CheckTable() {
    Expect(Settings().size() == std::size(ACCEPTED), "every setting of the table is known here");

    for (const Choice& choice : Choices()) {
        Expect(choice.levels >= 2 && choice.levels <= LEVELS && choice.ofQuality[0] == 0 && choice.ofQuality[HIGHEST_LEVEL] == choice.levels - 1, "graphicsQuality goes from the lowest level to the highest of", choice.name);
        Expect(std::ranges::is_sorted(choice.ofQuality), "graphicsQuality never lowers as it rises", choice.name);
        Expect(std::ranges::count(Choices(), std::string_view(choice.name), &Choice::name) == 1 && FindChoice(choice.name) == &choice && !FindSetting(choice.name), "one line for", choice.name);
    }

    for (const Setting& setting : Settings()) {
        const Accepted* const accepted = FindAccepted(setting.name);
        Expect(accepted && FindSetting(setting.name) == &setting, "one line for", setting.name);

        for (uint32_t level = 0; accepted && level < LEVELS; level++) {
            const float value = ValueAt(setting, level);
            Expect(value >= accepted->least && value <= accepted->most, "a value that is taken for", setting.name);
            Expect(strtof(Text(value).c_str(), nullptr) == value, "a value that is written whole for", setting.name);
        }
    }

    for (const auto& [name, value] : LEAST) {
        Expect(ValueOfQuality(*FindSetting(name), 0) <= value, "the lowest level is no more than", name);
    }

    Expect(ValueOfQuality(*FindSetting("baseMip"), 0) == 1.0f, "the lowest level has the smaller textures");
    Expect(RangeOf("FARCLIP")->least == 550.0f / 3.0f && RangeOf("farclip")->most == 1583.0f && RangeOf("graphicsssao")->most == 4.0f && RangeOf("graphicsQuality")->most == 9.0f && !RangeOf("gamma"), "how far a slider goes");

    for (const char* const name : { "environmentDetail", "groundEffectDist", "shadowSoft", "shadowTextureSize", "modernGroundLightScale" }) {
        const Range range = *RangeOf(name);
        Expect(range.least == FindAccepted(name)->least && range.most == FindAccepted(name)->most, "a slider goes as far as the code for", name);
    }

    Expect(Text(134217728.0f) == "134217728" && Text(0.1f) == "0.1" && Text(1e-5f) == "0.00001" && Text(-2.0f) == "-2", "a number is written without an exponent");
}

void CheckFirstStart() {
    WriteLines({ { "farclip", "1277" }, { "groundEffectDist", "140" }, { "ssao", "1" }, { "gamma", "1.2" } });
    Start();
    ExpectQuality(9, "a file that knew no quality gets the highest");
    End();
    const Lines lines = ReadLines();
    Expect(lines.at("graphicsQuality") == "9" && lines.at("gamma") == "1.2" && lines.at("ssao") == "4", "the first start is written");
    Expect(lines.at("farclip") == "1277" && lines.at("farclip64") == "1583" && lines.at("groundEffectDist") == "140" && lines.at("groundEffectDist64") == "320", "the lines of the old client stay beside ours");

    Start();
    Type("ssao", "0");
    End();
    Start();
    ExpectQuality(9, "and it is given once", "ssao");
    Expect(Value("ssao") == "0", "what was changed since stays");
    End();
}

void CheckByHand() {
    WriteLines({ { "graphicsQuality", "9" }, { "graphicsShadowQuality", "2" }, { "terrainLodDist", "234" }, { "groundEffectDensity64", "32" }, { "weatherDensity64", "1" }, { "groundEffectDist64", "5000" } });
    Start();
    Expect(Value("terrainLodDist") == "234" && Value("groundEffectDensity") == "32" && Value("weatherDensity") == "1", "a value written by hand holds");
    Expect(Value("graphicsShadowQuality") == "2" && Value("shadowNumCascades") == "3" && Value("shadowSoft") == "0", "the level of a choice gives what has no line");
    Expect(Value("groundEffectDist") == "320", "a value that is refused is that of the level");
    End();
    const Lines lines = ReadLines();
    Expect(lines.at("terrainLodDist") == "234" && lines.at("groundEffectDensity64") == "32" && !lines.contains("groundEffectDensity"), "and it is written so");
    std::ofstream(CONFIG, std::ios::app) << "SET terrainLodDist \"456\"\nSET graphicsQuality \"8\"\n";
    Start();
    Expect(Value("terrainLodDist") == "456" && Value("graphicsQuality") == "8", "of two lines the last holds");
    CVar::Register("farclip64", "", CVAR_FLAGS::CVAR_NONE, "500", nullptr, CATEGORY_DEFAULT, true, nullptr, false);
    Type("farclip", "900");
    End();
    Start();
    Expect(Value("farclip") == "900", "a name of the file that is typed changes nothing");
    End();

    for (const char* const wrong : { "10", "ultra", "" }) {
        WriteLines({ { "graphicsQuality", wrong }, { "terrainLodDist", "234" }, { "farclip64", "500" } });
        Start();
        Expect(Value("graphicsQuality") == "9" && Value("terrainLodDist") == "234" && Value("farclip") == "500", "a level there is not takes nothing else away", wrong);
        End();
    }
}

void CheckChoices() {
    std::filesystem::remove(CONFIG);
    Start();
    ExpectQuality(9, "without a file it is the highest");

    for (uint32_t quality = LEVELS; quality-- > 0;) {
        Type("graphicsQuality", std::to_string(quality).c_str());
        ExpectQuality(quality, "every level sets all");
    }

    Type("graphicsQuality", "5");
    Type("farclip", "1234");
    ExpectQuality(5, "one setting is changed alone", "farclip");
    Expect(Value("farclip") == "1234", "one setting is changed alone");
    Type("graphicsShadowQuality", "5");
    Expect(Value("shadowNumCascades") == "4" && Value("farclip") == "1234" && Value("graphicsQuality") == "5", "a choice sets its own and no other");
    Type("graphicsViewDistance", "5");
    Expect(Value("farclip") == "1583", "the same level once more takes back what was changed alone");

    for (const char* const wrong : { "high", "" }) {
        Type("graphicsQuality", wrong);
        Expect(Value("graphicsQuality") == "5", "there is no level", wrong);
    }

    Type("graphicsSSAO", "5");
    Expect(Value("graphicsSSAO") == "4" && Value("ssao") == "4", "a level past the last of a choice is the last");
    Type("graphicsQuality", "-1");
    ExpectQuality(0, "one below the lowest is the lowest");
    Restore();
    ExpectQuality(9, "back to the highest");
    End();
}

void CheckOldClient() {
    for (const uint32_t quality : { 9u, 4u, 0u }) {
        const Lines old = { { "farclip", "777" }, { "groundEffectDist", "140" }, { "extShadowQuality", "3" }, { "specular", "1" } };
        WriteLines(old);
        Start();
        Type("graphicsQuality", std::to_string(quality).c_str());
        // The default of the old client, and one it refuses.
        Type("environmentDetail", "1.0");
        Type("groundEffectDist", "250");
        End();
        const Lines written = ReadLines();
        RunOldClient();
        Expect(ReadLines() == written, "the old client leaves the file as it is");
        RunOldClient();
        Start();

        for (const Setting& setting : Settings()) {
            const std::string_view name = setting.name;
            const std::string value = name == "environmentDetail" ? "1.0" : name == "groundEffectDist" ? "250" : Text(ValueOfQuality(setting, quality));
            Expect(Value(setting.name) == value, "nothing is lost between two clients:", setting.name);
        }

        End();
        const Lines after = ReadLines();
        Expect(std::ranges::all_of(old, [&](const auto& line) { return after.contains(line.first) && after.at(line.first) == line.second; }), "what the old client had is as it left it");

        for (const Accepted& setting : ACCEPTED) {
            const std::string own = std::string(setting.name) + "64";
            Expect(after.contains(setting.ofOldClient ? own : setting.name) && (!setting.ofOldClient || old.contains(setting.name) == after.contains(setting.name)), "one line for each client:", setting.name);
        }
    }
}

/// A setting of the table that has limits: what a line outside is worth, and which line counts as refused.
void CheckLinesOfTable() {
    struct Line {
        const char* text;
        const char* value;
    };

    // The level gives 14.
    for (const Line& line : { Line{ "0", "5" }, { "99", "50" }, { "8.0", "8.0" }, { "08", "08" }, { "14", "14" }, { "8.7", "8" }, { "none", "14" }, { "", "14" } }) {
        WriteLines({ { "graphicsQuality", "9" }, { "lodObjectCullSize", line.text } });
        CVar::Initialize("Config.wtf");
        OldClientFile::Read();
        Register();
        CVar::Register("lodObjectCullSize", "", CVAR_FLAGS::CVAR_ARCHIVE, "20", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(5, 50));
        Fill();
        Expect(Value("lodObjectCullSize") == line.value, "a line of a setting with limits:", line.text);
        End();
    }

    WriteLines({ { "graphicsQuality", "2" }, { "graphicsSSAO", "99" }, { "graphicsShadowQuality", "ultra" } });
    Start();
    Expect(Value("graphicsSSAO") == "4" && Value("graphicsShadowQuality") == std::to_string(FindChoice("graphicsShadowQuality")->ofQuality[2]), "a level past the last is the last, and a word is that of graphicsQuality");
    End();
}

/// What the console says of a setting does not depend on a line of the file.
void CheckHelp() {
    std::filesystem::remove(CONFIG);

    for (const bool hasLine : { false, true }) {
        CVar::Initialize("Config.wtf");
        Expect(!!CVar::Lookup("helped") == hasLine, "the line was written");
        CVar* const helped = CVar::Register("helped", "What it does", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_SOUND, false, nullptr, false);
        const CONSOLECOMMAND* const command = g_consoleCommandHash.Ptr("helped");
        Expect(helped->m_category == CATEGORY_SOUND && std::string_view(helped->m_help.m_str) == "What it does", "a setting has its help and its category", hasLine ? "with a line" : "without a line");
        Expect(command && command->m_category == CATEGORY_SOUND && std::string_view(command->m_helpText) == "What it does", "its command has them too", hasLine ? "with a line" : "without a line");
        Type("helped", "2");
        CVar::Destroy();
    }
}

std::string s_seen;

bool See(CVar*, const char*, const char* text, void*) {
    s_seen = text;
    return true;
}

CVar* MakeLimited(const char* name, const char* value, const CVarLimits& limits, uint32_t flags = CVAR_FLAGS::CVAR_ARCHIVE) {
    s_seen.clear();
    return CVar::Register(name, "", flags, value, See, CATEGORY_GRAPHICS, false, nullptr, false, limits);
}

void CheckLimits() {
    WriteLines({ { "levels", "12" }, { "scale", "0.25" }, { "word", "ultra" }, { "within", "2" }, { "waits", "-4" } });
    CVar::Initialize("Config.wtf");
    MakeLimited("levels", "3", CVarLimits::Whole(0, 5));
    Expect(Value("levels") == "5" && s_seen == "5" && CVar::Lookup("levels")->m_intValue == 5, "a line above the limits is the highest, for its reader too");
    MakeLimited("scale", "1", CVarLimits::Between(0.5f, 1.0f));
    Expect(Value("scale") == "0.5" && s_seen == "0.5" && CVar::Lookup("scale")->m_floatValue == 0.5f, "a line below the limits is the lowest");
    MakeLimited("word", "2", CVarLimits::Whole(1, 4));
    Expect(Value("word") == "2" && s_seen == "2", "a line that is no number is the default");
    MakeLimited("within", "1", CVarLimits::Whole(1, 4));
    Expect(Value("within") == "2", "a line within the limits stays");
    CVar* const waits = MakeLimited("waits", "0", CVarLimits::Whole(-1, 1), CVAR_FLAGS::CVAR_ARCHIVE_LATCH);
    Expect(Value("waits") == "-1", "a limit may be below zero");

    struct Typed {
        const char* text;
        const char* levels;
        const char* scale;
    };

    // By what was there before: 3 and 0.75.
    for (const Typed& typed : { Typed{ "6", "5", "1" }, { "-1", "0", "0.5" }, { "0", "0", "0.5" }, { "5", "5", "1" }, { "1.0", "1.0", "1.0" }, { "0.6", "0", "0.6" }, { "4.9", "4", "1" }, { " 1 ", "1", "1" }, { "1e10", "5", "1" }, { "-1e99", "0", "0.5" }, { "1e99", "5", "1" }, { "1e-99", "0", "0.5" }, { "inf", "5", "1" }, { "nan", "3", "0.75" }, { "", "3", "0.75" }, { "high", "3", "0.75" }, { "2x", "3", "0.75" } }) {
        Type("levels", "3");
        Type("levels", typed.text);
        Expect(Value("levels") == typed.levels, "a whole number typed as", typed.text);
        Type("scale", "0.75");
        Type("scale", typed.text);
        Expect(Value("scale") == typed.scale, "a number typed as", typed.text);
    }

    for (const Typed& typed : { Typed{ "-0.5", "0", "" }, { "5e0", "5", "" } }) {
        Type("levels", typed.text);
        Expect(Value("levels") == typed.levels, "a whole number typed as", typed.text);
    }

    MakeLimited("size", "0", CVarLimits::Whole(8, 200000000).OrZero());

    for (const Accepted& typed : { Accepted{ "0", 0, 0 }, { "-3", 0, 0 }, { "0.5", 0, 0 }, { "1", 8, 0 }, { "8", 8, 0 }, { "134217728", 134217728, 0 }, { "1e9", 200000000, 0 } }) {
        Type("size", "20");
        Type("size", typed.name);
        Expect(static_cast<float>(CVar::Lookup("size")->m_intValue) == typed.least, "zero is none, less than the least is the least:", typed.name);
    }

    Expect(CVar::Lookup("size")->GetLimits()->Lowest() == 0.0f && CVar::Lookup("levels")->GetLimits()->Lowest() == 0.0f && CVar::Lookup("within")->GetLimits()->Lowest() == 1.0f, "how far a script may go");
    Type("waits", "7");
    Expect(Value("waits") == "-1" && std::string_view(waits->GetSetValue()) == "1", "one that waits for a restart is corrected before it waits");
    waits->Update();
    Expect(Value("waits") == "1", "and is worth that after it");
    CVar::Register("levels", "", CVAR_FLAGS::CVAR_NONE, "9", nullptr, CATEGORY_DEFAULT, true, nullptr, true);
    Type("levels", "9");
    Expect(Value("levels") == "5", "a script that names it takes no limit away");
    CVar::Destroy();
    const Lines lines = ReadLines();
    Expect(lines.at("levels") == "5" && lines.at("within") == "2" && lines.at("waits") == "1", "the file keeps what it is worth");
}

/// The settings of the world as the client makes them, over a device that draws nothing.
void CheckSettingsOfWorld() {
    std::filesystem::remove(CONFIG);
    CVar::Initialize("Config.wtf");
    SilentDevice device;
    g_theGxDevicePtr = &device;
    CWorldParam::Initialize();
    CShadowQuery::Initialize();

    for (const Accepted& accepted : ACCEPTED) {
        // The others are made with the window, the weather and the characters.
        if (const std::string_view name = accepted.name; name == "weatherDensity" || name == "componentTextureLevel" || name == "textureFilteringMode" || name == "RenderFormat") {
            continue;
        }

        const CVar* const cvar = CVar::LookupRegistered(accepted.name);
        const std::optional<CVarLimits> limits = cvar ? cvar->GetLimits() : std::nullopt;
        Expect(limits && limits->Lowest() == accepted.least && limits->most == accepted.most, "the setting goes as far as it is known here:", accepted.name);
    }

    for (CONSOLECOMMAND* command = g_consoleCommandHash.m_fulllist.Head(); command; command = g_consoleCommandHash.m_fulllist.Next(command)) {
        const CVar* const cvar = CVar::LookupRegistered(command->m_key.m_str);

        if (!cvar || FindChoice(command->m_key.m_str)) {
            continue;
        }

        const std::optional<CVarLimits> limits = cvar->GetLimits();
        Expect(limits && limits->least < limits->most, "a setting of the world has limits:", command->m_key.m_str);

        // The size of the textures asks the whole client for new ones, a level of quality sets it, and a card that draws nothing refuses the others.
        static constexpr std::string_view NOT_HERE[] = { "baseMip", "graphicsQuality", "specular", "hwPCF", "extShadowQuality" };

        if (!limits || std::ranges::find(NOT_HERE, std::string_view(command->m_key.m_str)) != std::end(NOT_HERE)) {
            continue;
        }

        for (const char* const wrong : { "-1e9", "1e9" }) {
            Type(command->m_key.m_str, wrong);
            Expect(cvar->m_floatValue == (*wrong == '-' ? limits->Lowest() : limits->most), "a value outside goes to the nearest:", command->m_key.m_str);
        }
    }

    for (const char* const gone : { "ssaoBlur", "shadowMaps", "modernBuildingReflections", "modernBuildingLayers", "modernPlayerLamp", "modernGrassWind", "MaxLights", "lod", "texLodBias", "nearclip", "mapObjLightLOD", "waterLOD", "horizonNearclipScale", "worldPoolUsage", "gxTextureCacheSize",
             "modernSky", "modernModels", "modernStockModels", "modernStockMaps", "modernModelsEverywhere", "modernPlacedObjects", "modernGround", "modernFarGround", "modernParticles", "modernWater", "modernWaterBelow", "modernWaves", "modernGrass", "modernPlaceFogs" }) {
        Expect(!CVar::LookupRegistered(gone), "a name of before is no more:", gone);
    }

    CVar::Destroy();
    g_theGxDevicePtr = nullptr;
}

/// As a script does with ConsoleExec.
void Run(std::string command) {
    ConsoleCommandExecute(command.data(), 0);
}

/// Each way the console has to change a setting, while that one is read only.
void CheckReadOnly() {
    std::filesystem::remove(CONFIG);
    CVar::Initialize("Config.wtf");
    CVar* const kept = CVar::Register("kept", "", CVAR_FLAGS::CVAR_ARCHIVE, "1", See, CATEGORY_DEFAULT, false, nullptr, false);
    Run("kept 2");
    Expect(Value("kept") == "2" && s_seen == "2", "the console changes a setting");
    kept->SetReadOnly(true);
    s_seen.clear();

    for (const char* const command : { "kept 3", "set kept 3", "cvar_reset kept", "cvar_default kept", "cvar_reset", "cvar_default" }) {
        Run(command);
        Expect(Value("kept") == "2" && s_seen.empty(), "one that is read only stays, and nobody hears of another value:", command);
    }

    kept->SetReadOnly(false);
    Run("cvar_default kept");
    Expect(Value("kept") == "1" && s_seen == "1", "afterwards it changes again");
    CVar::Destroy();
}

/// What a script or the settings kept by a server may put into the file of this computer.
void CheckOneLineEach() {
    std::filesystem::remove(CONFIG);
    CVar::Initialize("Config.wtf");
    CVar::Register("kept", "", CVAR_FLAGS::CVAR_NONE, "1", See, CATEGORY_DEFAULT, false, nullptr, false);
    CVar* const text = CVar::Register("text", "", CVAR_FLAGS::CVAR_NONE, "", nullptr, CATEGORY_DEFAULT, false, nullptr, false);
    text->Set("one\nSET kept \"2", true, false, false, true);
    CVar::Register("kept 3", "", CVAR_FLAGS::CVAR_NONE, "4", nullptr, CATEGORY_DEFAULT, true, nullptr, true);
    CVar::Register("kept\n", "", CVAR_FLAGS::CVAR_NONE, "5", nullptr, CATEGORY_DEFAULT, true, nullptr, true);
    CVar::Register("kept", "", CVAR_FLAGS::CVAR_NONE, "6", nullptr, CATEGORY_DEFAULT, true, nullptr, true);
    s_seen.clear();
    Run("kept 7");
    Expect(s_seen == "7", "the client still hears of a setting that a script has named");
    Run("kept 1");
    CVar::Destroy();
    const Lines lines = ReadLines();
    Expect(lines.at("text") == "one" && !lines.contains("kept"), "a value is one line, and a name is one word");

    CVar::Initialize("Config.wtf");
    CVar::Register("kept", "", CVAR_FLAGS::CVAR_NONE, "1", nullptr, CATEGORY_DEFAULT, false, nullptr, false);
    CVar::Register("ofAccount", "", CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT, "1", nullptr, CATEGORY_DEFAULT, false, nullptr, false);
    WriteLines({ { "kept", "2" }, { "ofAccount", "2" } });
    const HOSFILE file = OsCreateFile(CONFIG.string().c_str(), OS_GENERIC_READ, 0, OS_OPEN_EXISTING, OS_FILE_ATTRIBUTE_NORMAL, OS_FILE_TYPE_ANY);
    CVar::Load(file, CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT);
    OsCloseFile(file);
    Expect(Value("kept") == "1" && Value("ofAccount") == "2", "the settings of an account change none of this computer");
    CVar::Destroy();
}

bool TakeOneOrTwo(CVar*, const char*, const char* value, void*) {
    return !strcmp(value, "1") || !strcmp(value, "2");
}

/// A setting that waits for the next start, with a text in the file that it refuses.
void CheckRefusedLatched() {
    WriteLines({ { "waits", "bad" } });
    CVar::Initialize("Config.wtf");
    CVar* const waits = CVar::Register("waits", "", CVAR_FLAGS::CVAR_LATCH, "1", TakeOneOrTwo, CATEGORY_DEFAULT, false, nullptr, false);
    Expect(Value("waits") == "1", "a text the setting refuses gives its default at once");
    Run("waits 2");
    Expect(Value("waits") == "1" && !strcmp(waits->GetSetValue(), "2"), "a new value waits for the next start");
    waits->Default();
    CVar::Destroy();
    const Lines lines = ReadLines();
    Expect(!lines.contains("waits") || lines.at("waits") != "bad", "the refused text leaves the file");
}

constexpr const char* SERVER_FILE = "realmlist.wtf";

void WriteServerFile(std::string_view text) {
    std::ofstream(SERVER_FILE, std::ios::binary | std::ios::trunc) << text;
}

std::string ReadServerFile() {
    std::ifstream file(SERVER_FILE, std::ios::binary);
    return { std::istreambuf_iterator<char>(file), {} };
}

/// A start of the client, as far as the settings of the storage.
void StartStorage() {
    CVar::Initialize("Config.wtf");
    ClientStorage::ReadSettings();
    CVar::Register("realmList", "", CVAR_FLAGS::CVAR_NONE, "", ServerFile::OnChanged, CATEGORY_NET, false, nullptr, false);
}

/// Where the addresses are kept, and that they stay there.
void CheckServerFile() {
    snprintf(SFile::m_basePath, sizeof(SFile::m_basePath), "%s\\", std::filesystem::current_path().string().c_str());
    WriteLines({ { "storageAddress", "files.example.org" }, { "storageProduct", "game" }, { "storageDownload", "1" } });
    std::filesystem::remove(SERVER_FILE);
    StartStorage();
    const std::string moved = "SET storageAddress \"files.example.org\"\r\nSET storageProduct \"game\"\r\n";
    Expect(Value("storageAddress") == "files.example.org" && Value("storageProduct") == "game" && ReadServerFile() == moved, "an address of Config.wtf is moved");
    Lines lines = ReadLines();
    Expect(!lines.contains("storageAddress") && !lines.contains("storageProduct") && lines.at("storageDownload") == "1", "at once, and nothing else");
    CVar::Destroy();
    Expect(!ReadLines().contains("storageAddress"), "it does not come back at the end");

    WriteServerFile("# mine\r\nset realmlist \"login.example.org\"\r\n");
    StartStorage();
    Expect(Value("storageAddress").empty() && Value("storageProduct").empty() && ClientStorage::UsesArchives(), "a line that is taken out counts as taken out");
    CVar::Destroy();

    WriteLines({ { "storageAddress", "old.example.org" }, { "storageProduct", "old" } });
    const std::string text = "# mine\r\nset realmlist \"login.example.org\"\r\nset storageAddress \"files.example.org\"\r\n";
    WriteServerFile(text);
    StartStorage();
    Expect(Value("storageAddress") == "files.example.org" && Value("storageProduct").empty() && ReadServerFile() == text, "an old address does not replace the one of the file");

    // As in the world.
    for (const char* const name : { "realmList", "storageAddress", "storageProduct" }) {
        CVar::Lookup(name)->SetReadOnly(true);
    }

    for (const char* const command : { "realmList other.example.org", "set storageAddress other.example.org", "cvar_default storageAddress", "cvar_reset realmList", "cvar_default" }) {
        Run(command);
        Expect(ReadServerFile() == text, "the file stays while its settings are read only:", command);
    }

    for (const char* const name : { "realmList", "storageAddress", "storageProduct" }) {
        CVar::Lookup(name)->SetReadOnly(false);
    }

    {
        const HANDLE held = CreateFileA(SERVER_FILE, GENERIC_READ, FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        Expect(held != INVALID_HANDLE_VALUE && !ServerFile::Has("realmList"), "a file that somebody holds cannot be read");
        Run("realmList other.example.org");
        CloseHandle(held);
        Expect(ReadServerFile() == text, "and is not written then");
    }

    Run("realmList new.example.org");
    Expect(ReadServerFile() == "# mine\r\nSET realmlist \"new.example.org\"\r\nset storageAddress \"files.example.org\"\r\n", "a new address replaces its line only");
    CVar::Destroy();
    std::filesystem::remove(SERVER_FILE);
}

/// Every setting that can be made without a window, a device or a world, as the client makes it.
void CheckEverySetting() {
    std::filesystem::remove(CONFIG);
    CVar::Initialize("Config.wtf");
    Register();
    SI2::RegisterSoundEngineCVars();
    SI2::RegisterCVars();
    Units::ClientInitialize();
    UnreadSettings::RegisterOfMachine();
    CGGameUI::RegisterGameCVars();
    uint32_t limited = 0;

    for (CONSOLECOMMAND* command = g_consoleCommandHash.m_fulllist.Head(); command; command = g_consoleCommandHash.m_fulllist.Next(command)) {
        const CVar* const cvar = CVar::LookupRegistered(command->m_key.m_str);
        const std::optional<CVarLimits> limits = cvar ? cvar->GetLimits() : std::nullopt;

        if (limits) {
            limited++;
            Expect(limits->least < limits->most, "limits that leave a choice:", command->m_key.m_str);
            Expect(limits->Corrected(cvar->m_defaultValue.m_str) == cvar->m_defaultValue.m_str, "a default within its limits:", command->m_key.m_str);
            Expect(limits->Corrected(cvar->m_stringValue.m_str) == cvar->m_stringValue.m_str, "a value within its limits:", command->m_key.m_str);
        }
    }

    Expect(limited > 200, "the settings of the game are there:", std::to_string(limited));

    for (const UnreadSettings::Setting& setting : UnreadSettings::List()) {
        const CVar* const cvar = CVar::LookupRegistered(setting.name);
        Expect(cvar && !cvar->m_callback && !cvar->GetLimits(), "a setting nothing reads is known, and no more than that:", setting.name);
        Type(setting.name, "7");
        Expect(Value(setting.name) == "7", "it keeps what it is given:", setting.name);
    }

    CVar::Destroy();
    const Lines lines = ReadLines();

    for (const UnreadSettings::Setting& setting : UnreadSettings::List()) {
        const auto line = lines.find(OldClientFile::NameOf(setting.name));
        Expect((line != lines.end() && line->second == "7") == (setting.scope == CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CONFIG), "the file of the machine has those of the machine:", setting.name);
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 || !std::filesystem::is_directory(argv[1]) || !std::filesystem::is_empty(argv[1])) {
        printf("GraphicsQualityTest <empty folder>\n");
        return 2;
    }

    std::filesystem::current_path(argv[1]);
    CheckTable();
    CheckFirstStart();
    CheckByHand();
    CheckChoices();
    CheckOldClient();
    CheckLinesOfTable();
    CheckHelp();
    CheckLimits();
    CheckReadOnly();
    CheckOneLineEach();
    CheckRefusedLatched();
    CheckServerFile();
    CheckEverySetting();
    CheckSettingsOfWorld();
    printf("%u checks, %u failed\n", static_cast<unsigned>(s_checks), static_cast<unsigned>(s_failed));
    return s_failed != 0;
}
