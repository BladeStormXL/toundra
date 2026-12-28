// The table "addons": the list of the client with and without a source of addons, what it answers for a name it does not hold, and
// the files an extension loads for an addon that is asked for. The addons of the player are loose files of the test, those of the
// source are in a folder opened as an archive.
#include <windows.h>
#include <cstring>
#include <functional>
#include <iterator>
#include <map>
#include <string>
#include <thread>
#include <vector>
#include "engine/base/CDataStore.h"
#include "engine/base/Status.h"
#include "engine/blizzard-core/files/SFile2-Core.h"
#include "engine/ui/frames/CSimpleTop.h"
#include "engine/ui/frames/SimpleFrameScript.h"
#include "engine/ui/script/FrameScript.h"
#include "engine/ui/xml/FrameXML.h"
#include "game/ecs/Ecs.h"
#include "game/ui/addons/AddOns.h"
#include "game/ui/framework/AddOns.h"
#include "game/ui/framework/Types.h"
#include "engine/storm/storm.h"
#include "tools/ext-tables-test/Checks.h"
#include "tools/ext-tables-test/Scripts.h"
#include "tools/ext-tables-test/SilentDevice.h"

using ExtensionTables::Taint;
using ExtensionTables::TaintNow;

static const ext_interface_api& s_interface = ExtensionTables::g_interface;
static const ext_lua_api& s_lua = ExtensionTables::g_lua;
static const ext_addons_api& s_addons = ExtensionTables::g_addons;

static bool Says(const std::string& found, const std::string& expected) {
    if (found != expected) {
        printf("    found \"%s\", expected \"%s\"\n", found.c_str(), expected.c_str());
    }

    return found == expected;
}

// ---- The files

static void Put(const std::string& path, const std::string& text) {
    for (size_t at = path.find('\\'); at != std::string::npos; at = path.find('\\', at + 1)) {
        CreateDirectoryA(path.substr(0, at).c_str(), nullptr);
    }

    WriteFile(path, text.c_str());
}

/// An addon of the player: its table of contents, and one script that says whose taint it runs with.
static void PutAddon(const std::string& name, const std::string& lines, const std::string& script = "") {
    const std::string path = "Interface\\AddOns\\" + name + "\\" + name;
    Put(path + ".toc", "## Interface: 30300\n## Title: The " + name + "\n" + lines + name + ".lua\n");
    Put(path + ".lua", "Ran('" + name + "') " + script);
}

/// A script of the source, in the archive.
static void PutOwn(const std::string& name, const std::string& script = "") {
    Put("addons.MPQ\\Interface\\AddOns\\" + name + "\\" + name + ".lua", "Ran('" + name + "') " + script);
}

static void MakeFiles() {
    PutAddon("PlayerAlone", "## Secure: 1\n");
    PutAddon("PlayerNeeds", "## Dependencies: Own_Base\n");
    PutAddon("PlayerLost", "## Dependencies: Own_Nobody\n");
    PutAddon("PlayerWants", "## OptionalDeps: Own_Late, Own_Nobody\n");
    PutAddon("PlayerManaged", "## LoadManagers: Own_Manager\n");
    PutAddon("PlayerWaits", "## LoadOnDemand: 1\n## Dependencies: Own_Circle\n");
    PutAddon("Own_Listed", "## Secure: 1\n");
    PutOwn("Own_Base");
    PutOwn("Own_Late");
    PutOwn("Own_Manager");
    PutOwn("Own_Listed");
    PutOwn("Own_Circle", "CIRCLE = LoadAddOn('PlayerWaits') OTHER_CASE = LoadAddOn('OWN_circle')");
    PutOwn("Own_Asks", "IN_FILE = LoadFiles() function LeftBehind() return LoadFiles() end if Hooked then Hooked() end");
}

// ---- The source

static std::map<std::string, int> s_states; // the addons of the source
static std::map<std::string, uint32_t> s_reasons;
static std::string s_asked; // the names `owns` and `load` were asked about
static std::function<void()> s_inLoad;
static std::function<void()> s_inQuestion;

static int LoadFile(const char* name) {
    const std::string file = std::string("Interface\\AddOns\\") + name + "\\" + name + ".lua";
    const char* files[] = { file.c_str() };
    uint32_t failed = 7;
    const Taint found = TaintNow();
    const int answer = s_interface.load_files(files, 1, name, &failed);
    const Taint left = TaintNow();
    CHECK(failed == (answer ? 0 : 7) && SameTaint(found, left) && found.mayLoad == left.mayLoad);
    return answer;
}

static int Owns(const char* name) {
    s_asked += std::string(name) + " ";
    return !strcmp(name, "Own_Listed");
}

static int State(const char* name) {
    if (s_inQuestion) {
        s_inQuestion();
    }

    const auto found = s_states.find(name);
    return found == s_states.end() ? EXT_ADDON_UNKNOWN : found->second;
}

static int Loadable(const char* name, int demandLoad, uint32_t* reason, uint32_t* dependencyReason) {
    CHECK(!*reason && !*dependencyReason);

    if (s_inQuestion) {
        s_inQuestion();
    }

    const uint32_t found = s_reasons.contains(name) ? s_reasons[name] : 0;

    if (found == EXT_ADDON_DEMAND_LOADED && demandLoad) {
        return 1;
    }

    // A hundred more: the reason of one it needs.
    *(found >= 100 ? dependencyReason : reason) = found % 100;
    return !found;
}

static int Load(const char* name) {
    s_asked += std::string("+") + name + " ";

    if (s_inLoad) {
        s_inLoad();
    }

    // Own_Circle does not say that it loads.
    if (strcmp(name, "Own_Circle")) {
        s_states[name] = EXT_ADDON_LOADING;
    }

    const int answer = LoadFile(name);
    s_states[name] = answer ? EXT_ADDON_LOADED : EXT_ADDON_NOT_LOADED;
    return answer;
}

static const char* Metadata(const char* name, const char* key) {
    static std::string s_text;

    if (s_inQuestion) {
        s_inQuestion();
    }

    s_text = std::string(key) + " of " + name;
    return s_states.contains(name) && strcmp(key, "Notes") ? s_text.c_str() : nullptr;
}

static const ext_addon_source s_source = { sizeof(ext_addon_source), 0, Owns, State, Loadable, Load, Metadata };

static void ResetSource() {
    s_states = { { "Own_Base", 1 }, { "Own_Late", 1 }, { "Own_Manager", 1 }, { "Own_Circle", 1 }, { "Own_Listed", 1 }, { "Own_Asks", 1 } };
    s_reasons.clear();
    s_asked.clear();
    s_inLoad = nullptr;
    s_inQuestion = nullptr;
}

// ---- The scripts

/// The files that ran, each with the taint it ran with.
static std::string s_ran;

/// Ran(name): at the start of each file. Not a global of the scripts, which one of them would taint for the next.
static int ScriptRan(lua_State* L) {
    s_ran += std::string(lua_tostring(L, 1)) + "=" + (lua_tainted ? lua_tainted : "none") + " ";
    return 0;
}

/// LoadAddOn(name): as the function of the game; 1, or nil and why.
static int ScriptLoadAddOn(lua_State* L) {
    CStatus status;
    const char* name = lua_tostring(L, 1);

    if (LoadAddOn(name, true, &status)) {
        lua_pushnumber(L, 1.0);
        return 1;
    }

    UIADDON_LOADABLE_REASON reason = UIADDON_LOADABLE;
    UIADDON_LOADABLE_REASON dependencyReason = UIADDON_LOADABLE;
    char token[128] = "UNKNOWN_ERROR";

    if (!IsAddOnLoadable(name, true, reason, dependencyReason, nullptr) && (reason || dependencyReason)) {
        AddOnUnloadableToken(reason, dependencyReason, token, sizeof(token));
    }

    lua_pushnil(L);
    lua_pushstring(L, token);
    return 2;
}

/// What the loads the extension asked for inside `load` were answered, in their order.
static std::string s_answers;

static void Ask() {
    s_answers += std::to_string(LoadFile("Own_Late"));
}

/// LoadFiles(): a function of the extension that loads a file.
static int HostLoadFiles(void* state, void*) {
    s_lua.push_number(state, LoadFile("Own_Late"));
    return 1;
}

static int HostRaise(void* state, void*) {
    return luaL_error(static_cast<lua_State*>(state), "left");
}

namespace {
/// Metadata(name, key): as the function of the game.
static int ScriptMetadata(lua_State* L) {
    PushAddOnMetadata(L, lua_tostring(L, 1), lua_tostring(L, 2));
    return 1;
}

struct Game {
    CSimpleTop* top;

    Game() {
        this->top = new (__FILE__, __LINE__) CSimpleTop();
        FrameScript_Flush();
        RegisterSimpleFrameScriptMethods();
        FrameXML_FreeHashNodes();
        static const char* s_events[SCRIPT_EVENT_ADDON_LOADED + 1];
        s_events[SCRIPT_EVENT_ADDON_LOADED] = "ADDON_LOADED";
        FrameScript_CreateEvents(s_events, static_cast<uint32_t>(std::size(s_events)));
        FrameScript_RegisterFunction("ClientTaint", ClientTaint);
        FrameScript_RegisterFunction("LoadAddOn", ScriptLoadAddOn);
        FrameScript_RegisterFunction("Ran", ScriptRan);
        FrameScript_RegisterFunction("Metadata", ScriptMetadata);
        FrameScript_RegisterFunction("GcCount", ClientGcCount);
        s_ran.clear();
        Run("EVENTS, ERRS, ERR = '', 0, '' seterrorhandler(function(message) ERR = ERR .. message .. ';' ERRS = ERRS + 1 end)"
            " FRAME = CreateFrame('Frame') FRAME:RegisterEvent('ADDON_LOADED') FRAME:SetScript('OnEvent', function(self, event, name) EVENTS = EVENTS .. tostring(name) .. ' ' end)");
        ExtensionTables::GameOpened();
    }

    ~Game() {
        ExtensionTables::GameClosing();
        UnloadAddOns();
        delete this->top;
        UnregisterSimpleFrameScriptMethods();
        FrameXML_FreeHashNodes();
    }
};
}

// ---- The list

/// The addons a request names, and all its bytes.
static std::string Request(std::vector<uint8_t>& bytes) {
    CDataStore msg;
    GetAddOnInfoRequest(&msg);
    msg.Finalize();
    void* data = nullptr;
    const uint32_t size = msg.m_size;
    msg.GetDataInSitu(data, size);
    bytes.assign(static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);

    uint32_t whole = 0;
    memcpy(&whole, bytes.data(), sizeof(whole));
    std::vector<uint8_t> plain(whole);
    CHECK(!zlib_uncompress(plain.data(), &whole, bytes.data() + sizeof(whole), size - sizeof(whole)) && whole == plain.size());
    CDataStore info;
    info.PutData(plain.data(), whole);
    info.Finalize();
    uint32_t count = 0;
    info.Get(count);
    std::string names;

    for (uint32_t i = 0; i < count; i++) {
        char name[260];
        uint8_t hasKey;
        uint32_t key;
        uint32_t url;
        info.GetString(name, sizeof(name));
        info.Get(hasKey);
        info.Get(key);
        info.Get(url);
        names += std::string(name) + " ";
    }

    uint32_t banned = 0;
    info.Get(banned);
    CHECK(info.IsRead());
    return names;
}

/// The server answers for each addon of the request; the names of the list as the scripts have it.
static std::string Answer(int count) {
    CDataStore msg;

    for (int i = 0; i < count; i++) {
        msg.Put(static_cast<uint8_t>(ADDON_INFO_STATE_ALLOWED));
        msg.Put(static_cast<uint8_t>(0));
        msg.Put(static_cast<uint8_t>(0));
    }

    msg.Put(static_cast<uint32_t>(0));
    msg.Finalize();
    SetAddOnInfoRequest(&msg);
    CHECK(msg.IsRead());
    std::string names;

    for (uint32_t i = 0; i < GetNumAddOns(); i++) {
        names += std::string(GetAddOnByIndex(i)) + " ";
    }

    return names;
}

static const char* const s_players = "PlayerAlone PlayerLost PlayerManaged PlayerNeeds PlayerWaits PlayerWants ";

static void ListCases() {
    Case("addons: the list, the request to the server and its answer, with a source and without");
    std::vector<uint8_t> before;
    std::vector<uint8_t> bytes;
    CHECK(!ExtensionTables::g_addonSource);
    InitializeAddOns("ACCOUNT");
    CHECK(Says(Request(before), "Own_Listed PlayerAlone "));
    CHECK(Says(Answer(2), std::string("Own_Listed ") + s_players) && s_asked.empty());

    // Given once the list is there: it does not change, and the client answers for the name.
    ResetSource();
    CHECK(s_addons.set_source(&s_source) == 1 && ExtensionTables::g_addonSource);
    CHECK(Says(Request(bytes), "Own_Listed PlayerAlone ") && bytes == before && Says(GetAddOnTitle("Own_Listed"), "The Own_Listed") && s_asked.empty());
    s_states["Own_Listed"] = EXT_ADDON_LOADED;
    CHECK(!IsAddOnLoaded("Own_Listed") && !IsAddOnLoading("Own_Listed") && GetNumAddOns() == 7);

    // At the next login it is left out, everywhere.
    ResetSource();
    InitializeAddOns("ACCOUNT");
    CHECK(s_asked.find("Own_Listed ") != std::string::npos && s_asked.find("PlayerAlone ") != std::string::npos);
    CHECK(Says(Request(bytes), "PlayerAlone ") && bytes != before);
    CHECK(Says(Answer(1), s_players) && !GetAddOnName("Own_Listed") && !GetAddOnTitle("Own_Listed"));

    // A source that takes nothing, one without functions, and none again: all as at first.
    ext_addon_source nothing = s_source;
    nothing.owns = [](const char*) { return 0; };
    ext_addon_source empty = { sizeof(empty), 0, nullptr, nullptr, nullptr, nullptr, nullptr };

    for (const ext_addon_source* source : { &nothing, &empty, static_cast<ext_addon_source*>(nullptr) }) {
        CHECK(s_addons.set_source(source) == 1 && ExtensionTables::g_addonSource == (source != nullptr));
        InitializeAddOns("ACCOUNT");
        CHECK(Says(Request(bytes), "Own_Listed PlayerAlone ") && bytes == before && Says(Answer(2), std::string("Own_Listed ") + s_players));
    }

    ext_addon_source small = s_source;
    small.struct_size = 40;
    CHECK(!s_addons.set_source(&small) && !ExtensionTables::g_addonSource);
    std::thread([] { CHECK(!s_addons.set_source(&s_source)); }).join();
    CHECK(!ExtensionTables::g_addonSource && s_addons.set_source(&s_source) == 1);
    InitializeAddOns("ACCOUNT");
    Answer(1);
}

// ---- What is read of a name

/// Loadable or not, and the reasons as the scripts get them.
static std::string Reasons(const char* name, bool demandLoad = true) {
    UIADDON_LOADABLE_REASON reason = UIADDON_LOADABLE;
    UIADDON_LOADABLE_REASON dependencyReason = UIADDON_LOADABLE;
    std::string text = IsAddOnLoadable(name, demandLoad, reason, dependencyReason, nullptr) ? "1" : "0";
    char token[128];
    return reason || dependencyReason ? text + " " + AddOnUnloadableToken(reason, dependencyReason, token, sizeof(token)) : text;
}

static void ReadCases() {
    Case("addons: what is read of a name that is not in the list");
    Game game;
    ResetSource();
    CHECK(Reasons("Own_Base") == "1" && Reasons("Own_Nobody") == "0 MISSING" && Reasons("PlayerNeeds") == "1" && Reasons("PlayerLost") == "0 DEP_MISSING");
    CHECK(!IsAddOnLoaded("Own_Base") && !IsAddOnLoading("Own_Base") && GetAddOnEnableState("Own_Base", nullptr, true) && !GetAddOnEnableState("Own_Nobody", nullptr, true));
    s_reasons = { { "Own_Base", EXT_ADDON_DISABLED }, { "Own_Late", 100 + EXT_ADDON_BANNED }, { "Own_Manager", 4000 }, { "Own_Circle", EXT_ADDON_DEMAND_LOADED }, { "Own_Listed", 55 } };
    CHECK(Says(Reasons("Own_Base"), "0 DISABLED") && Says(Reasons("PlayerNeeds"), "0 DEP_DISABLED") && !GetAddOnEnableState("Own_Base", nullptr, true));
    CHECK(Says(Reasons("Own_Late"), "0 DEP_BANNED") && Says(Reasons("Own_Circle"), "1") && Says(Reasons("Own_Circle", false), "0 DEMAND_LOADED"));
    // Refused without a reason, which 4000 gives here, and for one the client does not know.
    CHECK(Says(Reasons("Own_Manager"), "0 MISSING") && Says(Reasons("Own_Listed"), "0 MISSING"));
    s_reasons.erase("Own_Listed");
    Run("NONE, WHY = LoadAddOn('Own_Base')");
    CHECK(Says(String("WHY"), "DISABLED") && s_asked.empty());
    s_states["Own_Base"] = EXT_ADDON_LOADING;
    CHECK(IsAddOnLoading("Own_Base") && !IsAddOnLoaded("Own_Base") && Reasons("PlayerNeeds") == "1");
    s_states["Own_Base"] = EXT_ADDON_LOADED;
    CHECK(IsAddOnLoading("Own_Base") && IsAddOnLoaded("Own_Base"));
    s_states["Own_Base"] = 9;
    CHECK(!IsAddOnLoading("Own_Base") && Reasons("Own_Base") == "0 MISSING");

    Run("TEXTS = strjoin(';', Metadata('Own_Late', 'X-Any'), tostring(Metadata('Own_Late', 'Notes')), tostring(Metadata('Own_Nobody', 'Title')), Metadata('PlayerAlone', 'Title'), tostring(Metadata('PlayerAlone', 'X-Any')))");
    CHECK(Says(String("TEXTS"), "X-Any of Own_Late;nil;nil;The PlayerAlone;nil"));

    // A finalizer is due at the push, and asks for a longer text: it runs after it. No memory for the text: nil.
    lua_State* L = FrameScript_GetContext();
    Armed("the text of an addon of a source", "GcCount() Metadata('Own_Late', 'X-' .. string.rep('long', 1000))", [L] {
        PushAddOnMetadata(L, "Own_Late", "X-A text that is not short");
        CHECK(Says(lua_tostring(L, -1), "X-A text that is not short of Own_Late"));
        lua_settop(L, -2);
    });
    const int top = lua_gettop(L);
    MemoryOut();
    PushAddOnMetadata(L, "Own_Late", "X-Never asked for before");
    MemoryBack();
    CHECK(lua_gettop(L) == top + 1 && lua_type(L, -1) == LUA_TNIL);
    lua_settop(L, top);

    // A function that raises: told in the log, the answer 0, all as found.
    ClearLog();
    s_inQuestion = [] { luaL_error(FrameScript_GetContext(), "in a question"); };
    const Taint found = TaintNow();
    CHECK(!IsAddOnLoaded("Own_Late"));
    PushAddOnMetadata(L, "Own_Late", "Title");
    CHECK(lua_type(L, -1) == LUA_TNIL);
    lua_settop(L, top);
    CHECK(SameTaint(found, TaintNow()) && Logged("a script error left the function of state: in a question") == 1);
    s_inQuestion = nullptr;

    // Without `state`, `loadable` is enough; with neither, no name is known.
    ext_addon_source part = s_source;
    part.state = nullptr;
    s_addons.set_source(&part);
    CHECK(Reasons("Own_Late") == "0 DEP_BANNED" && Reasons("Own_Listed") == "1" && !IsAddOnLoading("Own_Listed"));
    part.loadable = nullptr;
    s_addons.set_source(&part);
    CHECK(Reasons("Own_Listed") == "0 MISSING");
    s_addons.set_source(&s_source);
}

// ---- Loads

static void LoadCases() {
    Case("addons: an addon of the player that needs one, wants one, is managed by one, and a circle");
    CStatus status;
    {
        Game game;
        ResetSource();
        // Before the source has loaded any: as when the interface begins.
        LoadAddOns(&status);
        CHECK(Says(s_asked, "+Own_Manager +Own_Base +Own_Late "));
        const std::string ran = s_ran;

        for (const char* part : { "Own_Base=none PlayerNeeds=PlayerNeeds ", "Own_Late=none PlayerWants=PlayerWants ", "Own_Manager=none ", "PlayerAlone=PlayerAlone " }) {
            CHECK(ran.find(part) != std::string::npos);
        }

        // The one that is managed waits for its manager to load it, and nothing is signalled for those of the source.
        CHECK(ran.find("PlayerManaged") == std::string::npos && ran.find("PlayerLost") == std::string::npos && ran.find("PlayerWaits") == std::string::npos);
        CHECK(String("EVENTS").find("PlayerNeeds") != std::string::npos && String("EVENTS").find("Own_") == std::string::npos && Number("ERRS") == 0);
        CHECK(IsAddOnLoaded("Own_Base") && IsAddOnLoaded("PlayerNeeds"));

        // Loaded already: nobody is asked to load it again.
        s_asked.clear();
        Run("AGAIN = LoadAddOn('Own_Base')", "AddonA");
        CHECK(Number("AGAIN") == 1 && s_asked.empty());

        // It needs an addon that is in the middle of its load, and does not say so itself; asked for in other letters too.
        s_ran.clear();
        Run("ROUND = LoadAddOn('Own_Circle')", "AddonA");
        CHECK(Number("ROUND") == 1 && Number("CIRCLE") == 1 && Number("OTHER_CASE") == 1 && Says(s_asked, "+Own_Circle ") && Says(s_ran, "Own_Circle=none PlayerWaits=PlayerWaits "));
    }
    {
        // In the middle of its load it counts as loaded once the source says so, and as loading for all else it says.
        Game game;
        ResetSource();
        static std::string s_seen;
        s_inLoad = [] {
            for (const int state : { EXT_ADDON_NOT_LOADED, EXT_ADDON_UNKNOWN, 9, EXT_ADDON_LOADING, EXT_ADDON_LOADED }) {
                s_states["Own_Late"] = state;
                s_seen += IsAddOnLoaded("Own_Late") ? "loaded " : IsAddOnLoading("Own_Late") ? "loading " : "neither ";
            }
        };
        Run("LATE = LoadAddOn('Own_Late')", "AddonA");
        CHECK(Number("LATE") == 1 && Says(s_seen, "loading loading loading loading loaded ") && Says(s_asked, "+Own_Late "));
        // A question that raises is no answer, and the load goes on.
        ResetSource();
        s_seen.clear();
        s_inLoad = [] {
            s_inQuestion = [] { luaL_error(FrameScript_GetContext(), "in a question"); };
            s_seen = IsAddOnLoading("Own_Late") && !IsAddOnLoaded("Own_Late") ? "loading" : "wrong";
            s_inQuestion = nullptr;
        };
        CHECK(ExtensionTables::LoadAddon("Own_Late") && s_seen == "loading");
        // It asks the client about the same name, in other letters, and is not called again: loading inside the load, else not loaded.
        static int s_calls;
        static const auto ask = [] {
            if (++s_calls < 10) {
                s_seen += IsAddOnLoaded("OWN_LATE") ? "loaded " : IsAddOnLoading("OWN_LATE") ? "loading " : "neither ";
            }
        };
        ResetSource();
        s_seen.clear();
        s_calls = 0;
        s_inLoad = [] {
            s_inQuestion = ask;
            IsAddOnLoaded("Own_Late");
            s_inQuestion = nullptr;
        };
        CHECK(ExtensionTables::LoadAddon("Own_Late") && Says(s_seen, "loading ") && s_calls == 1);
        ResetSource();
        s_seen.clear();
        s_calls = 0;
        s_inQuestion = ask;
        // It is asked again the next time.
        CHECK(!IsAddOnLoaded("Own_Late") && !IsAddOnLoaded("Own_Late") && Says(s_seen, "neither neither ") && s_calls == 2);
        s_inQuestion = nullptr;
        // Without `state` nothing says that it is loaded.
        ext_addon_source part = s_source;
        part.state = nullptr;
        s_addons.set_source(&part);
        s_inLoad = [] { s_seen = IsAddOnLoading("Own_Late") && !IsAddOnLoaded("Own_Late") ? "loading still" : "wrong"; };
        CHECK(ExtensionTables::LoadAddon("Own_Late") && s_seen == "loading still" && !IsAddOnLoading("Own_Late"));
        s_inLoad = nullptr;
        s_addons.set_source(&s_source);
    }
    {
        // The one it needs does not load, and then is not loadable.
        Game game;
        ResetSource();
        s_states["Own_Base"] = EXT_ADDON_NOT_LOADED;
        ext_addon_source part = s_source;
        part.load = nullptr;
        s_addons.set_source(&part);
        Run("NONE, WHY = LoadAddOn('PlayerNeeds')");
        CHECK(String("WHY") == "UNKNOWN_ERROR" && !IsAddOnLoading("PlayerNeeds") && s_ran.empty());
        s_addons.set_source(&s_source);
        s_states.erase("Own_Base");
        Run("NONE, WHY = LoadAddOn('PlayerNeeds')");
        CHECK(Says(String("WHY"), "DEP_MISSING") && s_asked.empty());
    }
}

/// The addon AddonA, or the client without it, has Own_Asks loaded; what the calls of `inside` were answered.
static std::string AskInside(const char* taint, const std::function<void()>& inside) {
    ResetSource();
    s_answers.clear();
    s_inLoad = inside;
    s_ran.clear();
    Run("LOADED = LoadAddOn('Own_Asks') AFTER = ClientTaint()", taint);
    s_inLoad = nullptr;
    CHECK(!TaintNow().isAside && !TaintNow().mayLoad && Says(String("AFTER"), taint ? taint : "none"));
    return s_answers;
}

static void Signal() {
    lua_State* L = FrameScript_GetContext();
    const int top = lua_gettop(L);
    lua_pushstring(L, "ADDON_LOADED");
    s_interface.signal_event(L, static_cast<uint32_t>(s_interface.event_index("ADDON_LOADED", -1)), 1);
    lua_settop(L, top);
}

static void SecureCases() {
    Case("addons: load_files inside `load`, and what asks from further inside or later");
    Game game;
    CHECK(s_interface.register_function("LoadFiles", HostLoadFiles, nullptr) == 1 && s_interface.register_function("HostRaise", HostRaise, nullptr) == 1);
    Run("LISTENER = CreateFrame('Frame') LISTENER:SetScript('OnEvent', function() HEARD = HEARD .. LoadFiles() end) LISTENER:RegisterEvent('ADDON_LOADED') function Kept() KEPT = LoadFiles() end TRAP = setmetatable({}, { __newindex = function() TRAPPED = LoadFiles() end })");
    Run("LISTENER2 = CreateFrame('Frame') LISTENER2:SetScript('OnEvent', function() HEARD2 = LoadFiles() end) LISTENER2:RegisterEvent('ADDON_LOADED') TRAP2 = setmetatable({}, { __newindex = function() TRAPPED2 = LoadFiles() end })", "AddonB");
    const uint64_t kept = KeepGlobal("Kept");
    s_interface.set_load([](uint32_t, int, const char*, const char*) { Ask(); });

    for (const char* taint : { static_cast<const char*>(nullptr), "AddonA", static_cast<const char*>(nullptr), "AddonA" }) {
        // What the client asks for by itself is as before; one more answer for each that an addon has asked for.
        const std::string clean = taint ? "0" : "1";
        CHECK(Says(AskInside(taint, Ask), "1") && Number("LOADED") == 1 && Says(s_ran, "Own_Late=none Own_Asks=none " + std::string(taint ? "" : "Own_Late=none ")));
        CHECK(Number("IN_FILE") == (taint ? 0 : 1));
        Run("SAFE = tostring(issecurevariable('LeftBehind')) .. tostring(issecurevariable('IN_FILE'))");
        CHECK(Says(String("SAFE"), "11"));

        // A function the file has left, once the load is over.
        Run("LEFT = LeftBehind()", taint);
        CHECK(Number("LEFT") == (taint ? 0 : 1));
        Run("LEFT = LoadFiles()", taint);
        CHECK(Number("LEFT") == (taint ? 0 : 1));

        // Each of these, and `load` itself again after it.
        CHECK(Says(AskInside(taint, [] { s_lua.as_own([](void*) { Ask(); }, nullptr); Ask(); }), clean + "1"));
        CHECK(Says(AskInside(taint, [] { s_lua.protect(s_lua.state(), 0, [](void*, void*) { Ask(); return 0; }, nullptr); Ask(); }), clean + "1"));
        CHECK(Says(AskInside(taint, [] { CHECK(s_lua.protect(s_lua.state(), 0, HostRaise, nullptr) == -1); s_lua.set_top(s_lua.state(), -2); Ask(); }), "1"));
        CHECK(Says(AskInside(taint, [] { ExtensionTables::InterfaceLoad(EXT_INTERFACE_ADDON, false, "Interface\\AddOns\\Any\\Any.toc", "Any"); Ask(); }), clean + "1"));
        // What it hands to "files" is part of its own call.
        CHECK(Says(AskInside(taint, [] {
            const auto ask = [](void* asked, const char*, int) { *static_cast<int*>(asked) += 1; if (*static_cast<int*>(asked) == 1) Ask(); };
            int asked = 0;
            CHECK(ExtensionTables::g_files.list("Interface\\AddOns", ask, &asked) == 1 && asked > 1);
            CHECK(ExtensionTables::g_files.read("Interface\\AddOns\\Own_Late\\Own_Late.lua", 0, 1000, [](void*, const void*, uint32_t) { Ask(); }, nullptr) == EXT_FILE_OK);
            Ask();
        }), "111"));
        CHECK(Says(AskInside(taint, [] { ExtensionTables::BeginFrame(); std::thread(Ask).join(); Ask(); }), "01"));

        Run("HEARD, HEARD2, KEPT = '', nil, nil");
        CHECK(Says(AskInside(taint, [] { Signal(); Ask(); }), "1") && Says(String("HEARD"), clean) && Number("HEARD2") == 0);
        CHECK(Says(AskInside(taint, [kept] { CHECK(s_lua.call_function(kept, nullptr, nullptr) == 1); Ask(); }), "1") && Number("KEPT") == (taint ? 0 : 1));

        // A field the extension writes into a table whose metatable runs a script.
        Run("TRAPPED, TRAPPED2 = nil, nil");
        CHECK(Says(AskInside(taint, [] {
            lua_State* L = FrameScript_GetContext();
            const int top = lua_gettop(L);

            for (const char* trap : { "TRAP", "TRAP2" }) {
                s_lua.get_global(L, trap);
                s_lua.push_number(L, 1);
                s_lua.set_field(L, top + 1, "field");
                lua_settop(L, top);
            }

            Ask();
        }), "1") && Number("TRAPPED") == (taint ? 0 : 1) && Number("TRAPPED2") == 0);

        // An addon asks from a coroutine.
        ResetSource();
        s_ran.clear();
        Run("coroutine.wrap(function() LOADED = LoadAddOn('Own_Asks') LEFT = LoadFiles() end)()", taint);
        CHECK(Number("LOADED") == 1 && Number("LEFT") == (taint ? 0 : 1) && s_ran.starts_with("Own_Asks=none "));

        // The other functions of a source have no such leave.
        ResetSource();
        s_answers.clear();
        s_inQuestion = Ask;
        Run("NONE = LoadAddOn('Own_Nobody')", taint);
        CHECK(!s_answers.empty() && s_answers.find(taint ? '1' : '0') == std::string::npos);
        s_inQuestion = nullptr;

        // An error leaves `load`: the answer is 0, and nothing stays open behind it.
        ClearLog();
        CHECK(Says(AskInside(taint, [] { Ask(); luaL_error(FrameScript_GetContext(), "out of the load"); }), "1") && Number("LOADED") == -12345 && Logged("a script error left the function of load: [string \"test\"]:1: out of the load") == 1);
        CHECK(!IsAddOnLoading("Own_Asks"));
        Run("LEFT = LoadFiles()", taint);
        CHECK(Number("LEFT") == (taint ? 0 : 1));
    }

    // A file of the source calls a function of an addon, which asks for a file, has another addon of the source loaded, and asks again.
    Run("function Hooked() IN_HOOK = LoadFiles() OTHER = LoadAddOn('Own_Base') IN_HOOK = IN_HOOK .. OTHER .. LoadFiles() .. ClientTaint() end", "AddonB");

    for (const char* taint : { static_cast<const char*>(nullptr), "AddonA" }) {
        // One answer for each of the two loads.
        CHECK(Says(AskInside(taint, Ask), "11") && Number("LOADED") == 1 && Says(String("IN_HOOK"), "010AddonB"));
        CHECK(s_ran.find("Own_Asks=none ") != std::string::npos && s_ran.find("Own_Base=none ") != std::string::npos);
    }

    CHECK(Number("ERRS") == 0);
    s_interface.set_load(nullptr);
    s_lua.drop_function(kept);
    s_interface.register_function("LoadFiles", nullptr, nullptr);
    s_interface.register_function("HostRaise", nullptr, nullptr);
}

static void ForgetCases(const std::wstring& folder) {
    Case("addons: the names go with the host, and a load after the game interface is refused");
    ExtensionTables::Publish();
    CHECK(Ecs::ExtensionHostLoadFile((folder + L"\\host_drawing.dll").c_str()));
    ResetSource();
    CHECK(s_addons.set_source(&s_source) == 1 && IsAddOnLoadOnDemand("PlayerWaits"));
    { Game game; }
    CStatus status;
    CHECK(!LoadAddOn("Own_Base", true, &status) && Says(s_asked, "+Own_Base "));
    Game game;
    CHECK(Reasons("PlayerNeeds") == "1");
    Ecs::ExtensionHostStop();
    CHECK(!ExtensionTables::g_addonSource && !s_addons.set_source(&s_source) && !ExtensionTables::g_addonSource);
    CHECK(Reasons("PlayerNeeds") == "0 DEP_MISSING" && !IsAddOnLoading("Own_Base") && !LoadAddOn("Own_Base", true, &status));
    Run("TEXT = tostring(Metadata('Own_Base', 'Title')) .. Metadata('PlayerAlone', 'Title')");
    CHECK(Says(String("TEXT"), "nilThe PlayerAlone"));
}

void AddonsCases(const std::wstring& folder) {
    CGxDevice* device = g_theGxDevicePtr;
    g_theGxDevicePtr = new SilentDevice();
    ExtensionTables::Publish();
    CHECK(s_addons.struct_size == 16);
    MakeFiles();
    SFile::RebuildHash();
    SArchive* archive = nullptr;
    CHECK(SFile::OpenArchive("addons.MPQ", 200, 0, &archive) && archive);
    FrameXML_RegisterDefault();

    ListCases();
    ReadCases();
    LoadCases();
    SecureCases();
    ForgetCases(folder);

    ShutdownAddOns();
    FrameXML_ClearFactories();
    SFile::CloseArchive(archive);
    g_theGxDevicePtr = device;
}
