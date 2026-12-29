// What an extension may do on the login screens: load files, have tooltips, know the frame under the mouse and the end of
// these screens; the files it loads in the game; and the files taken from the archives only. Both interfaces are made as
// the client makes them, with files of the test, on a graphics device that draws nothing. The game itself, with its addons
// and a fight, belongs to the scene "interface-files" of tools/scripted-world.
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <functional>
#include <iterator>
#include <string>
#include <thread>
#include <vector>
#include "engine/base/Status.h"
#include "engine/core/files/SFile2-Core.h"
#include "engine/core/mpq/SFile.h"
#include "engine/core/mpq/SFileArchives.h"
#include "engine/storm/crypto/MD5.h"
#include "engine/storm/storm.h"
#include "engine/ui/frames/CSimpleTop.h"
#include "engine/ui/frames/SimpleFrameScript.h"
#include "engine/ui/script/FrameScript.h"
#include "engine/ui/xml/FrameXML.h"
#include "engine/ui/xml/LoadListener.h"
#include "engine/base/CDataStore.h"
#include "game/ecs/Ecs.h"
#include "game/network/connection/NetClient.h"
#include "game/extensions/Amounts.h"
#include "game/ui/tooltips/Tooltip.h"
#include "third-party/lua-5.1/src/lstate.h"
#include "tools/ext-tables-test/Checks.h"
#include "tools/ext-tables-test/Scripts.h"
#include "tools/ext-tables-test/SilentDevice.h"

using ExtensionTables::Taint;
using ExtensionTables::TaintNow;
using ExtensionTables::TaintSet;

static const ext_interface_api& s_interface = ExtensionTables::g_interface;
static const ext_files_api& s_files = ExtensionTables::g_files;
static const ext_widgets_api& s_widgets = ExtensionTables::g_widgets;
static const ext_xml_api& s_xml = ExtensionTables::g_xml;

static const char* const s_toc = "Interface\\GlueXML\\GlueXML.toc";
static const char* const s_code = "Interface\\GlueXML\\Login.lua";
// A name with an accent, as the client writes it.
static const char* const s_accent = "Login\\\xC3\xA9t\xC3\xA9.txt";

// ---- The files

static void Put(const std::string& path, const std::string& text) {
    for (size_t at = path.find('\\'); at != std::string::npos; at = path.find('\\', at + 1)) {
        CreateDirectoryA(path.substr(0, at).c_str(), nullptr);
    }

    WriteFile(path, text.c_str());
}

/// A file in the folder that stands for an archive; closed and opened again, since the client reads its names once.
static void Packed(const std::string& name, const std::string& text) {
    Put("login.MPQ\\" + name, text);
}

static std::string Ui(const std::string& inner) {
    return "<Ui>" + inner + "</Ui>";
}

// ---- The functions of the extension

static std::function<void(uint32_t, int)> s_onLoad;
static std::function<void()> s_onClosing;
static std::function<void(uint64_t)> s_onSized;
static std::function<void(uint64_t)> s_onEnded;

static void OnLoad(uint32_t where, int after, const char*, const char*) {
    if (s_onLoad) {
        s_onLoad(where, after);
    }
}

static void OnClosing() {
    s_onClosing();
}

static void OnSized(uint64_t tooltip) {
    s_onSized(tooltip);
}

static void OnEnded(uint64_t widget) {
    s_onEnded(widget);
}

struct Loaded {
    int answer;
    uint32_t failed;

    bool operator==(const Loaded&) const = default;
};

/// Every load must leave the stack, the taint and both marks as it found them.
static Loaded Load(const std::vector<const char*>& files, const char* addon = nullptr) {
    lua_State* L = FrameScript_GetContext();
    int top = L ? lua_gettop(L) : 0;
    Taint taint = TaintNow();
    bool mark = LoadListener::g_archivesOnly;
    Loaded loaded = { 0, 77 };
    loaded.answer = s_interface.load_files(files.data(), static_cast<uint32_t>(files.size()), addon, &loaded.failed);
    bool archives = SFile::SetArchivesOnly(false);
    CHECK(!archives && LoadListener::g_archivesOnly == mark && SameTaint(TaintNow(), taint));
    CHECK(!L || L != FrameScript_GetContext() || lua_gettop(L) == top);
    return loaded;
}

/// LoadFiles(addon or nil, file...): what load_files answers, and how many failed.
static int ScriptLoad(lua_State* L) {
    std::vector<const char*> files;

    for (int i = 2; i <= lua_gettop(L); i++) {
        files.push_back(lua_tostring(L, i));
    }

    Loaded loaded = Load(files, lua_tostring(L, 1));
    lua_pushnumber(L, loaded.answer);
    lua_pushnumber(L, loaded.failed);
    return 2;
}

/// What the loads asked where the client has set the taint aside were answered, in their order.
static std::string s_answers;

static void AskAside(void*) {
    s_answers += std::to_string(Load({ "Interface\\FrameXML\\A.lua" }).answer);
}

static void AskTwiceAside(void* user) {
    ExtensionTables::g_lua.as_own(AskAside, user);
    AskAside(user);
}

/// AsideLoad(): inside as_own, inside another one in it, then once more in the first.
static int ScriptAsideLoad(lua_State*) {
    ExtensionTables::g_lua.as_own(AskTwiceAside, nullptr);
    return 0;
}

static uint64_t s_keptAsk;

/// AsideKept(): a function of the interface, called inside as_own.
static int ScriptAsideKept(lua_State*) {
    ExtensionTables::g_lua.as_own([](void*) { CHECK(ExtensionTables::g_lua.call_function(s_keptAsk, nullptr, nullptr) == 1); }, nullptr);
    return 0;
}

/// AsideProtect(): under `protect`, inside as_own.
static int ScriptAsideProtect(lua_State*) {
    ExtensionTables::g_lua.as_own([](void*) {
        CHECK(ExtensionTables::g_lua.protect(FrameScript_GetContext(), 0, [](void*, void*) { AskAside(nullptr); return 0; }, nullptr) == 0);
    }, nullptr);
    return 0;
}

static lua_State* s_raisesOn;

/// AsideRaise(kind): a script error leaves a place where the taint is set aside: as_own, or for 2 the function told of a message.
static int ScriptAsideRaise(void* state, void*) {
    lua_State* L = static_cast<lua_State*>(state);

    if (lua_tonumber(L, 1) == 1) {
        ExtensionTables::g_lua.as_own([](void* user) { luaL_error(static_cast<lua_State*>(user), "left"); }, L);
    }

    s_raisesOn = L;
    static CDataStore s_message;
    ExtensionTables::g_net.set_receive([](uint32_t, uint32_t, const uint8_t*, uint32_t) -> int { return luaL_error(s_raisesOn, "left"); });
    return NetClient::s_unknownMessageHandler(ExtensionTables::g_net.first_opcode(), 0, &s_message);
}

/// AsidePoor(): an event whose arguments the client has no memory for; AsideRich() gives the memory back.
static int ScriptAsidePoor(lua_State*) {
    constexpr int COUNT = 40;
    lua_State* L = FrameScript_GetContext();
    lua_checkstack(L, COUNT);
    lua_pushstring(L, "ADDON_LOADED");

    for (int i = 1; i < COUNT; i++) {
        lua_pushnumber(L, i);
    }

    const uint32_t event = static_cast<uint32_t>(s_interface.event_index("ADDON_LOADED", -1));
    MemoryOut();
    s_interface.signal_event(L, event, COUNT);
    return 0;
}

static int ScriptAsideRich(lua_State*) {
    MemoryBack();
    return 0;
}

/// AsidePlay(): the group GROUP, from its start.
static int ScriptAsidePlay(lua_State*) {
    CHECK(ExtensionTables::g_drawing.play_from(WidgetOfGlobal("GROUP"), 0.0f) == 1);
    return 0;
}

/// AsideRect(): the place of the frame SIZED, whose size has just changed.
static int ScriptAsideRect(lua_State*) {
    CHECK(s_widgets.rect(WidgetOfGlobal("SIZED"), nullptr, nullptr, nullptr, nullptr) == 1);
    return 0;
}

/// AsideSignal(): ADDON_LOADED, signalled by the extension.
static int ScriptAsideSignal(lua_State*) {
    lua_State* L = FrameScript_GetContext();
    int top = lua_gettop(L);
    lua_pushstring(L, "ADDON_LOADED");
    s_interface.signal_event(L, static_cast<uint32_t>(s_interface.event_index("ADDON_LOADED", -1)), 1);
    lua_settop(L, top);
    return 0;
}

/// AsideNotice(): the client is about to load an addon.
static int ScriptAsideNotice(lua_State*) {
    ExtensionTables::InterfaceLoad(EXT_INTERFACE_ADDON, false, "Interface\\AddOns\\Packed\\Packed.toc", "Packed");
    return 0;
}

static void PutAsideScripts() {
    FrameScript_RegisterFunction("AsideLoad", ScriptAsideLoad);
    FrameScript_RegisterFunction("AsideKept", ScriptAsideKept);
    FrameScript_RegisterFunction("AsideProtect", ScriptAsideProtect);
    FrameScript_RegisterFunction("AsideSignal", ScriptAsideSignal);
    FrameScript_RegisterFunction("AsideNotice", ScriptAsideNotice);
    FrameScript_RegisterFunction("AsidePoor", ScriptAsidePoor);
    FrameScript_RegisterFunction("AsideRich", ScriptAsideRich);
    FrameScript_RegisterFunction("AsidePlay", ScriptAsidePlay);
    FrameScript_RegisterFunction("AsideRect", ScriptAsideRect);
    Run("function AskKept() T_KEPT = strjoin(' ', LoadFiles(nil, 'Interface\\\\FrameXML\\\\A.lua')) end");
    s_keptAsk = KeepGlobal("AskKept");
}

static int ScriptCollector(lua_State* L) {
    lua_pushnumber(L, G(L)->GCthreshold != MAX_LUMEM);
    return 1;
}

static int ScriptExists(lua_State* L) {
    lua_pushnumber(L, SFile::FileExists(lua_tostring(L, 1)) != 0);
    return 1;
}

/// Leaves by a script error the place where the files of an addon are looked for as usual.
static int ScriptRaiseInPlace(lua_State* L) {
    LoadListener::AnyPlace anyPlace;
    return luaL_error(L, "left");
}

static void PutScripts() {
    FrameScript_RegisterFunction("RaiseInPlace", ScriptRaiseInPlace);
    FrameScript_RegisterFunction("LoadFiles", ScriptLoad);
    FrameScript_RegisterFunction("CollectorRuns", ScriptCollector);
    FrameScript_RegisterFunction("Exists", ScriptExists);
    FrameScript_RegisterFunction("ClientTaint", ClientTaint);
    Run("ERRS, ERR = 0, ''; seterrorhandler(function(message) ERR = ERR .. message .. ';' ERRS = ERRS + 1 end)");
}

/// The files of the interface of the test, as those of the client.
static void LoadToc() {
    MD5_CTX md5;
    MD5Init(&md5);
    CStatus status;
    CHECK(FrameXML_CreateFrames("Interface\\GlueXML\\Login.toc", nullptr, &md5, &status) == 1);
}

// ---- The login screens, begun and ended as CGlueMgr does

struct LoginScreens {
    CSimpleTop* top;

    LoginScreens() {
        this->top = new (__FILE__, __LINE__) CSimpleTop();
        FrameScript_Flush();
        RegisterSimpleFrameScriptMethods();
        ExtensionTables::LoginTooltipOpen();
        PutScripts();
        FrameXML_FreeHashNodes();
        ExtensionTables::InterfaceLoad(EXT_INTERFACE_GLUE, false, s_toc, nullptr);
        ExtensionTables::LoginOpened();
        LoadToc();
        ExtensionTables::InterfaceLoad(EXT_INTERFACE_GLUE, true, s_toc, nullptr);
    }

    ~LoginScreens() {
        ExtensionTables::LoginClosing();
        delete this->top;
        UnregisterSimpleFrameScriptMethods();
        ExtensionTables::LoginTooltipClose();
        FrameXML_FreeHashNodes();
    }
};

// ---- The game interface, begun and ended as CGGameUI does

static std::vector<float> s_progress;

static void OnProgress(float progress, void*) {
    s_progress.push_back(progress);
}

struct GameScreens {
    CSimpleTop* top;
    bool tellsItsEnd = true;

    GameScreens() {
        this->top = new (__FILE__, __LINE__) CSimpleTop();
        FrameScript_Flush();
        RegisterSimpleFrameScriptMethods();
        PutScripts();
        s_progress.clear();
        // One file of the interface, and one of an addon.
        FrameXML_RegisterLoadProgressCallback(OnProgress, nullptr, 2);
        FrameXML_FreeHashNodes();
        ExtensionTables::InterfaceLoad(EXT_INTERFACE_GAME, false, "Interface\\FrameXML\\FrameXML.toc", nullptr);
        LoadToc();
        FrameScript_CaptureStockTexts();
        ExtensionTables::GameOpened();
        ExtensionTables::InterfaceLoad(EXT_INTERFACE_GAME, true, "Interface\\FrameXML\\FrameXML.toc", nullptr);
        LoadToc();
        FrameXML_RegisterLoadProgressCallback(nullptr, nullptr, 0);
    }

    ~GameScreens() {
        if (this->tellsItsEnd) {
            ExtensionTables::GameClosing();
        }

        delete this->top;
        UnregisterSimpleFrameScriptMethods();
        FrameXML_FreeHashNodes();
    }
};

static bool Says(const std::string& found, const std::string& expected) {
    if (found != expected) {
        printf("    found \"%s\", expected \"%s\"\n", found.c_str(), expected.c_str());
    }

    return found == expected;
}

static int Count(const std::string& text, const char* part) {
    int count = 0;

    for (size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) {
        count++;
    }

    return count;
}

/// The same script by the client, whose loads are answered 1, and by an addon, answered 0.
static void AsideCases() {
    PutAsideScripts();
    // By the table, so that the client follows an error on a coroutine.
    CHECK(s_interface.register_function("AsideRaise", ScriptAsideRaise, nullptr) == 1);

    for (const char* taint : { static_cast<const char*>(nullptr), "AddonA", static_cast<const char*>(nullptr) }) {
        const std::string one = taint ? "0" : "1";
        s_answers.clear();
        Run("AsideLoad()", taint);
        CHECK(Says(s_answers, one + one));
        // Again once an error has left such a place; caught in the script, and by the client.
        s_answers.clear();
        Run("pcall(AsideRaise, 1) AsideLoad() pcall(AsideRaise, 2) AsideLoad() coroutine.wrap(function() pcall(AsideRaise, 1) AsideLoad() end)()", taint);
        CHECK(Says(s_answers, one + one + one + one + one + one));

        for (const char* raise : { "AsideRaise(1)", "AsideRaise(2)", "coroutine.wrap(AsideRaise)(1)", "coroutine.wrap(AsideRaise)(2)" }) {
            Run(raise, taint);
            CHECK(!TaintNow().isAside && Load({ "Interface\\FrameXML\\A.lua" }) == Loaded({ 1, 0 }));
        }

        s_answers.clear();
        Run("AsideProtect()", taint);
        CHECK(Says(s_answers, one));
        Run("T_KEPT = '' AsideKept()", taint);
        CHECK(Says(String("T_KEPT"), taint ? "0 77" : "1 0"));
        CHECK(!lua_tainted && !TaintNow().isAside && Load({ "Interface\\FrameXML\\A.lua" }) == Loaded({ 1, 0 }));
    }

    // A taint that rose inside the protected call an error leads to is still there after it, and so is the message.
    Run("TAINTED = 1", "AddonA");

    for (const char* raise : { "AsideRaise(1)", "AsideRaise(2)" }) {
        s_answers.clear();
        Run(std::string("local ok, text = pcall(function() local read = TAINTED ") + raise + " end) WHO = ClientTaint() .. ' ' .. tostring(ok) .. ' ' .. text AsideLoad()");
        CHECK(Says(s_answers, "00") && Says(String("WHO"), "AddonA false [string \"test\"]:1: left"));
        // The handler of the script hears it once.
        Run(std::string("HEARD = '' xpcall(function() ") + raise + " end, function(text) HEARD = HEARD .. text .. ';' end)");
        CHECK(Says(String("HEARD"), "[string \"test\"]:1: left;"));
    }

    // Inside as_own already, a function of an addon catches an error that left such a place: its own taint stays.
    for (const char* taint : { static_cast<const char*>(nullptr), "AddonB" }) {
        ExtensionTables::g_lua.drop_function(s_keptAsk);
        Run("function KeptRaise() pcall(AsideRaise, 2) WHO = ClientTaint() T_KEPT = strjoin(' ', LoadFiles(nil, 'Interface\\\\FrameXML\\\\A.lua')) end", taint);
        s_keptAsk = KeepGlobal("KeptRaise");
        Run("AsideKept()", "AddonA");
        CHECK(Says(String("T_KEPT"), "0 77") && Says(String("WHO"), taint ? taint : "none"));
    }

    CHECK(ExtensionTables::g_lua.state() && !lua_tainted && !TaintNow().isAside);
    Run("ERRS, ERR = 0, ''");
    ExtensionTables::g_lua.drop_function(s_keptAsk);
    ExtensionTables::g_net.set_receive(nullptr);
    CHECK(s_interface.register_function("AsideRaise", nullptr, nullptr) == 1);
}

// ---- "files"

static std::vector<std::string> s_provided;

static int Provide(const char* name, void (*write)(void* user, const void* bytes, uint32_t size), void* user) {
    s_provided.push_back(name);

    if (_stricmp(name, "Login\\Provided.txt")) {
        return 0;
    }

    if (write) {
        write(user, "p", 1);
    }

    return 1;
}

static int Resolve(const char* name, char* other, uint32_t size) {
    if (!_stricmp(name, "Login\\Alias.txt")) {
        snprintf(other, size, "Login\\Packed.txt");
        return 1;
    }

    if (!_stricmp(name, "Login\\ToLoose.txt")) {
        snprintf(other, size, "Login\\Loose.txt");
        return 1;
    }

    // What it asks itself is judged by its own flags.
    if (!_stricmp(name, "Login\\Asks.txt") && s_files.exists("Login\\Loose.txt", 0)) {
        snprintf(other, size, "Login\\Packed.txt");
        return 1;
    }

    return 0;
}

static std::string Read(const char* name, uint32_t flags) {
    std::string text;
    int status = s_files.read(name, flags, 1000, [](void* user, const void* bytes, uint32_t size) {
        // The mark is over: a loose file is there again.
        CHECK(s_files.exists("Login\\Loose.txt", 0) == 1);
        static_cast<std::string*>(user)->assign(static_cast<const char*>(bytes), size);
    }, &text);
    // Without the flag a loose file is there and `read` does not open it, as the client opens none by such a call.
    CHECK((s_files.exists(name, flags) != 0) == (status == EXT_FILE_OK) || !(flags & EXT_FILE_ARCHIVES));
    return status == EXT_FILE_OK ? text : "status " + std::to_string(status);
}

/// Whether the client, reading a file as it reads its own, finds the loose one.
static bool ReadsLoose(const char* name) {
    void* data = nullptr;
    uint32_t size = 0;
    bool loose = SFile::ReadFile(nullptr, name, &data, &size, 0, 1, nullptr) && size == 5 && !memcmp(data, "loose", 5);

    if (data) {
        SFile::Unload(data);
    }

    return loose;
}

static std::string List(const char* folder) {
    std::string text;
    int answer = s_files.list(folder, [](void* user, const char* name, int isFolder) {
        *static_cast<std::string*>(user) += std::string(name) + (isFolder ? "\\ " : " ");
    }, &text);
    return answer ? text : "0";
}

static void FilesCases() {
    Case("login: files from the archives only");
    CHECK(s_files.struct_size == 72);
    CHECK(s_files.where("Login\\Loose.txt") == EXT_FILE_WHERE_HERE && s_files.where("Login\\Packed.txt") == EXT_FILE_WHERE_HERE && !s_files.bring("Login\\Packed.txt"));
    CHECK(s_files.exists("Login\\Loose.txt", 0) == 1 && s_files.exists("Login\\Loose.txt", EXT_FILE_RAW) == 1 && ReadsLoose("Login\\Loose.txt"));
    CHECK(Says(Read("Login\\Loose.txt", EXT_FILE_ARCHIVES), "status 1") && Says(Read("Login\\Loose.txt", EXT_FILE_ARCHIVES | EXT_FILE_RAW), "status 1"));
    CHECK(Says(Read("Login\\Packed.txt", EXT_FILE_ARCHIVES), "packed") && Says(Read("LOGIN/packed.TXT", EXT_FILE_ARCHIVES), "packed"));
    // Out of the folder that stands for an archive, where the loose file lies.
    char absolute[MAX_PATH];
    GetFullPathNameA("Login\\Loose.txt", MAX_PATH, absolute, nullptr);
    CHECK(GetFileAttributesA("login.MPQ\\..\\Login\\Loose.txt") != INVALID_FILE_ATTRIBUTES);

    for (const char* name : { "..\\Login\\Loose.txt", "Login\\..\\..\\Login\\Loose.txt", "\\Login\\Loose.txt", "/Login/Loose.txt", static_cast<const char*>(absolute), "Login\\Packed.txt:x" }) {
        CHECK(Says(Read(name, EXT_FILE_ARCHIVES), "status 1") && Says(Read(name, EXT_FILE_ARCHIVES | EXT_FILE_RAW), "status 1"));
    }

    // The names of what comes from the archives only are ASCII.
    CHECK(s_files.exists(s_accent, 0) == 1 && Says(Read(s_accent, EXT_FILE_ARCHIVES), "status 1") && Says(Read(s_accent, EXT_FILE_ARCHIVES | EXT_FILE_RAW), "status 1"));

    // As the client is set when it runs: neither function finds a loose file.
    bool checkDisk = System_SFile2::s_checkDisk;
    SFile::DisableSFileCheckDisk();
    SFile::EnableDirectAccess(0);

    for (uint32_t flags : { 0u, EXT_FILE_RAW, EXT_FILE_ARCHIVES }) {
        int status = s_files.read("Login\\Loose.txt", flags, 1000, [](void*, const void*, uint32_t) {}, nullptr);
        CHECK(status == EXT_FILE_NOT_FOUND && s_files.exists("Login\\Loose.txt", flags) == 0 && s_files.exists("Login\\Packed.txt", flags) == 1);
    }

    SFile::EnableDirectAccess(1);
    System_SFile2::s_checkDisk = checkDisk;

    s_files.set_provider(Provide);
    s_files.set_resolver(Resolve);
    CHECK(Says(Read("Login\\Provided.txt", 0), "p") && Says(Read("Login\\Provided.txt", EXT_FILE_RAW), "status 1"));
    s_provided.clear();
    CHECK(Says(Read("Login\\Provided.txt", EXT_FILE_ARCHIVES), "status 1") && s_provided.empty());
    CHECK(Says(Read("Login\\Alias.txt", EXT_FILE_ARCHIVES), "packed") && Says(Read("Login\\Alias.txt", EXT_FILE_ARCHIVES | EXT_FILE_RAW), "status 1"));
    CHECK(s_files.exists("Login\\ToLoose.txt", 0) == 1 && ReadsLoose("Login\\ToLoose.txt") && Says(Read("Login\\ToLoose.txt", EXT_FILE_ARCHIVES), "status 1"));
    CHECK(Says(Read("Login\\Asks.txt", EXT_FILE_ARCHIVES), "packed"));
    s_files.set_provider(nullptr);
    s_files.set_resolver(nullptr);

    Case("login: the names in a folder of the archives");
    // Sub is a folder of both, Both.txt a file of both in other letters; the folder comes first. Seen and Viewed.txt lie in a
    // folder of the archive that is opened as an archive of its own.
    CHECK(Says(List("Login"), "Both.txt InArchive.txt Packed.txt Seen\\ Sub\\ Viewed.txt "));
    CHECK(Says(List("login/"), "Both.txt InArchive.txt Packed.txt Seen\\ Sub\\ Viewed.txt ") && Says(List("LOGIN\\sub"), "Deep.txt One.txt "));
    CHECK(Says(List("Login\\None"), "") && Says(List("Login\\Packed.txt"), "") && Says(List("Log"), ""));
    CHECK(Says(List("Login\\Seen"), "Two.txt ") && Says(Read("Login\\Viewed.txt", EXT_FILE_ARCHIVES), "a") && Says(List("View\\Login"), "Seen\\ Viewed.txt "));
    CHECK(Says(List("Login\\\xC3\xA9"), "0"));
    CHECK(Count(List(""), "Login\\") == 1 && Count(List(""), "Interface\\") == 1 && Count(List(""), "(listfile)") <= 1);
    CHECK(Says(List(".."), "0") && Says(List("Login\\..\\.."), "0") && Says(List("C:"), "0") && Says(List("\\Login"), "0"));
    CHECK(s_files.list(nullptr, [](void*, const char*, int) {}, nullptr) == 0 && s_files.list("Login", nullptr, nullptr) == 0);
    std::string other;
    std::thread([&]() { other = List("Login"); }).join();
    CHECK(Says(other, "Both.txt InArchive.txt Packed.txt Seen\\ Sub\\ Viewed.txt "));
}

// ---- "interface"

static void LoadCases() {
    Case("login: a list of files");
    {
        LoginScreens login;
        CHECK(Load({ "Interface\\FrameXML\\A.lua", "Interface\\FrameXML\\None.lua", "Interface\\FrameXML\\B.xml" }) == Loaded({ 1, 1 }));
        // A.lua got nothing, B.xml and its script and its include neither.
        CHECK(Says(String("SEEN"), "A 0 nil B 0 nil C 0 nil ") && WidgetOfGlobal("LoginB") != 0 && Number("ERRS") == 0);
        Run("SEEN = ''");
        CHECK(Load({ "Interface\\FrameXML\\A.lua", "Interface\\FrameXML\\B.xml" }, "Some_AddOn") == Loaded({ 1, 0 }));
        CHECK(Says(String("SEEN"), "A 2 Some_AddOn B 2 Some_AddOn C 2 Some_AddOn "));
        Run("T = tostring(TABLES[1] == TABLES[2] and TABLES[2] == TABLES[3]) .. type(TABLES[1]) .. TABLES[1].count");
        CHECK(Says(String("T"), "truetable3"));
        // The same addon later: its table, whatever the case of the name. Another addon: another one.
        CHECK(s_interface.struct_size >= EXT_TABLE_NEEDS(ext_interface_api, shares_addon_tables) && s_interface.shares_addon_tables == 1);
        Run("FIRST = TABLES[1] TABLES = {} collectgarbage()");
        CHECK(Load({ "Interface\\FrameXML\\A.lua" }, "Some_AddOn") == Loaded({ 1, 0 }) && Load({ "Interface\\FrameXML\\A.lua" }, "SOME_addon") == Loaded({ 1, 0 }));
        CHECK(Load({ "Interface\\FrameXML\\A.lua" }, "Other_AddOn") == Loaded({ 1, 0 }));
        Run("T = tostring(TABLES[1] == FIRST and TABLES[2] == FIRST and TABLES[3] ~= FIRST) .. FIRST.count .. TABLES[3].count .. tostring(issecurevariable(FIRST, 'count'))");
        CHECK(Says(String("T"), "true511"));
        // Kept by the client alone, it is there after a turn of the collector.
        Run("FIRST, TABLES = nil, {} collectgarbage() collectgarbage()");
        CHECK(Load({ "Interface\\FrameXML\\A.lua" }, "Some_AddOn") == Loaded({ 1, 0 }));
        Run("T = TABLES[1].count");
        CHECK(Number("T") == 6);
    }
    {
        // The next context: a new table.
        LoginScreens login;
        CHECK(Load({ "Interface\\FrameXML\\A.lua" }, "Some_AddOn") == Loaded({ 1, 0 }));
        Run("T = TABLES[1].count");
        CHECK(Number("T") == 1);
        CHECK(Load({}) == Loaded({ 1, 0 }) && s_interface.load_files(nullptr, 0, nullptr, nullptr) == 1);
        CHECK(Load({ "interface\\framexml\\a.LUA" }) == Loaded({ 1, 0 }) && Number("ERRS") == 0);
    }

    Case("login: errors in the files");
    {
        LoginScreens login;
        ClearLog();
        CHECK(Load({ "Interface\\FrameXML\\Raises.lua", "Interface\\FrameXML\\Syntax.lua", "Interface\\FrameXML\\NoXml.xml", "Interface\\FrameXML\\A.lua" }) == Loaded({ 1, 3 }));
        CHECK(Number("ERRS") == 2 && Count(String("ERR"), "raised here") == 1 && Says(String("SEEN"), "A 0 nil "));
        CHECK(Logged("NoXml.xml") >= 1);
        // Those an XML names go to the handler and are not counted.
        Run("ERRS, ERR = 0, ''");
        ClearLog();
        CHECK(Load({ "Interface\\FrameXML\\Names.xml" }) == Loaded({ 1, 0 }));
        CHECK(Number("ERRS") == 2 && Count(String("ERR"), "raised here") == 1 && Count(String("ERR"), "in OnLoad") == 1 && Logged("Missing.lua") >= 1);
        PrintLog("Missing.lua");
        // The memory runs out: the error goes past the load, which ends as any other.
        Run("ERRS, ERR = 0, ''");
        MemoryOut();
        Loaded loaded = Load({ "Interface\\FrameXML\\Large.lua" });
        MemoryBack();
        CHECK(loaded == Loaded({ 1, 1 }));
        MemoryOut();
        loaded = Load({ "Interface\\FrameXML\\Large.lua" }, "Some_AddOn");
        MemoryBack();
        CHECK(loaded == Loaded({ 0, 77 }) || loaded == Loaded({ 1, 1 }));
        CHECK(Load({ "Interface\\FrameXML\\B.xml" }) == Loaded({ 1, 0 }));
    }

    Case("login: loose files are refused, whatever names them");
    {
        LoginScreens login;
        ClearLog();
        CHECK(SFile::FileExists("Interface\\AddOns\\Loose\\Loose.lua") && SFile::FileExists("Interface\\AddOns\\Loose\\Loose.xml"));
        CHECK(Load({ "Interface\\AddOns\\Loose\\Loose.lua", "Interface\\AddOns\\Loose\\Loose.xml", "Interface\\AddOns\\Packed\\Names.xml" }) == Loaded({ 1, 2 }));
        CHECK(Says(String("SEEN"), "packed addon ") && Number("ERRS") == 0);
        CHECK(Number("LOOSE_RAN") == -12345);
        // What the script asked for while it ran was looked for as usual.
        CHECK(Number("LOOSE_FOUND") == 1);
        // The client itself still takes them, outside of such a load.
        CHECK(FrameScript_ExecuteFile("Interface\\AddOns\\Loose\\Loose.lua", nullptr, nullptr, nullptr) == 1 && Number("LOOSE_RAN") == 1);
    }

    Case("login: loads asked from a file, from a function, from an OnLoad");
    {
        int asked = 0;
        s_interface.set_load(OnLoad);
        s_onLoad = [&](uint32_t where, int after) {
            CHECK(where == EXT_INTERFACE_GLUE);
            asked++;

            if (after) {
                CHECK(Load({ "Interface\\FrameXML\\Raises.lua", "Interface\\FrameXML\\Collector.lua" }) == Loaded({ 1, 1 }));
                // Stopped again for the rest of the function.
                CHECK(G(FrameScript_GetContext())->GCthreshold == MAX_LUMEM);
            } else {
                CHECK(Load({ "Interface\\FrameXML\\A.lua" }) == Loaded({ 0, 77 }));
            }
        };
        Packed(s_code, "SEEN = '' TABLES = {} T_CODE = strjoin(' ', LoadFiles('Some_AddOn', 'Interface\\\\FrameXML\\\\Nests.lua', 'Interface\\\\FrameXML\\\\A.lua')) .. SEEN");
        LoginScreens login;
        CHECK(asked == 2 && Says(String("T_CODE"), "1 0A 2 Inner B 2 Inner C 2 Inner after 1 0 Some_AddOn A 2 Some_AddOn "));
        CHECK(Number("COLLECTOR") == 1 && Number("ERRS") == 1 && G(FrameScript_GetContext())->GCthreshold != MAX_LUMEM);
        s_interface.set_load(nullptr);
        s_onLoad = nullptr;
        Packed(s_code, "SEEN = '' TABLES = {}");

        // The OnLoad of a child inside a virtual template that is being loaded.
        Run("ERRS, ERR, SEEN = 0, '', ''");
        ClearLog();
        CHECK(Load({ "Interface\\FrameXML\\Virtual.xml" }) == Loaded({ 1, 0 }));
        printf("    from an OnLoad: %s| errors %s\n", String("SEEN").c_str(), String("ERR").c_str());
        PrintLog("interface:");
        // The nested files ran, those with other templates whole; the frame that wants the busy template is made without it.
        CHECK(Says(String("SEEN"), "child 1 0 OtherTemplate after "));
        Run("T = type(LoginBusy) .. type(LoginBusyChild) .. type(LoginOther) .. type(LoginOtherChild) .. type(LoginOuter) .. type(LoginOuterChild)");
        CHECK(Says(String("T"), "tableniltabletabletabletable") && Number("ERRS") == 0);
        // The template is free again, and whole.
        CHECK(Load({ "Interface\\FrameXML\\Again.xml" }) == Loaded({ 1, 0 }));
        Run("T = type(LoginAgain) .. type(LoginAgainChild)");
        CHECK(Says(String("T"), "tabletable"));
        // An error right after a load, still in the OnLoad.
        Run("ERRS, ERR = 0, ''");
        CHECK(Load({ "Interface\\FrameXML\\OnLoadRaises.xml", "Interface\\FrameXML\\Again.xml" }) == Loaded({ 1, 0 }) && Number("ERRS") == 1 && Count(String("ERR"), "after the load") == 1);

        // From a coroutine, and one inside the other.
        Run("SEEN = '' T = strjoin(' ', coroutine.wrap(function() return LoadFiles(nil, 'Interface\\\\FrameXML\\\\A.lua') end)())");
        CHECK(Says(String("T") + " " + String("SEEN"), "1 0 A 0 nil "));
        Run("DEEP, ANSWERS = 0, ''");
        CHECK(Load({ "Interface\\FrameXML\\Deep.lua" }) == Loaded({ 1, 0 }) && Number("DEEP") == 8 && Says(String("ANSWERS"), "0 1 1 1 1 1 1 1 "));
    }

    Case("login: each refusal");
    {
        const char* good = "Interface\\FrameXML\\A.lua";
        CHECK(Load({ good }) == Loaded({ 0, 77 }));
        LoginScreens login;
        std::string longest = "Interface\\" + std::string(245, 'x') + ".lua";
        std::string longer = "Interface\\" + std::string(246, 'x') + ".lua";
        CHECK(Load({ longest.c_str() }) == Loaded({ 1, 1 }));

        for (const char* wrong : { "", "A.lua", "FrameXML\\A.lua", "Interface/FrameXML/A.lua", "Interface\\FrameXML\\A.txt", "Interface\\FrameXML\\A", "Interface\\FrameXML\\..\\FrameXML\\A.lua", "Interface\\FrameXML\\A.lua:x.lua", "Interface\\FrameXML\\A.lua ", "Interface\\FrameXML\\\xC3\xA9t\xC3\xA9.lua", "\\Interface\\FrameXML\\A.lua", longer.c_str(), static_cast<const char*>(nullptr) }) {
            CHECK(Load({ good, wrong }) == Loaded({ 0, 77 }));
        }

        CHECK(s_interface.load_files(nullptr, 1, nullptr, nullptr) == 0);
        CHECK(Load(std::vector<const char*>(1025, good)) == Loaded({ 0, 77 }));
        TaintSet({ "AddonA", 1, 0 });
        CHECK(Load({ good }) == Loaded({ 0, 77 }));
        TaintSet({ nullptr, 0, 0 });
        Run("T = strjoin(' ', LoadFiles(nil, 'Interface\\\\FrameXML\\\\A.lua'))", "AddonA");
        CHECK(Says(String("T"), "0 77"));
        std::thread([&]() { CHECK(s_interface.load_files(&good, 1, nullptr, nullptr) == 0 && s_interface.set_login_tooltip(1) == 0 && s_interface.set_login_closing(OnClosing) == 0); }).join();
        CHECK(Says(String("SEEN"), ""));

        // Inside a function given to "xml".
        static int s_inside;
        s_inside = 0;
        s_xml.set_parsed([](const char*, ext_xml_node*) {
            s_inside++;
            CHECK(Load({ "Interface\\FrameXML\\A.lua" }) == Loaded({ 0, 77 }));
        });
        CHECK(Load({ "Interface\\FrameXML\\B.xml" }) == Loaded({ 1, 0 }) && s_inside == 2);
        s_xml.set_parsed(nullptr);
        CHECK(Load(std::vector<const char*>(1024, "Interface\\FrameXML\\None.lua")) == Loaded({ 1, 1024 }));
    }

    Case("login: loads asked where a taint is set aside");
    {
        LoginScreens login;
        AsideCases();
    }

    Case("login: the end of the login screens");
    {
        int told = 0;
        s_onClosing = [&]() {
            told++;
            CHECK(Number("ERRS") == 0 && WidgetOfGlobal("LoginB") != 0 && Load({ "Interface\\FrameXML\\A.lua" }) == Loaded({ 0, 77 }));
            Run("error('while closing')");
            ExtensionTables::g_lua.error(FrameScript_GetContext(), "left the function");
        };
        CHECK(s_interface.set_login_closing(OnClosing) == 1);
        ClearLog();
        {
            LoginScreens login;
            CHECK(Load({ "Interface\\FrameXML\\B.xml" }) == Loaded({ 1, 0 }) && told == 0);
            ExtensionTables::LoginClosing();
            CHECK(told == 1 && Logged("a script error left the function of set_login_closing") == 1 && lua_gettop(FrameScript_GetContext()) == 0);
        }
        CHECK(told == 1);
        ExtensionTables::LoginClosing();
        CHECK(told == 1);

        // They end while a list loads: the file that runs ends, the next ones do not begin.
        s_onClosing = [&]() { told++; };
        {
            LoginScreens login;
            FrameScript_RegisterFunction("EndLogin", [](lua_State*) -> int { ExtensionTables::LoginClosing(); return 0; });
            CHECK(Load({ "Interface\\FrameXML\\Ends.lua", "Interface\\FrameXML\\A.lua", "Interface\\FrameXML\\B.xml" }) == Loaded({ 1, 2 }));
            CHECK(told == 2 && Says(String("SEEN"), "ends 0 77 "));
        }
        CHECK(told == 2 && s_interface.set_login_closing(nullptr) == 1);
        { LoginScreens login; }
        CHECK(told == 2);
    }
}

// ---- The files in the game

static void GameCases() {
    const char* a = "Interface\\FrameXML\\A.lua";
    const char* b = "Interface\\FrameXML\\B.xml";

    Case("game: loads asked from set_load, again after a reload, and the bar of the loading screen");
    {
        std::string asked;
        s_interface.set_load(OnLoad);
        s_onLoad = [&](uint32_t where, int after) {
            CHECK(where == EXT_INTERFACE_GAME);
            Loaded loaded = Load({ a, "Interface\\FrameXML\\Missing.lua", b }, "Some_AddOn");
            asked += std::to_string(after) + ":" + std::to_string(loaded.answer) + ":" + std::to_string(loaded.failed) + " ";
        };
        // The file of the interface asks too: the game takes none before its own are loaded.
        Packed(s_code, "SEEN = SEEN or '' TABLES = {} T_CODE = (T_CODE or '') .. strjoin(' ', LoadFiles(nil, 'Interface\\\\FrameXML\\\\C.lua')) .. ';'");

        for (int reload = 0; reload < 2; reload++) {
            asked.clear();
            GameScreens game;
            CHECK(Says(asked, "0:0:77 1:1:1 ") && Says(String("T_CODE"), "0 77;1 0;"));
            CHECK(Says(String("SEEN"), "A 2 Some_AddOn B 2 Some_AddOn C 2 Some_AddOn C 0 nil ") && Number("ERRS") == 0);
            Run("T = tostring(issecurevariable('LoginB')) .. tostring(issecurevariable('SEEN'))");
            CHECK(WidgetOfGlobal("LoginB") != 0 && Says(String("T"), "11"));
            CHECK(s_progress == std::vector<float>({ 0.5f, 1.0f }));
        }

        s_interface.set_load(nullptr);
        s_onLoad = nullptr;
        Packed(s_code, "SEEN = '' TABLES = {}");
    }

    Case("game: loads asked later, and each refusal");
    {
        CHECK(Load({ a }) == Loaded({ 0, 77 }));
        GameScreens game;
        Run("SEEN = '' T = strjoin(' ', LoadFiles('Some_AddOn', 'Interface\\\\FrameXML\\\\Nests.lua', 'Interface\\\\FrameXML\\\\Raises.lua', 'Interface\\\\FrameXML\\\\A.lua'))");
        CHECK(Says(String("T"), "1 1") && Number("ERRS") == 1);
        CHECK(Says(String("SEEN"), "A 2 Inner B 2 Inner C 2 Inner after 1 0 Some_AddOn A 2 Some_AddOn "));
        CHECK(Load({ "Interface\\AddOns\\Loose\\Loose.lua", "Interface\\AddOns\\Loose\\Loose.xml" }) == Loaded({ 1, 2 }) && Number("LOOSE_RAN") == -12345);
        Run("SEEN = '' T = strjoin(' ', LoadFiles(nil, 'Interface\\\\FrameXML\\\\A.lua'))", "AddonA");
        std::thread([&]() { CHECK(s_interface.load_files(&a, 1, nullptr, nullptr) == 0); }).join();
        CHECK(Says(String("T"), "0 77") && Says(String("SEEN"), ""));

        // Before the files of an addon, whose table is on the stack.
        s_interface.set_load(OnLoad);
        s_onLoad = [&](uint32_t, int) { CHECK(Load({ a }) == Loaded({ 1, 0 })); };
        lua_State* L = FrameScript_GetContext();
        lua_pushstring(L, "the table of the addon");
        ExtensionTables::InterfaceLoad(EXT_INTERFACE_ADDON, false, "Interface\\AddOns\\Packed\\Packed.toc", "Packed");
        CHECK(lua_gettop(L) == 1 && lua_type(L, 1) == LUA_TSTRING && Says(String("SEEN"), "A 0 nil "));
        lua_settop(L, 0);
        s_interface.set_load(nullptr);
        s_onLoad = nullptr;
    }

    Case("game: loads asked where a taint is set aside");
    {
        GameScreens game;
        AsideCases();
        const char* events[] = { "ADDON_LOADED" };
        FrameScript_CreateEvents(events, 1);
        Run("EVENTS = CreateFrame('Frame') EVENTS:RegisterEvent('ADDON_LOADED') EVENTS:SetScript('OnEvent', AskKept) "
            "GROUP = EVENTS:CreateAnimationGroup() GROUP:CreateAnimation('Animation'):SetDuration(1) GROUP:SetScript('OnPlay', AskKept) "
            "SIZED = CreateFrame('Frame') SIZED:SetPoint('CENTER') SIZED:SetWidth(10) SIZED:SetHeight(10) SIZED:GetWidth() SIZED:SetScript('OnSizeChanged', AskKept)");
        s_interface.set_load(OnLoad);
        s_onLoad = [](uint32_t, int) { AskAside(nullptr); };

        for (const char* taint : { static_cast<const char*>(nullptr), "AddonA", static_cast<const char*>(nullptr) }) {
            Run("T_KEPT = ''");
            Run("AsideSignal()", taint);
            CHECK(Says(String("T_KEPT"), taint ? "0 77" : "1 0"));
            s_answers.clear();
            Run("AsideNotice()", taint);
            CHECK(Says(s_answers, taint ? "0" : "1"));

            // The other functions that run scripts of the client.
            for (const char* code : { "GROUP:Stop() T_KEPT = '' AsidePlay()", "T_KEPT = '' SIZED:SetWidth(SIZED:GetWidth() + 10) AsideRect()" }) {
                Run(code, taint);
                CHECK(Says(String("T_KEPT"), taint ? "0 77" : "1 0"));
            }

            // The memory runs out while the event is signalled: the caller is as tainted as it was.
            Run("local ok, text = pcall(AsidePoor) AsideRich() WHO = ClientTaint() .. ' ' .. tostring(ok) .. ' ' .. tostring(text)", taint);
            CHECK(Says(String("WHO"), taint ? "AddonA false not enough memory" : "none false not enough memory"));
            CHECK(!TaintNow().isAside);
        }

        s_interface.set_load(nullptr);
        s_onLoad = nullptr;
    }

    Case("game: what an addon put in the place of a function runs with its taint");
    {
        GameScreens game;
        Run("function Replaced() WHO = ClientTaint() end", "AddonA");
        CHECK(Load({ "Interface\\FrameXML\\Calls.lua", "Interface\\FrameXML\\Clean.lua" }) == Loaded({ 1, 0 }));
        CHECK(Says(String("BEFORE") + " " + String("WHO") + " " + String("AFTER") + " " + String("CLEAN"), "none AddonA AddonA none"));
        // So does its error handler, for an error of a file and for one that goes past the load.
        Run("WHO = '' seterrorhandler(function() WHO = WHO .. ClientTaint() .. ' ' end)", "AddonA");
        CHECK(Load({ "Interface\\FrameXML\\Raises.lua" }) == Loaded({ 1, 1 }) && Says(String("WHO"), "AddonA "));
        MemoryOut();
        Loaded loaded = Load({ "Interface\\FrameXML\\Large.lua" });
        MemoryBack();
        CHECK(loaded == Loaded({ 1, 1 }) && Count(String("WHO"), "none") == 0);
        CHECK(!lua_tainted);
    }

    Case("game: loose files stay refused after a script error that left the load of an addon");
    {
        GameScreens game;
        CHECK(Load({ "Interface\\FrameXML\\Leaves.xml", "Interface\\AddOns\\Loose\\Loose.lua" }) == Loaded({ 1, 1 }));
        // In the file, in one it includes, and after the OnLoad of a frame.
        CHECK(Number("LEFT") == 3 && Number("LOOSE_RAN") == -12345 && Says(String("SEEN"), "A 0 nil ") && Number("ERRS") == 0);
        CHECK(FrameScript_ExecuteFile("Interface\\AddOns\\Loose\\Loose.lua", nullptr, nullptr, nullptr) == 1 && Number("LOOSE_RAN") == 1);
    }

    Case("game: the end of the interface");
    {
        {
            GameScreens game;
            FrameScript_RegisterFunction("EndLogin", [](lua_State*) -> int { ExtensionTables::GameClosing(); return 0; });
            CHECK(Load({ "Interface\\FrameXML\\Ends.lua", a, b }) == Loaded({ 1, 2 }) && Says(String("SEEN"), "ends 0 77 "));
            CHECK(Load({ a }) == Loaded({ 0, 77 }));
        }
        {
            // The context goes and nobody said so before.
            GameScreens game;
            game.tellsItsEnd = false;
            CHECK(Load({ a }) == Loaded({ 1, 0 }));
        }
        FrameScript_Flush();
        CHECK(Load({ a }) == Loaded({ 0, 77 }));
        // The login screens that come next are told of their own end, and only they.
        int told = 0;
        s_onClosing = [&]() { told++; };
        CHECK(s_interface.set_login_closing(OnClosing) == 1);
        { GameScreens game; }
        CHECK(told == 0);
        { LoginScreens login; CHECK(Load({ a }) == Loaded({ 1, 0 })); }
        CHECK(told == 1 && s_interface.set_login_closing(nullptr) == 1);
    }
}

// ---- The tooltip and the mouse

static const char* const s_general[] = { "AddFontStrings", "SetMinimumWidth", "GetMinimumWidth", "SetPadding", "GetPadding", "IsOwned", "GetOwner", "SetOwner", "GetAnchorType", "SetAnchorType", "ClearLines", "AddLine", "AddDoubleLine", "AddTexture", "SetText", "AppendText", "FadeOut", "NumLines", "SetPoint", "GetWidth", "Show", "SetScript" };
static const char* const s_ofTheWorld[] = { "SetHyperlink", "SetAction", "SetUnit", "SetBagItem", "SetInventoryItem", "SetSpellByID", "GetItem", "GetUnit", "GetSpell", "IsUnit", "SetFrameStack", "SetLFGCompletionReward" };

/// How many methods the tooltip T has of a list.
template <size_t N>
static int Methods(const char* const (&names)[N]) {
    int count = 0;

    for (const char* name : names) {
        Run(std::string("T_HAS = type(T.") + name + ")");
        count += String("T_HAS") == "function";
    }

    return count;
}

static bool HasTooltips() {
    Run("T = nil; pcall(function() T = CreateFrame('GameTooltip') end); T_KIND = T and T:GetObjectType() or 'none'");
    return String("T_KIND") == "GameTooltip";
}

static void UseTooltip() {
    CHECK(Load({ "Interface\\FrameXML\\Tooltip.xml" }) == Loaded({ 1, 0 }) && Number("ERRS") == 0);
    Run("T = LoginTip");
    CHECK(Methods(s_general) == sizeof(s_general) / sizeof(s_general[0]) && Methods(s_ofTheWorld) == 0);
    uint64_t tip = WidgetOfGlobal("LoginTip");
    CHECK(tip && s_widgets.is_type(tip, "GameTooltip") == 1 && s_widgets.is_type(tip, "Frame") == 1);
    // The template has two lines.
    CHECK(s_widgets.tooltip_line(tip, 0, 0) == 0 && s_widgets.tooltip_line(tip, 1, 0) == WidgetOfGlobal("LoginTipTextLeft1") && s_widgets.tooltip_line(tip, 2, 1) == WidgetOfGlobal("LoginTipTextRight2"));
    CHECK(s_widgets.tooltip_line(tip, 1, 0) != 0 && s_widgets.tooltip_line(tip, 3, 0) == 0 && s_widgets.tooltip_line(tip, 0xFFFFFFFF, 0) == 0);
    CHECK(s_widgets.tooltip_line(WidgetOfGlobal("LoginOwner"), 1, 0) == 0 && s_widgets.tooltip_line(0, 1, 0) == 0);
    Run("T:SetOwner(LoginOwner, 'ANCHOR_RIGHT') T:SetText('Title') T:AddDoubleLine('left', 'right') T:Show() T_LINES = T:NumLines() .. T:GetOwner():GetName() .. T:GetAnchorType() .. LoginTipTextRight2:GetText()");
    CHECK(Says(String("T_LINES"), "2LoginOwnerANCHOR_RIGHTright") && Number("ERRS") == 0);
    // AddLine makes the lines the template has not, always one more than are used.
    Run("T:AddLine('third') T_LINES = T:NumLines() T_TEXT = LoginTipTextLeft3:GetText()");
    CHECK(Number("T_LINES") == 3 && Says(String("T_TEXT"), "third") && Number("ERRS") == 0);
    CHECK(s_widgets.tooltip_line(tip, 3, 0) == WidgetOfGlobal("LoginTipTextLeft3") && s_widgets.tooltip_line(tip, 4, 1) == WidgetOfGlobal("LoginTipTextRight4") && s_widgets.tooltip_line(tip, 4, 1) != 0 && s_widgets.tooltip_line(tip, 5, 0) == 0);
}

static void TooltipCases() {
    Case("login: no tooltip unless it is asked for");
    {
        LoginScreens login;
        CHECK(!HasTooltips() && CGTooltip::s_metatable == LUA_NOREF);
    }

    Case("login: tooltips on a first context, on the next one, after the game");
    CHECK(s_interface.set_login_tooltip(1) == 1 && CGTooltip::s_metatable == LUA_NOREF);

    for (int turn = 0; turn < 2; turn++) {
        {
            LoginScreens login;
            UseTooltip();
        }

        CHECK(CGTooltip::s_metatable == LUA_NOREF && !ExtensionTables::g_loginTooltipOpen);
    }

    // The game: its type for good, all of its methods for its context.
    {
        CHECK(FrameXML_RegisterFactory("GameTooltip", CGTooltip::Create, false) == 1);
        CSimpleTop* top = new (__FILE__, __LINE__) CSimpleTop();
        FrameScript_Flush();
        RegisterSimpleFrameScriptMethods();
        CGTooltip::CreateScriptMetaTable();
        CHECK(HasTooltips() && Methods(s_general) == sizeof(s_general) / sizeof(s_general[0]) && Methods(s_ofTheWorld) == sizeof(s_ofTheWorld) / sizeof(s_ofTheWorld[0]));
        delete top;
        CGTooltip::DestroyScriptMetaTable();
        UnregisterSimpleFrameScriptMethods();
    }

    {
        LoginScreens login;
        UseTooltip();
        // Asked no more: these login screens keep theirs, the next ones have none.
        CHECK(s_interface.set_login_tooltip(0) == 1 && HasTooltips());
    }

    // The type of the game was left to the game.
    CHECK(CGTooltip::s_metatable == LUA_NOREF && FrameXML_RegisterFactory("GameTooltip", CGTooltip::Create, false) == 0);
    FrameXML_UnregisterFactory("GameTooltip");
    { LoginScreens login; CHECK(!HasTooltips()); }

    Case("widgets: the size of a tooltip");
    s_interface.set_login_tooltip(1);
    {
        LoginScreens login;
        CHECK(Load({ "Interface\\FrameXML\\Tooltip.xml" }) == Loaded({ 1, 0 }));
        Run("T = LoginTip T:SetOwner(LoginOwner, 'ANCHOR_RIGHT') T:SetText('Title') T:Show() T_W, T_H = T:GetWidth(), T:GetHeight()");
        double width = Number("T_W");
        double height = Number("T_H");
        uint64_t tip = WidgetOfGlobal("LoginTip");
        int told = 0;
        s_onSized = [&](uint64_t tooltip) {
            told++;
            CHECK(tooltip == tip);
            // Show computes the size again: it is not told inside itself.
            Run("LoginTip:Show() LoginTip:SetWidth(LoginTip:GetWidth() + 30) LoginTip:SetHeight(LoginTip:GetHeight() + 12)");
            CHECK(Load({ "Interface\\FrameXML\\None.lua" }).answer == 1);
        };
        CHECK(s_widgets.set_tooltip_sized(OnSized) == 1 && told == 0);
        Run("T:Show() T_W, T_H = T:GetWidth(), T:GetHeight()");
        printf("    %.1f x %.1f, corrected in the notice %.1f x %.1f, told %d\n", width, height, Number("T_W"), Number("T_H"), told);
        CHECK(told >= 1 && std::abs(Number("T_W") - width - 30) < 0.1 && std::abs(Number("T_H") - height - 12) < 0.1 && Number("ERRS") == 0);
        // Shown by an addon: what the function asks for is asked by that addon.
        told = 0;
        s_onSized = [&](uint64_t) { told++; CHECK(Load({ "Interface\\FrameXML\\None.lua" }) == Loaded({ 0, 77 })); };
        Run("LoginTip:Show()", "AddonA");
        CHECK(told >= 1);
        // An error that leaves the function is caught, and it is told the next time.
        told = 0;
        s_onSized = [&](uint64_t) { told++; ExtensionTables::g_lua.error(FrameScript_GetContext(), "left the function"); };
        ClearLog();
        Run("T:Show() T_AFTER = 1 T:Show()");
        CHECK(told >= 2 && Number("T_AFTER") == 1 && Logged("a script error left the function of set_tooltip_sized") == told && Number("ERRS") == 0);
        CHECK(s_widgets.set_tooltip_sized(nullptr) == 1);
        told = 0;
        Run("T:Show() T_W = T:GetWidth()");
        CHECK(told == 0 && std::abs(Number("T_W") - width) < 0.1);

        // Destroyed in the notice: the call that computes the size says so, and the one that shows it stops there.
        auto* tooltip = static_cast<CGTooltip*>(ExtensionTables::WidgetFrame(tip));
        CHECK(tooltip && tooltip->CalculateSize());
        s_onSized = [&](uint64_t number) { told++; delete ExtensionTables::WidgetFrame(number); };
        CHECK(s_widgets.set_tooltip_sized(OnSized) == 1 && tooltip && !tooltip->CalculateSize() && told == 1 && !s_widgets.alive(tip));
        Run("T = CreateFrame('GameTooltip', 'LoginTipTwo', nil, 'LoginTipTemplate') T:SetOwner(LoginOwner, 'ANCHOR_RIGHT') T:AddLine('Title')");
        tooltip = static_cast<CGTooltip*>(ExtensionTables::WidgetFrame(WidgetOfGlobal("LoginTipTwo")));
        CHECK(told == 1 && tooltip && !tooltip->Show() && told == 2 && !s_widgets.alive(WidgetOfGlobal("LoginTipTwo")));
        s_widgets.set_tooltip_sized(nullptr);
    }

    Case("widgets: the frame under the mouse");
    {
        CHECK(s_widgets.mouse_focus() == 0);
        LoginScreens login;
        CHECK(s_widgets.mouse_focus() == 0);
        Run("M = CreateFrame('Button', 'LoginMouse')");
        uint64_t button = WidgetOfGlobal("LoginMouse");
        CSimpleFrame* frame = ExtensionTables::WidgetFrame(button);
        login.top->m_mouseFocus = frame;
        CHECK(button && s_widgets.mouse_focus() == button);
        std::thread([&]() { CHECK(s_widgets.mouse_focus() == 0 && s_widgets.set_tooltip_sized(OnSized) == 0); }).join();
        delete frame;
        CHECK(s_widgets.mouse_focus() == 0 && !s_widgets.alive(button));
    }
}

static void EndedCases() {
    Case("widgets: the end of a widget");
    std::vector<uint64_t> ended;
    s_onEnded = [&](uint64_t number) { ended.push_back(number); };
    CHECK(s_widgets.set_ended(OnEnded) == 1);
    uint64_t rest[2] = {};
    {
        LoginScreens login;
        Run("A = CreateFrame('Frame', 'LoginEndA') A.t = A:CreateTexture('LoginEndArt') A.u = A:CreateTexture() CreateFrame('Frame', 'LoginEndB', A) CreateFrame('Frame', 'LoginEndC') CreateFrame('Frame', 'LoginEndQuiet') C = LoginEndC");
        const uint64_t frame = WidgetOfGlobal("LoginEndA");
        const uint64_t art = WidgetOfGlobal("LoginEndArt");
        const uint64_t child = WidgetOfGlobal("LoginEndB");
        rest[0] = WidgetOfGlobal("LoginEndC");
        CHECK(frame && art && child && rest[0] && ended.empty() && s_widgets.set_ended(nullptr) == 1 && s_widgets.set_ended(OnEnded) == 1);
        std::thread([]() { CHECK(s_widgets.set_ended(nullptr) == 0); }).join();

        ext_progress_desc window = {};
        window.struct_size = sizeof(window);
        window.title = "Ended";
        const ext_progress_handle progress = ExtensionTables::g_progress.open(&window);
        CHECK(progress != 0);

        // Inside, all the DLL is not to do is refused, and changes nothing. A window can still be closed, once.
        s_onEnded = [&](uint64_t number) {
            lua_State* L = FrameScript_GetContext();
            const int top = lua_gettop(L);
            ended.push_back(number);
            CHECK(!TaintNow().tainted && !s_widgets.alive(number) && !ExtensionTables::WidgetFrame(number) && !s_widgets.alive(rest[0]) && !s_widgets.name(rest[0]) && !s_widgets.parent(rest[0]));
            CHECK(!ExtensionTables::g_lua.state() && !s_widgets.push(L, rest[0]) && !s_widgets.from_script(L, 1) && !s_widgets.set_ended(nullptr) && !s_widgets.set_tooltip_sized(OnSized) && !s_widgets.mouse_focus());
            s_interface.execute("LOGIN_INSIDE = 1", "inside");
            CHECK(!s_interface.register_function("LoginInside", [](void*, void*) { return 0; }, nullptr) && Load({ "Interface\\FrameXML\\A.lua" }) == Loaded({ 0, 77 }));
            CHECK(!ExtensionTables::g_drawing.can() && !ExtensionTables::g_spells.set_held_tools(nullptr, 0) && !s_files.exists("Login\\Packed.txt", 0) && lua_gettop(L) == top);
            CHECK(!ExtensionTables::g_progress.open(&window) && !ExtensionTables::g_progress.update(progress, 1, 2, nullptr) && ExtensionTables::g_progress.close(progress) == (ended.size() == 1));
            // Another thread is served as before.
            std::thread([]() { CHECK(s_files.exists("Login\\Packed.txt", 0) == 1); }).join();
        };
        const Taint before = TaintNow();
        Taint addon = before;
        addon.tainted = "Addon";
        TaintSet(addon);
        delete ExtensionTables::WidgetFrame(frame);
        CHECK(SameTaint(TaintNow(), addon));
        TaintSet(before);
        std::vector<uint64_t> expected = { frame, art, child };
        std::sort(ended.begin(), ended.end());
        std::sort(expected.begin(), expected.end());
        CHECK(ended == expected && Number("LOGIN_INSIDE") == -12345 && Number("ERRS") == 0);

        // Served again, and the slots that were freed give other numbers.
        ended.clear();
        s_onEnded = [&](uint64_t number) { ended.push_back(number); };
        rest[1] = WidgetOfGlobal("LoginEndQuiet");
        CHECK(s_widgets.alive(rest[0]) == 1 && rest[1] && std::ranges::find(expected, rest[1]) == expected.end() && s_files.exists("Login\\Packed.txt", 0) == 1);
    }

    // The login screens went, and with them the last two, each told once.
    std::sort(ended.begin(), ended.end());
    std::sort(rest, rest + 2);
    CHECK(ended == std::vector<uint64_t>(rest, rest + 2));

    // Asked no more.
    ended.clear();
    CHECK(s_widgets.set_ended(nullptr) == 1);
    {
        LoginScreens login;
        Run("CreateFrame('Frame', 'LoginEndA')");
        CHECK(WidgetOfGlobal("LoginEndA") != 0);
    }
    CHECK(ended.empty());
}

// ---- Script types the extension declares

static int Declare(const char* kind, const char* name, const char* arguments = nullptr) {
    return s_widgets.declare_script(kind, name, arguments);
}

/// RunType(frame, type, ...): what run_script answers, with the other values as arguments. The stack must be as it was.
static int ScriptRunType(lua_State* L) {
    const int top = lua_gettop(L);
    const uint64_t frame = s_widgets.from_script(L, 1);
    const std::string name = lua_tostring(L, 2);

    for (int i = 3; i <= top; i++) {
        lua_pushvalue(L, i);
    }

    const int answer = s_widgets.run_script(frame, name.c_str(), top - 2);
    CHECK(lua_gettop(L) == top);
    lua_pushnumber(L, answer);
    return 1;
}

/// RunOwnType(frame, type): the same with one argument of the extension's own.
static int ScriptRunOwnType(lua_State* L) {
    ExtensionTables::g_lua.as_own([](void* user) { lua_pushnumber(static_cast<lua_State*>(user), 7); }, L);
    lua_pushnumber(L, s_widgets.run_script(s_widgets.from_script(L, 1), lua_tostring(L, 2), 1));
    return 1;
}

/// Threshold(): the one of the collector, read without anything that moves it.
static int ScriptThreshold(lua_State* L) {
    lua_pushnumber(L, static_cast<double>(G(L)->GCthreshold));
    return 1;
}

static int ScriptDestroy(lua_State* L) {
    delete ExtensionTables::WidgetFrame(s_widgets.from_script(L, 1));
    return 0;
}

static void PutTypeScripts() {
    FrameScript_RegisterFunction("RunType", ScriptRunType);
    FrameScript_RegisterFunction("RunOwnType", ScriptRunOwnType);
    FrameScript_RegisterFunction("Threshold", ScriptThreshold);
    FrameScript_RegisterFunction("Destroy", ScriptDestroy);
    Run("LOG = '' function TypesFunction(self, ...) local all = {} for i = 1, select('#', ...) do all[i] = tostring((select(i, ...))) end LOG = LOG .. self:GetName() .. '=' .. table.concat(all, ',') .. ' ' end");
}

static size_t Kept(const char* frame) {
    const auto& scripts = ExtensionTables::WidgetFrame(WidgetOfGlobal(frame))->m_declaredScripts;
    return static_cast<size_t>(std::distance(scripts.begin(), scripts.end()));
}

static std::string TypesLog() {
    std::string log = String("LOG");
    Run("LOG = ''");
    return log;
}

static void DeclareCases() {
    Case("script types: what is refused, and from which load on they are there");
    for (const char* kind : { "", "Object", "Region", "Texture", "Animation", "WorldFrame", "Nothing" }) {
        CHECK(!Declare(kind, "OnStirred"));
    }

    const std::string longest = "On" + std::string(61, 'x');
    const std::string tooLong = longest + "x";

    for (const char* name : { "", "On", "Stirred", "onStirred", "On Stirred", "On_Stirred", "OnStirred%s", "On\xC3\xA9", tooLong.c_str() }) {
        CHECK(!Declare("Frame", name));
    }

    for (const char* arguments : { "", "x", "x,self", "self,", ",self", "self,,x", "self, x", "self,end", "self,1x", "self,...", "self,%s", "self,x) os(" }) {
        CHECK(!Declare("Frame", "OnStirred", arguments));
    }

    CHECK(!Declare(nullptr, "OnStirred") && !Declare("Frame", nullptr) && !Declare("Frame", "OnStirred", ("self," + std::string(251, 'x')).c_str()));
    // The client has the name for this kind, for one above it, and for one below it.
    CHECK(!Declare("Button", "OnClick") && !Declare("CheckButton", "onCLICK") && !Declare("CheckButton", "OnClick") && !Declare("Slider", "OnLoad") && !Declare("DressUpModel", "OnEvent") && !Declare("Frame", "OnValueChanged"));
    std::thread([] { CHECK(!Declare("Frame", "OnStirred")); }).join();
    CHECK(!ExtensionTables::AreScriptsDeclared() && !CSimpleFrame::s_findDeclaredScript);
    s_interface.set_login_tooltip(1);

    {
        LoginScreens login;
        PutTypeScripts();
        // Whatever a frame of the client has is refused for its kind.
        for (const char* kind : { "Frame", "Button", "CheckButton", "ColorSelect", "EditBox", "MessageFrame", "Model", "MovieFrame", "ScrollFrame", "ScrollingMessageFrame", "SimpleHTML", "Slider", "StatusBar", "GameTooltip" }) {
            if (!strcmp(kind, "GameTooltip") && !HasTooltips()) {
                CHECK(false);
                continue;
            }

            Run(std::string("TypesOne = CreateFrame('") + kind + "')");
            CSimpleFrame* frame = ExtensionTables::WidgetFrame(WidgetOfGlobal("TypesOne"));
            int has = 0;

            for (const char* name : { "OnEvent", "OnLoad", "OnSizeChanged", "OnUpdate", "OnShow", "OnHide", "OnEnter", "OnLeave", "OnMouseDown", "OnMouseUp", "OnMouseWheel", "OnDragStart", "OnDragStop", "OnReceiveDrag", "OnChar", "OnKeyDown", "OnKeyUp", "OnAttributeChanged", "OnEnable", "OnDisable", "OnClick", "OnDoubleClick", "OnColorSelect", "OnEnterPressed", "OnEscapePressed", "OnSpacePressed", "OnTabPressed", "OnTextChanged", "OnTextSet", "OnCursorChanged", "OnInputLanguageChanged", "OnEditFocusGained", "OnEditFocusLost", "OnCharComposition", "OnHyperlinkEnter", "OnHyperlinkLeave", "OnHyperlinkClick", "OnMessageScrollChanged", "OnUpdateModel", "OnAnimFinished", "OnMovieFinished", "OnMovieShowSubtitle", "OnMovieHideSubtitle", "OnHorizontalScroll", "OnVerticalScroll", "OnScrollRangeChanged", "OnValueChanged", "OnMinMaxChanged", "OnTooltipSetDefaultAnchor", "OnTooltipCleared", "OnTooltipAddMoney", "OnTooltipSetUnit", "OnTooltipSetItem", "OnTooltipSetSpell", "OnTooltipSetQuest", "OnTooltipSetAchievement", "OnTooltipSetEquipmentSet", "OnTooltipSetFrameStack" }) {
                FrameScript_Object::ScriptData data;

                if (frame->GetScriptByName(name, data)) {
                    has++;
                    CHECK(!Declare(kind, name));
                }
            }

            CHECK(has >= 20);
        }

        // In the middle of an interface: for the next one.
        CHECK(!ExtensionTables::AreScriptsDeclared() && Declare("Frame", "OnStirred", "self,x,y") == 1 && Declare("frame", "ONSTIRRED", "self,x,y") == 0 && Declare("Button", "OnStirred", "self,x,y") == 1);
        CHECK(!Declare("Frame", "OnStirred", "self,x") && !Declare("Model", "OnStirred"));
        CHECK(Declare("Model", "OnModelStirred") == 1 && Declare("Frame", longest.c_str()) == 1 && Declare("Model", "OnClick", "self") == 1);
        Run("local f = CreateFrame('Frame', 'TypesEarly') T_HAS = tostring(f:HasScript('OnStirred')) .. ' ' .. select(2, pcall(f.SetScript, f, 'OnStirred', print or type))");
        CHECK(Says(String("T_HAS"), "nil TypesEarly doesn't have a \"OnStirred\" script") && !CSimpleFrame::s_findDeclaredScript && !s_widgets.run_script(WidgetOfGlobal("TypesEarly"), "OnStirred", 0));
    }

    // At the last moment before the files of an interface.
    s_onLoad = [](uint32_t, int after) { CHECK(Declare("Frame", after ? "OnTypesLate" : "OnTypesSoon") == 1); };
    s_interface.set_load(OnLoad);
    {
        GameScreens game;
        Run("local f = CreateFrame('Slider') T_HAS = tostring(f:HasScript('OnStirred')) .. tostring(f:HasScript('onstirred')) .. tostring(f:HasScript('OnTypesSoon')) .. tostring(f:HasScript('OnTypesLate')) .. tostring(f:HasScript('OnModelStirred'))");
        CHECK(Says(String("T_HAS"), "111nilnil"));
    }
    s_interface.set_login_tooltip(0);
    s_interface.set_load(nullptr);
    s_onLoad = nullptr;
    CHECK(ExtensionTables::g_loadWork);
}

static void TypeUseCases() {
    Case("script types: each way a frame gets its script");
    LoginScreens login;
    PutTypeScripts();
    ClearLog();
    CHECK(Load({ "Interface\\FrameXML\\Types.xml" }) == Loaded({ 1, 0 }) && Number("ERRS") == 0);
    // An unknown element is told as before; for the button, the type of the models is one.
    CHECK(Logged("Unknown script element") == 2 && Logged("Frame TypesB: Unknown script element OnNowhere") == 0 && Logged("Frame TypesN: Unknown script element OnModelStirred") == 1 && Logged("Frame TypesN: Unknown script element OnNowhere") == 1);
    Run("for _, f in ipairs({ TypesA, TypesB, TypesF, TypesM, TypesN }) do local a, b = RunType(f, 'OnStirred', 4, 'five'), RunType(f, 'onmodelstirred') LOG = LOG .. a .. b .. ' ' end");
    CHECK(Says(TypesLog(), "TypesA:4five 10 TypesB:4five 10 TypesF=4,five 10 TypesM! 01 00 "));

    Run("TypesP = CreateFrame('Frame', 'TypesP') T_READ = tostring(TypesP:HasScript('OnStirred')) .. tostring(TypesP:GetScript('OnStirred')) .. RunType(TypesP, 'OnStirred', 1, 2, 3)");
    CHECK(Says(String("T_READ"), "1nil0") && Kept("TypesP") == 0);

    // Hooked with nothing there, then over it; read; taken off.
    Run("TypesP:HookScript('OnStirred', TypesFunction) T_SAME = tostring(TypesP:GetScript('onSTIRRED') == TypesFunction) RunType(TypesP, 'OnStirred', 1) TypesP:HookScript('OnStirred', function(self, x) LOG = LOG .. 'hook' .. x .. ' ' end) RunType(TypesP, 'OnStirred', 2)");
    CHECK(String("T_SAME") == "true" && Says(TypesLog(), "TypesP=1 TypesP=2 hook2 ") && Kept("TypesP") == 1);
    Run("TypesP:SetScript('OnStirred', nil) T_READ = tostring(TypesP:HasScript('OnStirred')) .. tostring(TypesP:GetScript('OnStirred')) .. RunType(TypesP, 'OnStirred')");
    CHECK(Says(String("T_READ"), "1nil0") && Number("ERRS") == 0);

    // The client's own on a button, the declared one on a model, by the same name.
    Run("TypesModel = CreateFrame('Model', 'TypesModel') TypesButton = CreateFrame('Button', 'TypesButton') for _, f in ipairs({ TypesModel, TypesButton }) do f:SetScript('OnClick', TypesFunction) end T_READ = RunType(TypesModel, 'OnClick') .. RunType(TypesButton, 'OnClick') TypesButton:Click()");
    CHECK(Says(String("T_READ"), "10") && Says(TypesLog(), "TypesModel= TypesButton=LeftButton,false ") && Kept("TypesButton") == 0);

    Case("script types: the call");
    lua_State* L = FrameScript_GetContext();
    const int top = lua_gettop(L);
    const uint64_t frame = WidgetOfGlobal("TypesF");
    // A count the stack does not hold leaves it as it is; the other refusals take the arguments.
    lua_pushnumber(L, 1);
    CHECK(!s_widgets.run_script(frame, "OnStirred", top + 2) && !s_widgets.run_script(frame, "OnStirred", -1) && lua_gettop(L) == top + 1);
    CHECK(!s_widgets.run_script(frame, "OnShow", 1) && lua_gettop(L) == top);

    for (const uint64_t other : { uint64_t(0), frame + 1 }) {
        lua_pushnumber(L, 1);
        CHECK(!s_widgets.run_script(other, "OnStirred", 1) && !s_widgets.run_script(other, nullptr, 0) && lua_gettop(L) == top);
    }

    lua_checkstack(L, 100);

    for (const int count : { 99, 100 }) {
        for (int i = 0; i < count; i++) {
            lua_pushnumber(L, i);
        }

        CHECK(s_widgets.run_script(frame, "OnStirred", count) == (count == 99) && lua_gettop(L) == top);
    }

    std::thread([frame] { CHECK(!s_widgets.run_script(frame, "OnStirred", 0)); }).join();
    CHECK(Count(TypesLog(), "TypesF=0,1,2,") == 1 && Number("ERRS") == 0);

    // An error is one of the interface. The script changes its own, adds another type, and runs itself inside.
    Run("TypesP:SetScript('OnStirred', function(self, depth) if depth < 3 then RunType(self, 'OnStirred', depth + 1) end self:SetScript('OnStirred', nil) self:SetScript('OnTypesSoon', TypesFunction) self:SetScript('OnTypesLate', TypesFunction) collectgarbage() LOG = LOG .. depth error('stirred') end) T_READ = RunType(TypesP, 'OnStirred', 1) .. RunType(TypesP, 'OnStirred', 1) .. RunType(TypesP, 'OnTypesSoon', 7)");
    CHECK(Says(String("T_READ"), "101") && Says(TypesLog(), "321TypesP=7 ") && Number("ERRS") == 3 && Kept("TypesP") == 3);

    // The frame is destroyed inside its own script; the one below it too.
    Run("TypesGone = CreateFrame('Frame', 'TypesGone') TypesInner = CreateFrame('Frame', 'TypesInner', TypesGone) for _, f in ipairs({ TypesGone, TypesInner }) do f:SetScript('OnStirred', function(self, x) Destroy(TypesGone) collectgarbage() LOG = LOG .. 'gone' .. x end) end");
    const uint64_t gone = WidgetOfGlobal("TypesGone");
    const uint64_t inner = WidgetOfGlobal("TypesInner");
    lua_pushnumber(L, 5);
    CHECK(s_widgets.run_script(inner, "OnStirred", 1) == 1 && lua_gettop(L) == top && !s_widgets.alive(gone) && !s_widgets.alive(inner) && Says(TypesLog(), "gone5") && !s_widgets.run_script(gone, "OnStirred", 0));
    CHECK(Number("ERRS") == 3);
}

static void TypeEndCases() {
    Case("script types: a function that is replaced, or whose frame is destroyed, is let go");
    LoginScreens login;
    PutTypeScripts();
    Run("WEAK = setmetatable({}, { __mode = 'k' }) function Left() collectgarbage() collectgarbage() local n = 0 for _ in pairs(WEAK) do n = n + 1 end return n end function Give(frame) local f = function() end WEAK[f] = 1 frame:SetScript('OnStirred', f) end TypesKeeps = CreateFrame('Frame', 'TypesKeeps') TypesGoes = CreateFrame('Frame', 'TypesGoes') Give(TypesKeeps) Give(TypesGoes)");
    Run("T_LEFT = Left()");
    CHECK(Number("T_LEFT") == 2);
    Run("TypesKeeps:SetScript('OnStirred', TypesFunction) T_LEFT = Left()");
    CHECK(Number("T_LEFT") == 1);
    Run("Destroy(TypesGoes) T_LEFT = Left()");
    CHECK(Number("T_LEFT") == 0 && Number("ERRS") == 0);
}

static void TypeTaintCases() {
    Case("script types: the taint of who gave the script, on protected frames too");
    LoginScreens login;
    PutTypeScripts();
    Run("TypesOwn = CreateFrame('Frame', 'TypesOwn') TypesHooked = CreateFrame('Frame', 'TypesHooked') TypesAddon = CreateFrame('Frame', 'TypesAddon') TypesOwn:SetScript('OnStirred', function() LOG = LOG .. ClientTaint() .. ' ' end) TypesHooked:SetScript('OnStirred', function() LOG = LOG .. ClientTaint() .. ' ' end)");
    Run("TypesHooked:HookScript('OnStirred', function() LOG = LOG .. ClientTaint() .. ' ' end) TypesAddon:SetScript('OnStirred', function() LOG = LOG .. ClientTaint() .. ' ' end)", "Addon");

    for (const char* taint : { static_cast<const char*>(nullptr), "Addon" }) {
        Taint found = TaintNow();
        const Taint before = found;
        found.tainted = taint;
        TaintSet(found);

        for (const char* name : { "TypesOwn", "TypesHooked", "TypesAddon" }) {
            const uint64_t frame = WidgetOfGlobal(name);
            CHECK(s_widgets.run_script(frame, "OnStirred", 0) == 1 && SameTaint(TaintNow(), found));
        }

        TaintSet(before);
        CHECK(Says(TypesLog(), "none none Addon Addon "));
    }

    // An addon has a script of the client run, which raises: an argument of the addon taints it, one of the extension does not.
    Run("TypesOwn:SetScript('OnStirred', function(self, x) INSIDE = ClientTaint() .. x .. CollectorRuns() error('stirred') end)");

    for (const bool isOwn : { false, true }) {
        Run(std::string("INSIDE = nil local before = Threshold() local answer = ") + (isOwn ? "RunOwnType(TypesOwn, 'OnStirred')" : "RunType(TypesOwn, 'OnStirred', 7)") + " local after = Threshold() AFTER = answer .. ClientTaint() .. tostring(before == after and before > 0)", "Addon");
        CHECK(Says(String("INSIDE"), isOwn ? "none70" : "Addon70") && Says(String("AFTER"), "1Addontrue") && Number("ERRS") == 1 && !TaintNow().tainted);
        Run("ERRS = 0");
    }

    // The rules of a protected frame are those of the client's own names: the same answers, the same taint.
    Run("TypesSafe = CreateFrame('Frame', 'TypesSafe')");
    CSimpleFrame* safe = ExtensionTables::WidgetFrame(WidgetOfGlobal("TypesSafe"));
    safe->SetProtected();

    for (const uint32_t allowed : { 1, 0 }) {
        login.top->m_allowProtectedActions = allowed;

        for (const char* taint : { static_cast<const char*>(nullptr), "Addon" }) {
            std::string answers[2];

            for (int own = 0; own < 2; own++) {
                const std::string name = own ? "'OnShow'" : "'OnStirred'";
                Run("local a = pcall(TypesSafe.SetScript, TypesSafe, " + name + ", TypesFunction) local b = pcall(TypesSafe.HookScript, TypesSafe, " + name + ", function() end) T_ANSWER = tostring(a) .. tostring(b)", taint);
                Run("local f = TypesSafe:GetScript(" + name + ") T_ANSWER2 = type(f) .. ' ' .. ClientTaint()");
                FrameScript_Object::ScriptData data;
                const char* kept = safe->FindScript(own ? "OnShow" : "OnStirred", data)->m_tainted;
                answers[own] = String("T_ANSWER") + ' ' + String("T_ANSWER2") + ' ' + (kept ? kept : "none");
            }

            CHECK(Says(answers[0], answers[1]) && answers[0].starts_with("truetrue function"));
        }
    }

    CHECK(Number("ERRS") == 0);
}

// ---- The DLL goes

static void ForgetCases(const std::wstring& folder) {
    Case("login: all is as before once the host is gone");
    ExtensionTables::Publish();
    CHECK(Ecs::ExtensionHostLoadFile((folder + L"\\host_drawing.dll").c_str()));
    int told = 0;
    s_onClosing = [&]() { told++; };
    s_onSized = [&](uint64_t) { told++; };
    s_interface.set_login_tooltip(1);
    s_interface.set_login_closing(OnClosing);
    s_widgets.set_tooltip_sized(OnSized);
    s_onEnded = [&](uint64_t) { told++; };
    s_widgets.set_ended(OnEnded);
    const uint32_t tool = 100;
    CHECK(ExtensionTables::g_spells.set_held_tools(&tool, 1) == 1 && ExtensionTables::g_heldTools == 1 && ExtensionTables::g_spells.set_replacements(1) == 1 && ExtensionTables::g_spells.set_attack_policy(EXT_ATTACK_KEEP_ASKED) == 1);
    const double factor = 2.0;
    const ext_amount_factors factors = { sizeof(factors), 0, &factor, 1, nullptr, nullptr };
    CHECK(ExtensionTables::g_amounts.set_factors(&factors) == 1 && Amounts::Shown(Amounts::Kind::Damage, 5.0) == 10.0);
    const auto writeName = [](uint32_t, const char*, int32_t, char*, uint32_t) { return 0; };
    CHECK(ExtensionTables::g_amounts.set_enchantment_text(writeName) == 1 && ExtensionTables::g_enchantmentText);
    const auto change = [](ext_effect_points*) { return 0; };
    CHECK(ExtensionTables::g_amounts.set_effect_points(change) == 1 && ExtensionTables::g_effectPoints);
    {
        LoginScreens login;
        CHECK(Load({ "Interface\\FrameXML\\Tooltip.xml" }) == Loaded({ 1, 0 }));
        CHECK(WidgetOfGlobal("LoginOwner") != 0);
        PutTypeScripts();
        Run("LoginOwner:SetScript('OnStirred', TypesFunction) T_READ = RunType(LoginOwner, 'OnStirred')");
        CHECK(Number("T_READ") == 1 && Says(TypesLog(), "LoginOwner= "));
        const uint64_t owner = WidgetOfGlobal("LoginOwner");
        const CSimpleFrame* const apart = ExtensionTables::WidgetFrame(owner);
        CHECK(s_widgets.set_mouse(owner, EXT_MOUSE_NO_MOTION, 1) == 1 && CSimpleFrame::s_mouseApartFrames == 1 && apart->m_mouseFlags && apart->m_passedButtons);
        Ecs::ExtensionHostStop();
        CHECK(!CSimpleFrame::s_mouseApartFrames && !apart->m_mouseFlags && !apart->m_passedButtons && !s_widgets.set_mouse(owner, EXT_MOUSE_NO_MOTION, 1));
        // The script stays, and the interface in place can still set and read it; nobody runs it, nor declares another.
        CHECK(!Declare("Frame", "OnTypesGone") && !s_widgets.run_script(owner, "OnStirred", 0) && !ExtensionTables::AreScriptsDeclared() && !ExtensionTables::g_loadWork);
        Run("T_SAME = tostring(LoginOwner:GetScript('OnStirred') == TypesFunction) LoginOwner:HookScript('OnStirred', type) LoginOwner:SetScript('OnStirred', nil)");
        CHECK(String("T_SAME") == "true" && TypesLog().empty());
        CHECK(!ExtensionTables::g_heldTools && !ExtensionTables::g_spells.set_held_tools(nullptr, 0) && !s_widgets.set_ended(OnEnded));
        CHECK(!ExtensionTables::g_readReplacements && !ExtensionTables::g_spells.set_replacements(1) && !ExtensionTables::g_spells.replacement(1) && !ExtensionTables::g_spells.set_replacements_changed(nullptr));
        CHECK(!ExtensionTables::g_attackPolicy && !ExtensionTables::g_spells.set_attack_policy(EXT_ATTACK_KEEP_ASKED) && !ExtensionTables::g_attackPolicy);
        CHECK(Amounts::Shown(Amounts::Kind::Damage, 5.0) == 5.0 && !Amounts::g_multiplied && !ExtensionTables::g_amounts.set_factors(&factors) && !Amounts::g_multiplied);
        CHECK(!ExtensionTables::g_enchantmentText && !ExtensionTables::g_amounts.set_enchantment_text(writeName) && !ExtensionTables::g_enchantmentText);
        CHECK(!ExtensionTables::g_effectPoints && !ExtensionTables::g_amounts.set_effect_points(change) && !ExtensionTables::g_effectPoints);
        CHECK(!ExtensionTables::g_loginTooltip && !ExtensionTables::g_tooltipSized);
        CHECK(Load({ "Interface\\FrameXML\\A.lua" }) == Loaded({ 0, 77 }) && !s_interface.set_login_tooltip(1) && !s_interface.set_login_closing(OnClosing));
        CHECK(!s_widgets.mouse_focus() && !s_widgets.tooltip_line(1, 1, 0) && !s_widgets.set_tooltip_sized(OnSized) && Says(List("Login"), "0"));
        // The tooltip of these login screens lives on.
        Run("LoginTip:SetOwner(LoginOwner, 'ANCHOR_RIGHT') LoginTip:SetText('Title') LoginTip:Show()");
        CHECK(Number("ERRS") == 0);
    }
    CHECK(told == 0 && CGTooltip::s_metatable == LUA_NOREF && !ExtensionTables::g_loginTooltipOpen && !LoadListener::g_archivesOnly);
    { LoginScreens login; CHECK(!HasTooltips() && !CSimpleFrame::s_findDeclaredScript); }
}

// ---- The files of the test

static void MakeFiles() {
    Packed("Interface\\GlueXML\\Login.toc", "Login.lua\n");
    Packed(s_code, "SEEN = '' TABLES = {}");
    Packed("Login\\Packed.txt", "packed");
    Packed("Login\\Both.txt", "folder");
    Packed("Login\\Sub\\One.txt", "1");
    Put("Login\\Loose.txt", "loose");
    CreateDirectoryW(L"login.MPQ\\Login\\\u00E9", nullptr);
    HANDLE accent = CreateFileW(L"login.MPQ\\Login\\\u00E9t\u00E9.txt", GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    CHECK(accent != INVALID_HANDLE_VALUE && CloseHandle(accent));

    // What each file saw: its name, how many values it got, the first one.
    auto sees = [](const std::string& name) {
        return "SEEN = SEEN .. '" + name + " ' .. select('#', ...) .. ' ' .. tostring((...)) .. ' ' local _, t = ... if t then t.count = (t.count or 0) + 1 tinsert(TABLES, t) end";
    };
    Packed("Interface\\FrameXML\\A.lua", sees("A"));
    Packed("Interface\\FrameXML\\B.lua", sees("B"));
    Packed("Interface\\FrameXML\\C.lua", sees("C"));
    Packed("Interface\\FrameXML\\C.xml", Ui("<Script file=\"C.lua\"/>"));
    Packed("Interface\\FrameXML\\B.xml", Ui("<Script file=\"B.lua\"/><Include file=\"C.xml\"/><Frame name=\"LoginB\"/>"));
    Packed("Interface\\FrameXML\\Raises.lua", "error('raised here')");
    Packed("Interface\\FrameXML\\Syntax.lua", "this is not lua");
    Packed("Interface\\FrameXML\\NoXml.xml", "<Ui><Frame></Ui>");
    Packed("Interface\\FrameXML\\Names.xml", Ui("<Script file=\"Raises.lua\"/><Script file=\"Missing.lua\"/><Include file=\"Missing.xml\"/><Frame name=\"LoginBad\"><Scripts><OnLoad>error('in OnLoad')</OnLoad></Scripts></Frame>"));
    const std::string stirred = "<OnStirred>LOG = LOG .. self:GetName() .. ':' .. x .. y .. ' '</OnStirred>";
    const std::string modelStirred = "<OnModelStirred>LOG = LOG .. self:GetName() .. '! '</OnModelStirred>";
    Packed("Interface\\FrameXML\\Types.xml", Ui("<Frame name=\"TypesTemplate\" virtual=\"true\"><Scripts>" + stirred + "</Scripts></Frame><Frame name=\"TypesA\" inherits=\"TypesTemplate\"/><Button name=\"TypesB\" inherits=\"TypesTemplate\"/><Frame name=\"TypesF\"><Scripts><OnStirred function=\"TypesFunction\"/></Scripts></Frame><Model name=\"TypesM\"><Scripts>" + modelStirred + "</Scripts></Model><Button name=\"TypesN\"><Scripts>" + modelStirred + "<OnNowhere>x()</OnNowhere></Scripts></Button>"));
    Packed("Interface\\FrameXML\\Large.lua", "LARGE = string.rep('x', 100000)");
    Packed("Interface\\FrameXML\\Collector.lua", "COLLECTOR = CollectorRuns()");
    Packed("Interface\\FrameXML\\Calls.lua", "BEFORE = ClientTaint() Replaced() AFTER = ClientTaint()");
    const std::string loose = "<Script file=\"..\\AddOns\\Loose\\Loose.lua\"/><Include file=\"..\\AddOns\\Loose\\Loose.xml\"/>";
    Packed("Interface\\FrameXML\\Leaves.lua", "LEFT = (LEFT or 0) + (pcall(RaiseInPlace) and 100 or 1)");
    Packed("Interface\\FrameXML\\LeavesInner.xml", Ui("<Script file=\"Leaves.lua\"/>" + loose));
    Packed("Interface\\FrameXML\\Leaves.xml", Ui("<Script file=\"Leaves.lua\"/>" + loose + "<Include file=\"LeavesInner.xml\"/>" + loose + "<Frame><Scripts><OnLoad>LEFT = LEFT + (pcall(RaiseInPlace) and 100 or 1)</OnLoad></Scripts></Frame>" + loose + "<Script file=\"A.lua\"/>"));
    Packed("Interface\\FrameXML\\Clean.lua", "CLEAN = ClientTaint()");
    Packed("Interface\\FrameXML\\Nests.lua", "local addon = ... local a, f = LoadFiles('Inner', 'Interface\\\\FrameXML\\\\A.lua', 'Interface\\\\FrameXML\\\\B.xml') SEEN = SEEN .. 'after ' .. a .. ' ' .. f .. ' ' .. addon .. ' '");
    Packed("Interface\\FrameXML\\Deep.lua", "DEEP = DEEP + 1 local a = LoadFiles(nil, 'Interface\\\\FrameXML\\\\Deep.lua') ANSWERS = ANSWERS .. a .. ' '");
    Packed("Interface\\FrameXML\\Ends.lua", "EndLogin() SEEN = SEEN .. 'ends ' .. strjoin(' ', LoadFiles(nil, 'Interface\\\\FrameXML\\\\A.lua')) .. ' '");

    Packed("Interface\\FrameXML\\Virtual.xml", Ui("<Frame name=\"LoginTemplate\" virtual=\"true\"><Frames><Frame name=\"$parentChild\"><Scripts><OnLoad>if not NESTED then NESTED = 1 SEEN = SEEN .. 'child ' .. strjoin(' ', LoadFiles(nil, 'Interface\\\\FrameXML\\\\Inside.xml')) .. ' ' .. OTHER .. ' after ' end</OnLoad></Scripts></Frame></Frames></Frame><Frame name=\"LoginOuter\" inherits=\"LoginTemplate\"/>"));
    Packed("Interface\\FrameXML\\Inside.xml", Ui("<Frame name=\"LoginOtherTemplate\" virtual=\"true\"><Frames><Frame name=\"$parentChild\"/></Frames></Frame><Frame name=\"LoginOther\" inherits=\"LoginOtherTemplate\"/><Frame name=\"LoginBusy\" inherits=\"LoginTemplate\"/><Script>OTHER = 'OtherTemplate'</Script>"));
    Packed("Interface\\FrameXML\\Again.xml", Ui("<Frame name=\"LoginAgain\" inherits=\"LoginTemplate\"/>"));
    Packed("Interface\\FrameXML\\OnLoadRaises.xml", Ui("<Frame name=\"LoginRaises\" virtual=\"true\"><Frames><Frame><Scripts><OnLoad>LoadFiles(nil, 'Interface\\\\FrameXML\\\\A.lua') error('after the load')</OnLoad></Scripts></Frame></Frames></Frame><Frame inherits=\"LoginRaises\"/>"));

    Packed("Interface\\AddOns\\Packed\\Packed.lua", "SEEN = SEEN .. 'packed addon ' LOOSE_FOUND = Exists('Login\\\\Loose.txt')");
    Packed("Interface\\AddOns\\Packed\\Names.xml", Ui("<Script file=\"..\\Loose\\Loose.lua\"/><Include file=\"..\\Loose\\Loose.xml\"/><Script file=\"..\\..\\..\\..\\Interface\\AddOns\\Loose\\Loose.lua\"/><Script file=\"Packed.lua\"/>"));
    Put("Interface\\AddOns\\Loose\\Loose.lua", "LOOSE_RAN = 1");
    Put("Interface\\AddOns\\Loose\\Loose.xml", Ui("<Script>LOOSE_RAN = 2</Script>"));

    std::string lines;

    for (const char* line : { "TextLeft1", "TextRight1", "TextLeft2", "TextRight2" }) {
        lines += std::string("<FontString name=\"$parent") + line + "\"/>";
    }

    Packed("Interface\\FrameXML\\Tooltip.xml", Ui("<Frame name=\"LoginOwner\"><Size x=\"50\" y=\"20\"/><Anchors><Anchor point=\"CENTER\"/></Anchors></Frame><GameTooltip name=\"LoginTipTemplate\" virtual=\"true\"><Layers><Layer level=\"ARTWORK\">" + lines + "</Layer></Layers></GameTooltip><GameTooltip name=\"LoginTip\" inherits=\"LoginTipTemplate\"/>"));
}

/// An archive with its list, looked at after the folder.
static System_SFile::ARCHIVEREC* MakeArchive() {
    System_SFile::ARCHIVEREC* archive = nullptr;
    CHECK(Toundra::Mopaq::SFileCreateArchive("listed.MPQ", 50, 0, &archive, nullptr) && archive);

    for (const char* name : { "Login\\BOTH.TXT", "Login\\InArchive.txt", "Login\\Sub\\Deep.txt", "View\\Login\\Viewed.txt", "View\\Login\\Seen\\Two.txt" }) {
        IOMopaqUnit* file = nullptr;
        CHECK(Toundra::Mopaq::SFileCreateFile(archive, name, 1, 0, &file) && file && Toundra::Mopaq::SFileWriteFile(file, "a", 1) && Toundra::Mopaq::SFileCloseFile(file));
    }

    CHECK(Toundra::Mopaq::SFileCloseArchive(archive));
    archive = nullptr;
    CHECK(Toundra::Mopaq::SFileOpenArchive("listed.MPQ", 50, 0, &archive) && archive);
    return archive;
}

void LoginCases(const std::wstring& folder) {
    CGxDevice* device = g_theGxDevicePtr;
    g_theGxDevicePtr = new SilentDevice();
    ExtensionTables::Publish();
    CHECK(s_interface.struct_size == 88 && s_widgets.struct_size == 216);
    MakeFiles();
    System_SFile::ARCHIVEREC* listed = MakeArchive();
    System_SFile::ARCHIVEREC* view = nullptr;
    CHECK(Toundra::Mopaq::SFileOpenArchiveView(listed, "View", 60, &view) && view);
    SArchive* packed = nullptr;
    CHECK(SFile::OpenArchive("login.MPQ", 200, 0, &packed) && packed);
    FrameXML_RegisterDefault();

    FilesCases();
    LoadCases();
    GameCases();
    TooltipCases();
    EndedCases();
    DeclareCases();
    TypeUseCases();
    TypeEndCases();
    TypeTaintCases();
    ForgetCases(folder);

    FrameXML_ClearFactories();
    SFile::CloseArchive(packed);
    Toundra::Mopaq::SFileCloseArchive(view);
    Toundra::Mopaq::SFileCloseArchive(listed);
    g_theGxDevicePtr = device;
}
