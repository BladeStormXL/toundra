#include "tools/scripted-world/ScriptedWorld.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "engine/base/Status.h"
#include "engine/blizzard-core/files/ArchiveNames.h"
#include "engine/blizzard-core/files/SFile2-Core.h"
#include "engine/blizzard-core/files/StorageFiles.h"
#include "engine/graphics/device/gpu-resources/CGxTexFlags.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/models/M2Model.h"
#include "engine/ui/frames/CSimpleTop.h"
#include "engine/ui/regions/CSimpleTexture.h"
#include "engine/ui/widgets/CSimpleModel.h"
#include "engine/ui/script/FrameScript.h"
#include "engine/ui/xml/LoadListener.h"
#include "game/extensions/Common.h"
#include "game/world/World.h"
#include "game/world/buildings/BuildingData.h"
#include "game/world/buildings/CMapObj.h"
#include "game/world/buildings/MapObjGroup.h"
#include "third-party/lua-5.1/src/lgc.h"
#include "third-party/lua-5.1/src/lstate.h"
#include "tools/scripted-world/Fields.h"

// Scene "interface-files": an extension loads files of the interface in the game, as an addon of its own. When the files of
// the client are loaded, from an event, from a script, from an addon (refused), in a fight, after a reload, and while the
// interface goes (refused). The files are written in the run folder, in a folder opened as an archive.
// It wants --addon tools/scripted-world/addon/ScriptedWorldFiles.

static const float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };
static const char* const ARCHIVE = "scripted-files.MPQ";

static const ext_interface_api& s_api = ExtensionTables::g_interface;
static SArchive* s_archive;
static std::string s_atLoad;  // what the calls around the load of the interface answered
static std::string s_atLogout; // what a script got for its call while the interface went

static std::string Global(const char* name) {
    std::string value;
    return LuaGlobal(name, value) ? value : "(nil)";
}

/// What a load answers: "1 of 3 failed", or "refused".
static std::string Load(const char* addon, const std::vector<const char*>& files) {
    uint32_t failed = 0;

    if (!s_api.load_files(files.data(), static_cast<uint32_t>(files.size()), addon, &failed)) {
        return "refused";
    }

    return std::to_string(failed) + " of " + std::to_string(files.size()) + " failed";
}

/// ScriptedWorld_Load(addon, file...): the function of the extension.
static int ScriptLoad(void* state, void*) {
    lua_State* L = static_cast<lua_State*>(state);
    std::vector<const char*> files;

    for (int i = 2; i <= lua_gettop(L); i++) {
        files.push_back(lua_tostring(L, i));
    }

    const std::string answer = Load(lua_tostring(L, 1), files);
    lua_pushstring(L, answer.c_str());
    return 1;
}

/// ScriptedWorld_Aside(file): the extension asks as the code of the client; without a file a script error leaves that place.
static int ScriptAside(void* state, void*) {
    lua_State* L = static_cast<lua_State*>(state);
    struct Asked {
        const char* file;
        std::string answer;
    };
    Asked asked = { lua_tostring(L, 1), "" };
    ExtensionTables::g_lua.as_own([](void* user) {
        Asked* work = static_cast<Asked*>(user);

        if (!work->file) {
            luaL_error(FrameScript_GetContext(), "raised in the extension");
        }

        work->answer = Load("Packed_One", { work->file });
    }, &asked);
    lua_pushstring(L, asked.answer.c_str());
    return 1;
}

/// ScriptedWorld_Signal(addon): the extension signals ADDON_LOADED for it.
static int ScriptSignal(void* state, void*) {
    lua_State* L = FrameScript_GetContext();
    const int top = lua_gettop(L);
    const char* addon = lua_tostring(static_cast<lua_State*>(state), 1);
    lua_pushstring(L, "ADDON_LOADED");
    lua_pushstring(L, addon);
    s_api.signal_event(L, static_cast<uint32_t>(s_api.event_index("ADDON_LOADED", -1)), 2);
    lua_settop(L, top);
    return 0;
}

/// ScriptedWorld_Leaving(answer): the interface goes, and its globals with it.
static int ScriptLeaving(void* state, void*) {
    const char* answer = lua_tostring(static_cast<lua_State*>(state), 1);
    s_atLogout += std::string(answer ? answer : "(nil)") + ";";
    return 0;
}

/// ScriptedWorld_Arm(): the next allocation of a script runs a finalizer that waits.
static int ScriptArm(void* state, void*) {
    lua_State* L = static_cast<lua_State*>(state);
    global_State* g = G(L);
    const int granularity = g->gcstepmul;
    g->gcstepmul = 1;

    for (int i = 0; i < 40000000 && !(g->gcstate == GCSfinalize && g->tmudata); i++) {
        luaC_step(L);
    }

    g->gcstepmul = granularity;
    g->GCthreshold = g->totalbytes;
    return 0;
}

/// ScriptedWorld_Place(): where a file named now would be looked for.
static int ScriptPlace(void* state, void*) {
    lua_pushstring(static_cast<lua_State*>(state), LoadListener::g_archivesOnly ? "archives" : "anywhere");
    return 1;
}

static void OnLoad(uint32_t where, int after, const char*, const char*) {
    if (where != EXT_INTERFACE_GAME) {
        return;
    }

    s_atLoad += Load("Packed_One", { "Interface\\AddOns\\Packed_One\\Core.lua", "Interface\\AddOns\\Packed_One\\Missing.lua", "Interface\\AddOns\\Packed_One\\Window.xml" }) + ";";

    if (after) {
        lua_State* L = FrameScript_GetContext();
        lua_pushstring(L, "ADDON_LOADED");
        lua_pushstring(L, "Packed_One");
        s_api.signal_event(L, static_cast<uint32_t>(s_api.event_index("ADDON_LOADED", -1)), 2);
    }
}

static void Pack(const std::string& name, const std::string& text) {
    const std::filesystem::path path = std::filesystem::path(ARCHIVE) / "Interface" / "AddOns" / name;
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}

static void Prepare() {
    Pack("Packed_One/Core.lua",
         "local addon, own = ...\n"
         "own.name = addon\n"
         "PO_ADDON, PO_SECURE = addon, issecure() and 'secure' or 'tainted'\n"
         "PO_LOADS = (PO_LOADS or 0) + 1\n"
         // A text the client uses as a format, with other arguments: it goes on with its own.
         "DURABILITY_TEMPLATE = 'changed %s'\n");
    Pack("Packed_One/Window.xml",
         "<Ui><Frame name=\"PackedWindow\" parent=\"UIParent\"><Size x=\"60\" y=\"20\"/><Anchors><Anchor point=\"CENTER\"/></Anchors><Scripts>"
         "<OnLoad>PO_EVENTS = '' self:RegisterEvent('ADDON_LOADED') self:RegisterEvent('PLAYER_LOGOUT') self:RegisterEvent('ADDON_ACTION_BLOCKED')</OnLoad>"
         "<OnEvent>if event == 'PLAYER_LOGOUT' then ScriptedWorld_Leaving(ScriptedWorld_Load('Packed_One', 'Interface\\\\AddOns\\\\Packed_One\\\\Core.lua')) "
         "elseif event == 'ADDON_ACTION_BLOCKED' then PO_BLOCKED = (PO_BLOCKED or 0) + 1 "
         "elseif strsub(arg1, 1, 7) == 'Packed_' then PO_EVENTS = PO_EVENTS .. arg1 .. ' ' .. ScriptedWorld_Load(arg1, 'Interface\\\\AddOns\\\\Packed_One\\\\Event.lua') .. ';' end</OnEvent>"
         "</Scripts></Frame></Ui>");
    Pack("Packed_One/Event.lua", "PO_FROM_EVENT = (PO_FROM_EVENT or '') .. (...) .. (issecure() and ' secure;' or ' tainted;')");
    // Both ask for the addon, then name a loose file of it.
    const std::string loose = "<Script file=\"..\\ScriptedWorldFiles\\Loose.lua\"/><Script>PO_PLACE = ScriptedWorld_Place()</Script></Ui>";
    Pack("Packed_One/Asks.lua", "PO_ASKED = tostring((LoadAddOn('ScriptedWorldFiles')))");
    Pack("Packed_One/Asks.xml", "<Ui><Script file=\"Asks.lua\"/>" + loose);
    Pack("Packed_One/Leaves.lua",
         "do local garbage = newproxy(true) getmetatable(garbage).__gc = function() PO_LEFT_AT = ScriptedWorld_Place() error('raised in the load') end end\n"
         "ScriptedWorld_Arm()\n"
         "PO_ASKED = tostring((pcall(LoadAddOn, 'ScriptedWorldFiles')))");
    Pack("Packed_One/Leaves.xml", "<Ui><Script file=\"Leaves.lua\"/>" + loose);
    Pack("Packed_One/Calls.lua", "ScriptedWorldFiles_Called() PO_AFTER_CALL = issecure() and 'secure' or 'tainted'");
    Pack("Packed_One/Clean.lua", "PO_CLEAN = issecure() and 'secure' or 'tainted'");
    Pack("Packed_One/Fight.xml",
         "<Ui><Button name=\"PackedButton\" parent=\"UIParent\" inherits=\"SecureActionButtonTemplate\" hidden=\"true\"><Size x=\"30\" y=\"30\"/><Scripts>"
         "<OnLoad>self:SetAttribute('type', 'spell') self:SetPoint('CENTER', 10, 20) self:Show()</OnLoad></Scripts></Button></Ui>");
    Check(SFile::OpenArchive(ARCHIVE, 200, 0, &s_archive) && s_archive, "the folder of the files is opened as an archive");
    Check(s_api.register_function("ScriptedWorld_Load", ScriptLoad, nullptr) && s_api.register_function("ScriptedWorld_Leaving", ScriptLeaving, nullptr) && s_api.register_function("ScriptedWorld_Arm", ScriptArm, nullptr) &&
              s_api.register_function("ScriptedWorld_Place", ScriptPlace, nullptr) && s_api.register_function("ScriptedWorld_Aside", ScriptAside, nullptr) && s_api.register_function("ScriptedWorld_Signal", ScriptSignal, nullptr), "the functions of the extension are taken");
    s_api.set_load(OnLoad);
}

/// What the load of the interface left, the first time and after a reload.
static void CheckLoaded() {
    Check(s_atLoad == "refused;1 of 3 failed;", "before the files of the client and after them: %s", s_atLoad.c_str());
    s_atLoad.clear();
    Check(Global("PO_ADDON") == "Packed_One" && Global("PO_SECURE") == "secure" && Global("PO_LOADS") == "1", "the script ran once, as the code of the client, with the name of its addon");
    Check(Global("PO_EVENTS") == "Packed_One 0 of 1 failed;" && Global("PO_FROM_EVENT") == "Packed_One secure;", "its window heard the event, and loaded a file from it: %s", Global("PO_EVENTS").c_str());
    RunLua("SW_STATE = tostring(PackedWindow:IsVisible()) .. ' ' .. tostring(PackedWindow:GetParent() == UIParent) .. ' ' .. tostring(issecurevariable('PackedWindow')) .. ' ' .. tostring(IsAddOnLoaded('Packed_One'))");
    Check(Global("SW_STATE") == "1 true 1 nil", "the window is shown, without taint, and no addon of the list: %s", Global("SW_STATE").c_str());
    const std::string text = FrameScript_GetFormat("DURABILITY_TEMPLATE", -1, GENDER_NOT_APPLICABLE);
    Check(text.find("%s") == std::string::npos && text.find("%d") != std::string::npos, "the client keeps its own format: %s", text.c_str());
}

static void CheckAddon() {
    RunLua("SW_ANSWER = ScriptedWorld_Load(nil, 'Interface\\\\AddOns\\\\Packed_One\\\\Asks.xml', 'Interface\\\\AddOns\\\\ScriptedWorldFiles\\\\ScriptedWorldFiles.lua', 'Interface\\\\AddOns\\\\Packed_One\\\\Calls.lua', 'Interface\\\\AddOns\\\\Packed_One\\\\Clean.lua')");
    Check(Global("ScriptedWorldFiles_Loaded") == "tainted", "a file asked for an addon of the player, whose loose file is loaded (run.sh --addon <tools/scripted-world/addon/ScriptedWorldFiles>): %s", Global("PO_ASKED").c_str());
    Check(Global("SW_ANSWER") == "1 of 4 failed", "that loose file is refused in the list of the extension: %s", Global("SW_ANSWER").c_str());
    Check(Global("ScriptedWorldFiles_Loose") == "(nil)" && Global("PO_PLACE") == "archives", "another one is refused in the very file that asked for the addon: %s", Global("PO_PLACE").c_str());
    Check(Global("ScriptedWorldFiles_Answer") == "refused" && Global("PO_LOADS") == "1", "the addon asked for a file through the extension: %s", Global("ScriptedWorldFiles_Answer").c_str());
    Check(Global("ScriptedWorldFiles_Aside") == "refused" && Global("ScriptedWorldFiles_Raised") == "false refused", "it asked where the extension works as the client does, and after an error there: %s, %s", Global("ScriptedWorldFiles_Aside").c_str(), Global("ScriptedWorldFiles_Raised").c_str());
    Check(Global("PO_EVENTS") == "Packed_One 0 of 1 failed;Packed_Late refused;", "a window of the extension asked in an event the addon had signalled: %s", Global("PO_EVENTS").c_str());
    RunLua("SW_ANSWER = ScriptedWorld_Aside('Interface\\\\AddOns\\\\Packed_One\\\\Clean.lua')");
    Check(Global("SW_ANSWER") == "0 of 1 failed", "the client itself asks there, and is not refused: %s", Global("SW_ANSWER").c_str());
    Check(Global("ScriptedWorldFiles_Caller") == "tainted" && Global("PO_AFTER_CALL") == "tainted" && Global("PO_CLEAN") == "secure", "its function runs with its taint when a file calls it, and the next file has none: %s, %s, %s",
          Global("ScriptedWorldFiles_Caller").c_str(), Global("PO_AFTER_CALL").c_str(), Global("PO_CLEAN").c_str());
}

/// The interface is new, and the addon not loaded: a script error leaves its load.
static void CheckLeft() {
    RunLua("SW_ANSWER = ScriptedWorld_Load(nil, 'Interface\\\\AddOns\\\\Packed_One\\\\Leaves.xml', 'Interface\\\\AddOns\\\\ScriptedWorldFiles\\\\Loose.lua')");
    Check(Global("PO_ASKED") == "false" && Global("PO_LEFT_AT") == "anywhere" && Global("ScriptedWorldFiles_Loaded") == "(nil)", "a script error left the load of the addon: %s, %s", Global("PO_ASKED").c_str(), Global("PO_LEFT_AT").c_str());
    Check(Global("SW_ANSWER") == "1 of 2 failed" && Global("ScriptedWorldFiles_Loose") == "(nil)" && Global("PO_PLACE") == "archives", "its loose file is still refused: %s, %s", Global("SW_ANSWER").c_str(), Global("PO_PLACE").c_str());
}

static void CheckFight() {
    Check(!CSimpleTop::s_instance->m_allowProtectedActions, "the fight holds the protected actions");
    RunLua("SW_ANSWER = ScriptedWorld_Load('Packed_One', 'Interface\\\\AddOns\\\\Packed_One\\\\Fight.xml') local _, _, _, x, y = PackedButton:GetPoint() "
           "SW_STATE = tostring(InCombatLockdown()) .. ' ' .. tostring(PackedButton:IsVisible()) .. ' ' .. tostring((PackedButton:IsProtected())) .. ' ' .. PackedButton:GetAttribute('type') .. ' ' .. floor(x + 0.5) .. ' ' .. floor(y + 0.5) .. ' ' .. tostring(PO_BLOCKED)");
    Check(Global("SW_ANSWER") == "0 of 1 failed" && Global("SW_STATE") == "1 1 1 spell 10 20 nil", "a protected button is made whole, and nothing was held back: %s, %s", Global("SW_ANSWER").c_str(), Global("SW_STATE").c_str());
}

static void SceneInterfaceFiles(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    script.When("the login screens are there: an extension comes", AtLogin, 120000, Prepare);
    StepsEnterWorld(script);
    script.After(1000, "the files of the extension", CheckLoaded);
    script.After(200, "an addon of the player", CheckAddon);
    script.After(200, "a fight begins", [] {
        Update().Values(g_server.player.guid, { { F_UNIT_FLAGS, UNIT_FLAGS::UNIT_FLAG_IN_COMBAT } }).Send();
    });
    script.After(500, "a window in the fight", CheckFight);
    script.After(200, "the fight is over, and the interface is loaded again", [] {
        Update().Values(g_server.player.guid, { { F_UNIT_FLAGS, 0 } }).Send();
        s_atLogout.clear();
        RunLua("SW_MARK = 'old' ReloadUI()");
    });
    script.When("the interface is new", [] { return Global("SW_MARK") == "(nil)" && Global("PO_EVENTS") != "(nil)"; }, 60000, [] {
        Check(s_atLogout == "refused;", "a script that asked while the interface went: %s", s_atLogout.c_str());
        s_atLogout.clear();
    });
    script.After(1000, "the files of the extension again", CheckLoaded);
    script.After(200, "a script error in the load of the addon", CheckLeft);
    StepsLogout(script);
    script.After(500, "at the login screens", [] {
        Check(s_atLogout == "refused;" && s_atLoad.empty(), "a script that asked during the logout: %s", s_atLogout.c_str());
        RunLua("SW_ANSWER = ScriptedWorld_Load('Packed_One', 'Interface\\\\AddOns\\\\Packed_One\\\\Clean.lua')");
        Check(Global("SW_ANSWER") == "0 of 1 failed" && Global("PO_CLEAN") == "secure", "they load a file too: %s", Global("SW_ANSWER").c_str());
        s_api.set_load(nullptr);
        SFile::CloseArchive(s_archive);
    });
    StepsQuit(script);
}

static SceneEntry s_interfaceFiles("interface-files", "files of the interface an extension loads in the game: at the load, from an event, a script and an addon, in a fight, after a reload, while the interface goes", SceneInterfaceFiles);

// Scene "file-numbers": a script shows textures and models by the number of their file and by its name, and is told what it gave. The files
// are the first ones of the data that have both. From a storage it also asks for older files by their number first. With -picture <number> it shows this one too, a BLP or a TGA.

static CScriptRegion* RegionOf(const char* global) {
    lua_State* const L = FrameScript_GetContext();
    lua_getglobal(L, global);
    const uint64_t widget = ExtensionTables::g_widgets.from_script(L, -1);
    lua_pop(L, 1);
    return ExtensionTables::WidgetRegion(widget);
}

/// Shows a file in a new region of `kind` by its number and in another by its name, in both orders. Whether both show one file of the caches.
static void CheckNumber(const char* kind, uint32_t number, std::string name, bool (*isSame)(CScriptRegion* a, CScriptRegion* b)) {
    const std::string digits = std::to_string(number);
    // As the scripts are told of a file: a texture without its ending.
    name.resize(!strcmp(kind, "Texture") ? std::min(name.rfind('.'), name.size()) : name.size());
    std::replace(name.begin(), name.end(), '/', '\\');

    for (const bool numberFirst : { true, false }) {
        std::string code = "local name = [[" + name + "]] SW_KIND, SW_FIRST = '" + kind + "', " + (numberFirst ? digits : "name") + " SW_SECOND = " + (numberFirst ? "name" : "'" + digits + "'");
        RunLua((code + " local function make(file) local region = SW_KIND == 'Texture' and UIParent:CreateTexture() or CreateFrame('Model', nil, UIParent) region['Set' .. SW_KIND](region, file) return region end "
                       "SW_A, SW_B = make(SW_FIRST), make(SW_SECOND) SW_TOLD = tostring(SW_A['Get' .. SW_KIND](SW_A)) .. ' ' .. tostring(SW_B['Get' .. SW_KIND](SW_B))")
                   .c_str());
        const std::string wanted = numberFirst ? digits + " " + name : name + " " + digits;
        const bool isTold = !_stricmp(Global("SW_TOLD").c_str(), wanted.c_str());
        // An extension may have put a SetTexture of its own in place of the one of the client, which ExtTablesTest checks.
        Check(isTold || !strcmp(kind, "Texture"), "a %s by %s: a script is told \"%s\"", kind, numberFirst ? "its number, then its name" : "its name, then its number", Global("SW_TOLD").c_str());
        CScriptRegion* const a = RegionOf("SW_A");
        CScriptRegion* const b = RegionOf("SW_B");
        Check(a && b && isSame(a, b), "both show one %s", kind);
        RunLua("SW_A:Hide() SW_B:Hide() SW_A, SW_B = nil, nil");
    }
}

/// Of a storage: a model and a building of the older format, asked for by their number first. Only their own name tells their other files.
static CM2Model* s_oldModel;
static CMapObj* s_oldBuilding;

static std::string Whole(uint32_t number) {
    void* bytes = nullptr;
    uint32_t size = 0;

    if (!SFile::LoadFile(FileKey(number), &bytes, &size, 0, nullptr)) {
        return {};
    }

    std::string whole(static_cast<const char*>(bytes), size);
    SFile::Unload(bytes);
    return whole;
}

static bool IsOldModel(const std::string& file) {
    return file.starts_with(std::string_view("MD20\x08\x01\0\0", 8));
}

/// A root whose groups have no number.
static bool IsOldBuilding(const std::string& file) {
    return file.compare(12, 4, "DHOM") == 0 && file.find("DIFG") == std::string::npos;
}

static double NameTime(uint32_t number) {
    const auto start = std::chrono::steady_clock::now();
    SFile::NameOf(FileKey(number));
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

static void AskOldFiles() {
    const double first = NameTime(119369), second = NameTime(122909);
    Trace("the first name out of the list of the storage took %.1f ms, the next one %.2f ms", first, second);

    for (uint32_t number = 1; number < 6000000 && (!s_oldModel || !s_oldBuilding); number++) {
        const char* const name = ArchiveNames::Find(number);
        const char* const ending = name ? strrchr(name, '.') : nullptr;
        const bool isModel = ending && !s_oldModel && !_stricmp(ending, ".m2");
        const bool isBuilding = ending && !s_oldBuilding && !_stricmp(ending, ".wmo");

        if ((!isModel && !isBuilding) || SFile::Identify(name).number != number) {
            continue;
        }

        const std::string file = Whole(number);
        const std::string digits = std::to_string(number);

        if (isModel && IsOldModel(file)) {
            CM2Model* const model = World::s_m2Scene->CreateModel(FileKey(number), 0);

            // Not one the world has already.
            if (digits == model->m_shared->m_fileName) {
                s_oldModel = model;
                CM2Model* const other = World::s_m2Scene->CreateModel(name, 0);
                Check(other->m_shared == model->m_shared, "the model %u by its name after its number is one with it", number);
                other->Release();
            } else {
                model->Release();
            }
        } else if (isBuilding && file.size() > 16 && IsOldBuilding(file)) {
            CMapObj* const building = CMapObj::Create(FileKey(number));

            if (digits == building->wmoName) {
                s_oldBuilding = building;
                CMapObj* const other = CMapObj::Create(name);
                Check(other == building, "the building %u by its name after its number is one with it", number);
                CMapObj::Delete(other);
            } else {
                CMapObj::Delete(building);
            }
        }
    }

    Check(s_oldModel && s_oldBuilding, "the storage has a model and a building of the older format with a number and a name");
}

static void CheckOldFiles() {
    if (s_oldModel) {
        const CM2Shared& file = *s_oldModel->m_shared;
        const std::string name = ArchiveNames::Find(FileKey(file.m_fileName).GetNumber());
        Check(s_oldModel->IsLoaded(0, 0) && !_stricmp(file.m_partsName.c_str(), name.substr(0, name.rfind('.')).c_str()), "the model %s has the skin of %s", file.m_fileName, name.c_str());
        s_oldModel->Release();
        s_oldModel = nullptr;
    }

    if (s_oldBuilding) {
        s_oldBuilding->WaitLoad();
        Check(!s_oldBuilding->groups.empty(), "the building %s has %u groups", s_oldBuilding->wmoName, static_cast<uint32_t>(s_oldBuilding->groups.size()));

        if (!s_oldBuilding->groups.empty()) {
            s_oldBuilding->ReadGroup(0);
            s_oldBuilding->WaitLoadGroup(0);
            Check(!s_oldBuilding->groups[0]->data->positions.empty(), "its first group is there, that of %s", s_oldBuilding->partsName.c_str());
        }

        CMapObj::Delete(s_oldBuilding);
        s_oldBuilding = nullptr;
    }
}

static HTEXTURE s_picture;
static ArgumentEntry s_pictureNumber("picture");

static void CheckNumbers() {
    if (const uint32_t number = strtoul(Option("picture", "0"), nullptr, 10)) {
        CStatus status;
        s_picture = TextureCreate(FileKey(number), CGxTexFlags(GxTex_Linear, 0, 0, 0, 0, 0, 1), &status, 0);
        Check(s_picture && status.IsEmpty(), "the picture %u is there", number);
    }

    // Null is no model; most callers use what an empty name gives without a look.
    CM2Model* const cube = World::s_m2Scene->CreateModel("", 0);
    Check(cube && strstr(cube->m_shared->m_fileName, "errorcube") && !World::s_m2Scene->CreateModel(static_cast<const char*>(nullptr), 0), "an empty name is the cube of errors");

    if (cube) {
        cube->Release();
    }

    if (StorageFiles::IsOpen()) {
        AskOldFiles();
    }

    uint32_t texture = 0, model = 0;

    for (uint32_t number = 100000; number < 6000000 && (!texture || !model); number++) {
        const char* const name = ArchiveNames::Find(number);
        const char* const ending = name ? strrchr(name, '.') : nullptr;
        uint32_t* const found = !ending ? nullptr : !texture && !_stricmp(ending, ".blp") ? &texture : !model && !_stricmp(ending, ".m2") ? &model : nullptr;

        // With a storage the name has to lead to the same file.
        if (found && SFile::FileExists(FileKey(number)) && SFile::FileExists(name) && (!StorageFiles::IsOpen() || SFile::Identify(name).number == number)) {
            *found = number;
        }
    }

    Trace("the texture %u, %s; the model %u, %s", texture, texture ? ArchiveNames::Find(texture) : "none", model, model ? ArchiveNames::Find(model) : "none");
    Check(texture && model, "the data has a texture and a model with a number and a name");

    if (texture) {
        CheckNumber("Texture", texture, ArchiveNames::Find(texture), [](CScriptRegion* a, CScriptRegion* b) { return static_cast<CSimpleTexture*>(a)->m_texture == static_cast<CSimpleTexture*>(b)->m_texture; });
    }

    if (model) {
        CheckNumber("Model", model, ArchiveNames::Find(model), [](CScriptRegion* a, CScriptRegion* b) { return static_cast<CSimpleModel*>(a)->m_model->m_shared == static_cast<CSimpleModel*>(b)->m_model->m_shared; });
    }

    RunLua("local texture = UIParent:CreateTexture() texture:SetTexture(1) SW_TOLD = tostring(texture:GetTexture()) .. ' ' .. tostring(texture:SetTexture(4294967290)) .. ' ' .. tostring(texture:GetTexture()) texture:Hide()");
    Check(Global("SW_TOLD") == "SolidTexture nil SolidTexture", "1 is a colour, a number that is no file changes nothing: %s", Global("SW_TOLD").c_str());
}

static void SceneFileNumbers(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    script.When("the login screens are there", AtLogin, 120000);
    StepsEnterWorld(script);
    script.After(1000, "files by their number", CheckNumbers);
    script.When("the picture of the command line is read", [] { return !s_picture || TextureIsLoaded(s_picture); }, 10000, [] {
        if (s_picture) {
            uint32_t width = 0, height = 0;
            Check(!TextureIsUnreadable(s_picture) && TextureGetDimensions(s_picture, &width, &height, 0) && width && height, "it is a picture of %u by %u", width, height);
        }
    });
    script.When("the old model is read", [] { return !s_oldModel || s_oldModel->IsLoaded(0, 0); }, 10000, CheckOldFiles);
    StepsLogout(script);
    StepsQuit(script);
}

static SceneEntry s_fileNumbers("file-numbers", "textures and models a script shows by the number of their file and by its name, and what it is told", SceneFileNumbers);

// Scene "addon-source": an extension answers for two addons, one of the archives of the client, which it loads itself with the
// files of the client, and one of the player. It wants --addon tools/scripted-world/addon/ScriptedWorldFiles.

static const char* const s_ownNames[] = { "Blizzard_MacroUI", "ScriptedWorldFiles" };
static int s_owned[2];
static int s_ownState = EXT_ADDON_NOT_LOADED;
static std::string s_ownLoad;

static int Owns(const char* name) {
    for (size_t i = 0; i < 2; i++) {
        if (!_stricmp(name, s_ownNames[i])) {
            s_owned[i]++;
            return 1;
        }
    }

    return 0;
}

static int OwnState(const char* name) {
    return _stricmp(name, s_ownNames[0]) ? EXT_ADDON_UNKNOWN : s_ownState;
}

static int LoadOwn(const char* name) {
    s_ownState = EXT_ADDON_LOADING;
    s_ownLoad += Load(name, { "Interface\\AddOns\\Blizzard_MacroUI\\Blizzard_MacroUI.xml" }) + ";";
    s_ownState = EXT_ADDON_LOADED;
    return 1;
}

static const char* OwnMetadata(const char* name, const char* key) {
    return !_stricmp(name, s_ownNames[0]) && !strcmp(key, "Title") ? "Macros" : nullptr;
}

static void GiveSource() {
    const ext_addon_source source = { sizeof(source), 0, Owns, OwnState, nullptr, LoadOwn, OwnMetadata };
    Check(ExtensionTables::g_addons.set_source(&source) == 1, "the source is taken");
    Check(s_api.register_function("ScriptedWorld_Load", ScriptLoad, nullptr) == 1, "the function of the extension is taken");
}

static void CheckSource() {
    Check(s_owned[0] > 0 && s_owned[1] > 0, "asked for the folder of an archive and for the one of the disk: %d, %d", s_owned[0], s_owned[1]);
    RunLua("SW_STATE = '' for i = 1, GetNumAddOns() do SW_STATE = SW_STATE .. (GetAddOnInfo(i)) .. ' ' end");
    Check(Global("SW_STATE").find("ScriptedWorldFiles") == std::string::npos && Global("ScriptedWorldFiles_Loaded") == "(nil)", "the addon of the player is not in the list, nor loaded: %s", Global("SW_STATE").c_str());
    RunLua("local name, title, notes, enabled, loadable, reason, safe = GetAddOnInfo('Blizzard_MacroUI') local loading, loaded = IsAddOnLoaded('Blizzard_MacroUI') "
           "SW_STATE = strjoin(' ', name, title, tostring(notes), tostring(enabled), tostring(loadable), tostring(reason), tostring(loading), tostring(loaded), tostring(MacroFrame))");
    Check(Global("SW_STATE") == "Blizzard_MacroUI Macros nil 1 1 nil nil nil nil", "what the scripts read of the other: %s", Global("SW_STATE").c_str());
    // An addon of the player asks for it, then for a file.
    FrameScript_Execute("SW_ANSWER = tostring((LoadAddOn('Blizzard_MacroUI'))) .. ' ' .. ScriptedWorld_Load(nil, 'Interface\\\\AddOns\\\\Blizzard_MacroUI\\\\Blizzard_MacroUI.lua')", "scene", "SomeAddon");
    Check(Global("SW_ANSWER") == "1 refused" && s_ownLoad == "0 of 1 failed;", "loaded for it, and the file refused: %s, %s", Global("SW_ANSWER").c_str(), s_ownLoad.c_str());
    RunLua("local loading, loaded = IsAddOnLoaded('Blizzard_MacroUI') SW_STATE = strjoin(' ', tostring(loading), tostring(loaded), tostring(issecurevariable('MacroFrame')), tostring(issecurevariable('MacroFrame_Show')), type(MacroFrame))");
    Check(Global("SW_STATE") == "1 1 1 1 table", "it is there, without a taint: %s", Global("SW_STATE").c_str());
    RunLua("ShowMacroFrame() SW_STATE = tostring(MacroFrame:IsVisible()) HideUIPanel(MacroFrame)");
    Check(Global("SW_STATE") == "1" && s_ownLoad == "0 of 1 failed;", "its window opens as the client opens it: %s", Global("SW_STATE").c_str());
}

static void SceneAddonSource(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    script.When("the login screens are there: an extension comes", AtLogin, 120000, GiveSource);
    StepsEnterWorld(script);
    script.After(1000, "the addons of the source", CheckSource);
    StepsLogout(script);
    script.After(500, "at the login screens", [] { ExtensionTables::g_addons.set_source(nullptr); });
    StepsQuit(script);
}

static SceneEntry s_addonSource("addon-source", "addons an extension answers for: left out of the list, read by the scripts, loaded for an addon of the player", SceneAddonSource);
