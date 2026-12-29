#include "game/extensions/Common.h"
#include "engine/base/Status.h"
#include "engine/storm/crypto/MD5.h"
#include "engine/ui/script/FrameScript.h"
#include "engine/ui/xml/FrameXML.h"
#include "engine/ui/xml/LoadListener.h"
#include "engine/ui/xml/XMLTree.h"
#include "game/ecs/Ecs.h"
#include "game/ui/tooltips/Tooltip.h"
#include "third-party/lua-5.1/src/lgc.h"
#include "third-party/lua-5.1/src/lstate.h"
#include <algorithm>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

// The table "interface": global functions of the DLL, event names added to those of the client, a notice around each
// load, scripts run as the code of the client, files loaded in the login screens and in the game, and what an extension
// may do on the login screens alone: have tooltips, and be told of their end.

namespace ExtensionTables {
    bool g_eventNames;
    bool g_loadWork;
    bool g_loginTooltip;
    bool g_loginTooltipOpen;

    // One name a DLL registered: a global, or the entry of a global table when it is written "Table.Name".
    struct Function : HostFunction {
        size_t dot = std::string::npos; // the place of the dot in the name
        bool refused = false;           // the log was told, in this context, that the global is not a table
    };

    static std::unordered_map<std::string, std::unique_ptr<Function>> s_functions;
    static std::vector<Function*> s_order; // in the order of their first registration
    static void (*s_eventNames)(uint32_t where, const char* const** names, uint32_t* count);
    static void (*s_load)(uint32_t where, int after, const char* toc, const char* addon);
    static std::set<std::string> s_addedNames; // the event table keeps pointers into it: nothing is ever removed
    static std::vector<const char*> s_names;

    void RefreshLoadWork() {
        g_eventNames = s_eventNames != nullptr;
        g_loadWork = s_load != nullptr || AreScriptsDeclared();

        for (const Function* function : s_order) {
            if (function->fn) {
                g_loadWork = true;
            }
        }
    }

    // ---- Functions

    // What Lua calls for every function of the DLL. A script error jumps over this frame: no destructor here.
    static int Dispatch(lua_State* L) {
        HostFunction* function = static_cast<HostFunction*>(lua_touserdata(L, lua_upvalueindex(1)));

        // Most functions of the tables allocate with the collector stopped. A script that does nothing but call them
        // would never give it a turn: it has one here, before anything of the DLL runs, and a finalizer that raises is
        // an error of that script, as in any function of the client that allocates.
        luaC_checkGC(L);

        if (!function->fn || static_cast<double>(function->generation) != lua_tonumber(L, lua_upvalueindex(2))) {
            lua_pushfstring(L, "the function %s of an extension is no longer there", function->name.c_str());
            return RaiseAtScript(L, lua_tostring(L, -1));
        }

        int results = CallHost(L, function->fn, function->user);

        if (results < 0) {
            if (lua_gettop(L) == 0) {
                lua_pushstring(L, "error without a value");
            }

            return lua_error(L);
        }

        if (results > lua_gettop(L)) {
            return RaiseAtScript(L, "a function of the extension host answered more results than its stack holds");
        }

        return results;
    }

    void PushHostFunction(lua_State* L, const HostFunction& function) {
        lua_pushlightuserdata(L, const_cast<HostFunction*>(&function));
        lua_pushnumber(L, static_cast<double>(function.generation));
        lua_pushcclosure(L, Dispatch, 2);
    }

    // Pushes the table that holds the function, then its key there. Read raw: no metatable has a say. False, with one
    // value pushed, when the global is not a table; one that is absent is made when `make` is set.
    static bool PushPlace(lua_State* L, const Function& function, bool make) {
        const char* name = function.name.c_str();

        if (function.dot == std::string::npos) {
            lua_pushvalue(L, LUA_GLOBALSINDEX);
            lua_pushstring(L, name);
            return true;
        }

        lua_pushlstring(L, name, function.dot);
        lua_rawget(L, LUA_GLOBALSINDEX);

        if (make && lua_type(L, -1) == LUA_TNIL) {
            lua_settop(L, -2);
            lua_createtable(L, 0, 1);
            lua_pushlstring(L, name, function.dot);
            lua_pushvalue(L, -2);
            lua_rawset(L, LUA_GLOBALSINDEX);
        }

        if (lua_type(L, -1) != LUA_TTABLE) {
            return false;
        }

        lua_pushstring(L, name + function.dot + 1);
        return true;
    }

    enum class Written { NoMemory, NoTable, Done };

    struct PlaceWork {
        const Function* function;
        Written written;
        bool ours;
    };

    static void OursBody(lua_State* L, void* user) {
        PlaceWork* work = static_cast<PlaceWork*>(user);

        if (!lua_checkstack(L, 6) || !PushPlace(L, *work->function, false)) {
            return;
        }

        lua_rawget(L, -2);

        if (lua_tocfunction(L, -1) == Dispatch) {
            lua_getupvalue(L, -1, 1);
            work->ours = lua_touserdata(L, -1) == work->function;
        }
    }

    static void WriteBody(lua_State* L, void* user) {
        PlaceWork* work = static_cast<PlaceWork*>(user);

        if (!lua_checkstack(L, 6)) {
            return;
        }

        if (!PushPlace(L, *work->function, work->function->fn != nullptr)) {
            work->written = Written::NoTable;
            return;
        }

        if (work->function->fn) {
            PushHostFunction(L, *work->function);
        } else {
            lua_pushnil(L);
        }

        lua_rawset(L, -3);
        work->written = Written::Done;
    }

    // Runs one of the two as the code of the client: what is made and written is clean, a value of an addon that is
    // read taints nothing, and no finalizer runs.
    static PlaceWork AtPlace(lua_State* L, const Function& function, void (*body)(lua_State* L, void* user)) {
        PlaceWork work = { &function, Written::NoMemory, false };
        Taint found = TaintSetAside();
        int top = lua_gettop(L);
        Guarded(L, body, &work);
        lua_settop(L, top);
        TaintSet(found);
        return work;
    }

    static void WriteAll(lua_State* L) {
        for (Function* function : s_order) {
            if (!function->fn) {
                continue;
            }

            bool refused = AtPlace(L, *function, WriteBody).written == Written::NoTable;

            if (refused && !function->refused) {
                std::string line = "interface: " + function->name + " is not written: the global " + function->name.substr(0, function->dot) + " is not a table";
                Ecs::ExtensionHostLog(EXT_LOG_ERROR, line.c_str());
            }

            function->refused = refused;
        }
    }

    static void ContextMade(lua_State* L) {
        for (Function* function : s_order) {
            function->refused = false;
        }

        WriteAll(L);
    }

    static int ApiRegisterFunction(const char* name, ext_lua_fn fn, void* user) {
        if (!OnMainThread() || !name || !*name) {
            return 0;
        }

        std::string text = name;
        size_t dot = text.find('.');

        // One dot at most, with a text on each side.
        if (dot != std::string::npos && (dot == 0 || dot + 1 == text.size() || text.find('.', dot + 1) != std::string::npos)) {
            return 0;
        }

        auto found = s_functions.find(text);

        if (found == s_functions.end()) {
            if (!fn) {
                return 0;
            }

            auto function = std::make_unique<Function>();
            function->name = text;
            function->dot = dot;
            s_order.push_back(function.get());
            found = s_functions.emplace(text, std::move(function)).first;
        }

        Function& function = *found->second;

        if (!fn && !function.fn) {
            return 0;
        }

        lua_State* L = FrameScript_GetContext();
        // A removal leaves a global that a script has since put something else into.
        bool write = L && (fn || AtPlace(L, function, OursBody).ours);
        HostFunction before = function;

        function.fn = fn;
        function.user = user;
        function.generation++;

        if (write && AtPlace(L, function, WriteBody).written != Written::Done && fn) {
            // Nothing was written: what a script holds under this name goes on as before.
            function.fn = before.fn;
            function.user = before.user;
            function.generation = before.generation;
            return 0;
        }

        RefreshLoadWork();
        return 1;
    }

    // ---- Events

    static void ApiSetEventNames(void (*fn)(uint32_t where, const char* const** names, uint32_t* count)) {
        if (OnMainThread()) {
            s_eventNames = fn;
            RefreshLoadWork();
        }
    }

    void EventNamesWork(uint32_t where, const char**& names, uint32_t& count) {
        if (!s_eventNames || !OnMainThread()) {
            return;
        }

        const char* const* asked = names;
        uint32_t askedCount = count;
        s_eventNames(where, &asked, &askedCount);

        if (asked == names && askedCount == count) {
            return;
        }

        bool follows = asked && askedCount >= count && askedCount <= 0x10000;

        for (uint32_t i = 0; follows && i < count; i++) {
            follows = asked[i] == names[i];
        }

        if (!follows) {
            Ecs::ExtensionHostLog(EXT_LOG_ERROR, "interface: the event names of the extension host are refused: the names of the client come first, unmoved, and the table only grows");
            return;
        }

        s_names.assign(asked, asked + count);

        for (uint32_t i = count; i < askedCount; i++) {
            const char* name = asked[i];
            s_names.push_back(name && *name ? s_addedNames.emplace(name).first->c_str() : nullptr);
        }

        names = s_names.data();
        count = askedCount;
    }

    static int32_t ApiEventIndex(const char* name, int32_t hint) {
        return OnMainThread() ? FrameScript_GetEventIndex(name, hint) : -1;
    }

    struct Signal {
        lua_State* L;
        uint32_t index;
        int count;
    };

    static void SignalBody(void* user) {
        const Signal* signal = static_cast<const Signal*>(user);
        FrameScript_SignalEvent(signal->index, signal->L, signal->count);
    }

    static void ApiSignalEvent(void* state, uint32_t index, int count) {
        lua_State* L = static_cast<lua_State*>(state);

        if (!OnMainThread() || !L || L != FrameScript_GetContext()) {
            return;
        }

        if (index >= FrameScript_GetEventCount() || count < 1 || count > lua_gettop(L)) {
            return;
        }

        Signal signal = { L, index, count };
        RunScripts(SignalBody, &signal);
    }

    // ---- Loads

    static void ApiSetLoad(void (*fn)(uint32_t where, int after, const char* toc, const char* addon)) {
        if (OnMainThread()) {
            s_load = fn;
            RefreshLoadWork();
        }
    }

    struct LoadNotice {
        uint32_t where;
        bool after;
        const char* toc;
        const char* addon;
    };

    static void LoadBody(void* user) {
        LoadNotice* notice = static_cast<LoadNotice*>(user);
        s_load(notice->where, notice->after, notice->toc, notice->addon);
    }

    void InterfaceLoadWork(uint32_t where, bool after, const char* toc, const char* addon) {
        if (!OnMainThread()) {
            return;
        }

        lua_State* L = FrameScript_GetContext();

        // The client has registered its own functions by now: a name it shares with the DLL ends as the one of the DLL.
        if (!after && L && where != EXT_INTERFACE_ADDON) {
            WriteAll(L);
        }

        if (s_load) {
            // The loader passes values to the files by their place on the stack: what the DLL left there goes.
            int top = L ? lua_gettop(L) : 0;
            LoadNotice notice = { where, after, toc, where == EXT_INTERFACE_ADDON ? addon : nullptr };
            RunAside(LoadBody, &notice);

            if (L && L == FrameScript_GetContext()) {
                lua_settop(L, top);
            }
        }

        if (!after && where != EXT_INTERFACE_ADDON) {
            ScriptTypesServe();
        }
    }

    static void ApiExecute(const char* source, const char* name) {
        if (!OnMainThread() || !source || !FrameScript_GetContext()) {
            return;
        }

        // Whatever a script raises is caught in there.
        Taint found = TaintSetAside();
        FrameScript_Execute(source, name ? name : "extension", nullptr);
        TaintSet(found);
        AsideKeep();
    }

    // ---- The files of an extension, and the login screens

    static const uint32_t MOST_FILES = 1024;
    static const int DEEPEST_LOAD = 8;

    // Which interface is there, and lets an extension load files into it: one at most.
    static bool s_loginOpen;
    static bool s_gameOpen;
    static void (*s_loginClosing)();
    static bool s_tooltipRegistered; // the type is registered by the login screens in place, not by the game
    static int s_loads;              // how many calls of load_files run, one inside the other

    // The table each addon of an extension was given in this context, in the registry of Lua, by its name in small letters.
    static std::unordered_map<std::string, int> s_addonTables;

    static bool TakesFiles() {
        return s_loginOpen || s_gameOpen;
    }

    void GameOpened() {
        s_gameOpen = true;
    }

    void GameClosing() {
        s_gameOpen = false;
        SpeakerGiveBack();
    }

    void LoginOpened() {
        s_loginOpen = true;
    }

    static void LoginClosingBody(void*) {
        s_loginClosing();
    }

    void LoginClosing() {
        if (!s_loginOpen) {
            return;
        }

        s_loginOpen = false;

        if (s_loginClosing && OnMainThread()) {
            RunFunction("interface", "set_login_closing", LoginClosingBody, nullptr);
        }
    }

    static int ApiSetLoginClosing(void (*fn)(void)) {
        if (!OnMainThread()) {
            return 0;
        }

        s_loginClosing = fn;
        return 1;
    }

    static int ApiSetLoginTooltip(int on) {
        if (!OnMainThread()) {
            return 0;
        }

        g_loginTooltip = on != 0;
        return 1;
    }

    void LoginTooltipOpenWork() {
        // The game registers the type for good: it is there after a stay in the world, and its methods are not.
        s_tooltipRegistered = FrameXML_RegisterFactory("GameTooltip", CGTooltip::Create, false) != 0;
        CGTooltip::CreateGeneralScriptMetaTable();
        g_loginTooltipOpen = true;
    }

    void LoginTooltipCloseWork() {
        CGTooltip::DestroyScriptMetaTable();

        if (s_tooltipRegistered) {
            FrameXML_UnregisterFactory("GameTooltip");
        }

        s_tooltipRegistered = false;
        g_loginTooltipOpen = false;
    }

    // A name of a file of the interface, in ASCII, that leads nowhere else.
    static bool IsInterfaceFile(const char* name) {
        size_t length = strlen(name);

        if (length < 5 || length >= 260 || _strnicmp(name, "Interface\\", 10) || strstr(name, "..") || strchr(name, ':')) {
            return false;
        }

        if (std::any_of(name, name + length, [](char c) { return static_cast<uint8_t>(c) >= 0x80; })) {
            return false;
        }

        return !_stricmp(name + length - 4, ".lua") || !_stricmp(name + length - 4, ".xml");
    }

    struct TableWork {
        int ref; // LUA_NOREF: the addon has none yet
        bool found;
    };

    // Pushes the table of an addon, a new one the first time.
    static void AddonTableBody(lua_State* L, void* user) {
        TableWork* work = static_cast<TableWork*>(user);

        // Room for what the loader pushes above it for a file, too.
        if (!lua_checkstack(L, 8)) {
            return;
        }

        if (work->ref == LUA_NOREF) {
            lua_createtable(L, 0, 0);
            lua_pushvalue(L, -1);
            work->ref = luaL_ref(L, LUA_REGISTRYINDEX);
        } else {
            lua_rawgeti(L, LUA_REGISTRYINDEX, work->ref);
        }

        work->found = true;
    }

    static std::string SmallLetters(std::string name) {
        std::ranges::transform(name, name.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; });
        return name;
    }

    struct FileWork {
        const char* file;
        const char* addon;
        MD5_CTX* md5;
        CStatus* status;
        bool loaded;
    };

    static void FileBody(void* user) {
        FileWork* work = static_cast<FileWork*>(user);
        work->loaded = FrameXML_ProcessFile(work->file, work->addon, work->md5, work->status) != 0;
    }

    static int ApiLoadFiles(const char* const* files, uint32_t count, const char* addon, uint32_t* failed) {
        if (!OnMainThread() || !TakesFiles() || !FrameScript_GetContext() || g_xmlCall || lua_tainted || (lua_hostaside && !TaintNow().mayLoad) || s_loads >= DEEPEST_LOAD) {
            return 0;
        }

        if (count > MOST_FILES || (count && !files)) {
            return 0;
        }

        for (uint32_t i = 0; i < count; i++) {
            if (!files[i] || !IsInterfaceFile(files[i])) {
                return 0;
            }
        }

        // The files run scripts: what the caller gave may not outlive them.
        std::vector<std::string> names(files, files + count);
        std::string addonName = addon ? addon : "";
        lua_State* L = FrameScript_GetContext();
        uint32_t closed = ContextsClosed();
        int top = lua_gettop(L);

        if (addon) {
            const std::string key = SmallLetters(addonName);
            const auto known = s_addonTables.find(key);
            TableWork table = { known == s_addonTables.end() ? LUA_NOREF : known->second, false };
            Taint found = TaintSetAside();
            Guarded(L, AddonTableBody, &table);
            TaintSet(found);

            if (!table.found) {
                lua_settop(L, top);
                return 0;
            }

            s_addonTables.insert_or_assign(key, table.ref);
        }

        MD5_CTX md5;
        MD5Init(&md5);
        bool archivesOnly = LoadListener::g_archivesOnly;
        s_loads++;
        uint32_t notLoaded = 0;

        for (const std::string& name : names) {
            // A file may have ended the interface, or its context: the others are not loaded.
            if (!TakesFiles() || closed != ContextsClosed()) {
                notLoaded++;
                continue;
            }

            // Again for each, whatever ran in the file before.
            LoadListener::g_archivesOnly = true;
            CStatus status;
            std::string text;
            FileWork work = { name.c_str(), addon ? addonName.c_str() : nullptr, &md5, &status, false };

            if (!RunAsLoader(FileBody, &work, text)) {
                work.loaded = false;
                Ecs::ExtensionHostLog(EXT_LOG_ERROR, ("interface: a script error ended the load of " + name + ": " + text).c_str());
            }

            if (!work.loaded) {
                notLoaded++;
            }

            if (status.m_highestSeverity > STATUS_INFO) {
                for (CStatus::STATUSENTRY* entry = status.m_statusList.Head(); entry; entry = status.m_statusList.Next(entry)) {
                    int severity = entry->severity == STATUS_INFO ? EXT_LOG_INFO : entry->severity == STATUS_WARNING ? EXT_LOG_WARNING : EXT_LOG_ERROR;
                    Ecs::ExtensionHostLog(severity, (std::string("interface: ") + entry->text).c_str());
                }
            }
        }

        LoadListener::g_archivesOnly = archivesOnly;

        if (--s_loads == 0) {
            XMLTree_Cleanup();
        }

        if (closed == ContextsClosed()) {
            lua_settop(L, top);
        }

        if (failed) {
            *failed = notLoaded;
        }

        return 1;
    }

    void InterfaceForget() {
        StopServing();

        // The closures stay in the scripts that hold them: they find no function and raise a script error.
        for (Function* function : s_order) {
            function->fn = nullptr;
            function->user = nullptr;
            function->generation++;
        }

        s_eventNames = nullptr;
        s_load = nullptr;
        s_loginClosing = nullptr;
        // The tooltips of the login screens in place stay as long as these screens.
        g_loginTooltip = false;
        RefreshLoadWork();
    }

    // The context has closed: nothing kept of it is valid in the next one.
    static void ContextClosed() {
        s_loginOpen = false;
        s_gameOpen = false;
        s_addonTables.clear();
        KeptContextClosed();
        WidgetsContextClosed();
        ObjectsContextClosed();
        XmlContextClosed();
        SoundContextClosed();
        StagesContextClosed();
    }

    void InterfacePublish() {
        FrameScript_SetContextCallback(ContextMade);
        FrameScript_SetContextClosedCallback(ContextClosed);
    }

    const ext_interface_api g_interface = {
        sizeof(ext_interface_api),
        EXT_INTERFACE_VERSION,
        ApiRegisterFunction,
        ApiSetEventNames,
        ApiEventIndex,
        ApiSignalEvent,
        ApiSetLoad,
        ApiExecute,
        ApiLoadFiles,
        ApiSetLoginTooltip,
        ApiSetLoginClosing,
        1,
        0,
    };
}
