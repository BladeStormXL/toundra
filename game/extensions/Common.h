#pragma once

// Inner header of the tables.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "game/extensions/Tables.h"
#include "third-party/lua-5.1/src/lua.h"

class CScriptRegion;
class CSimpleAnim;
class CSimpleAnimGroup;
class CSimpleFrame;
class CSimpleRegion;
class CSimpleTexture;
class FrameScript_Object;
struct ModelOutfit;
struct lua_TValue;

namespace ExtensionTables {
    // True on the main thread while the tables serve: every function of a table that belongs to the main thread tests
    // it first, and does nothing once the client closes.
    bool OnMainThread();
    // True while the tables serve, for the functions any thread may call.
    bool Serving();
    // The client closes, or the DLL goes: the tables answer nothing from here on.
    void StopServing();

    // While one lives, OnMainThread and Serving answer false on the main thread: a function of the DLL is told of
    // something that is being destroyed, and every table refuses what it asks. The other threads are served as before.
    class Refusing {
        public:
        Refusing();
        ~Refusing();
        Refusing(const Refusing&) = delete;
        Refusing& operator=(const Refusing&) = delete;
    };

    // While one lives, OnMainThread alone answers false: a function of the DLL is asked something in the middle of a work of
    // the client that a script or a change of a widget would spoil. What any thread may call goes on, as "rows".
    class RefusingMainThread {
        public:
        RefusingMainThread();
        ~RefusingMainThread();
        RefusingMainThread(const RefusingMainThread&) = delete;
        RefusingMainThread& operator=(const RefusingMainThread&) = delete;
    };

    // The calls that are running, on any thread, of a function that reads the archives or calls the DLL: the client waits
    // for them before it closes its archives and the DLL goes.
    class RunningCalls {
        public:
        struct Scope {
            RunningCalls& m_calls;

            explicit Scope(RunningCalls& calls) : m_calls(calls) {
                calls.m_running.fetch_add(1);
            }

            Scope(const Scope&) = delete;
            Scope& operator=(const Scope&) = delete;

            ~Scope() {
                this->m_calls.m_running.fetch_sub(1);
            }
        };

        // Waits for those counted before the tables stopped, five seconds at most, as for the log function; one that
        // comes later finds the tables stopped. False when one is still running.
        bool End() {
            auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(5);

            while (this->m_running.load() > 0) {
                if (std::chrono::steady_clock::now() > limit) {
                    return false;
                }

                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }

            return true;
        }

        private:
        std::atomic<int> m_running;
    };

    // Reads a file of the client whole, as it is stored. Answers EXT_FILE_OK or why not.
    int ReadClientFile(const char* name, uint32_t maxSize, std::vector<uint8_t>& bytes);

    // The taint of the code that runs, as the globals of the Lua of the client hold it.
    struct Taint {
        const char* tainted;
        int expected;
        int closure;
        // The code runs for some other that is tainted: a taint is set aside, here or further out, until it is put back.
        bool isAside = false;
        // Set aside, and it is the extension at work in the function `load` of "addons": it may load files all the same. Whatever
        // it calls that runs a script or another function of the extension goes without: SetAside does not pass it on, and
        // CallHost takes it away.
        bool mayLoad = false;

        // For code that runs without this taint before it is put back.
        Taint SetAside() const {
            return { nullptr, 0, 0, this->isAside || this->tainted };
        }
    };

    // lua_hostaside for a taint set aside with `mayLoad`; 1 for any other.
    inline const int ASIDE_MAY_LOAD = 2;

    inline Taint TaintNow() {
        return { lua_tainted, lua_taintexpected, lua_taintedclosure, lua_hostaside != 0, lua_hostaside == ASIDE_MAY_LOAD };
    }

    inline void TaintSet(const Taint& taint) {
        lua_tainted = taint.tainted;
        lua_taintexpected = taint.expected;
        lua_taintedclosure = taint.closure;
        lua_hostaside = taint.mayLoad ? ASIDE_MAY_LOAD : taint.isAside;
    }

    // No taint, and none can rise, since a value read or a closure entered only taints while a native scope is counted.
    // Alone it is for what no script error can leave: a jump would pass over the place that puts the taint back. All else
    // uses RunAside.
    inline Taint TaintSetAside() {
        Taint found = TaintNow();
        TaintSet(found.SetAside());
        return found;
    }

    // The call of a function of "xml" that runs, the innermost one; null when none does. It is put back with the taint,
    // so that no script error leaves one that is over.
    struct XmlCall;
    extern XmlCall* g_xmlCall;

    // The code of the client, for pushes and writes: the taint is set aside and, in the same time, no finalizer runs,
    // since the collector is stopped. What is pushed is clean, and no script of an addon runs without its taint.
    // Uses nest. `L` is the script context, or null when there is none.
    struct Aside {
        Taint taint;
        uintptr_t threshold;
        lua_State* L;
        int depth;
        XmlCall* xmlCall;
    };

    Aside AsideBegin(lua_State* L);
    void AsideEnd(const Aside& aside);
    // True while a taint is set aside.
    bool AsideActive();
    // After a call that may have run a script, which may have started the collector again: stops it again while a
    // taint is set aside.
    void AsideKeep();
    // Runs fn(user) between AsideBegin and AsideEnd. A script error that crosses it is caught, all is put back as
    // found, and the error goes on its way.
    void RunAside(void (*fn)(void* user), void* user);
    // Runs fn(user), which runs scripts of the client for the code that called: the client takes the taint away for each of
    // them, and here it counts as set aside meanwhile. The collector goes on as it was. After an error the taint is not less
    // than it was found, and the error goes on its way.
    void RunScripts(void (*fn)(void* user), void* user);
    // The same inside Guarded, the taint as found in the end: false when an error was caught.
    bool GuardScripts(void (*fn)(void* user), void* user);
    // Runs fn(user) with the script errors raised on any state that runs, the context or a coroutine, caught here: false
    // when one was, with its text, and every state as found. Inside RunAside.
    bool CatchEverywhere(void (*fn)(void* user), void* user, std::string& text);
    // Calls a function of the DLL as the code of the client: by RunAside, with a script error that leaves it caught and
    // told in the log. `table` and `what` name the function that gave it.
    void RunFunction(const char* table, const char* what, void (*fn)(void* user), void* user);
    // Runs fn(user), which loads files, as the client does for one of its own addons: without taint, but taking the one of
    // what it reads or calls of an addon of the player; outside every use of Aside, the collector at work again. False
    // when a script error crossed it: it went to the error handler of the scripts, `text` is what it says, and all is as
    // found.
    bool RunAsLoader(void (*fn)(void* user), void* user, std::string& text);
    // How many contexts have closed: a pointer to the context in place does not tell it from the one before.
    uint32_t ContextsClosed();
    // Calls a function of the DLL for Lua, on the state Lua gave. On a coroutine a script error that crosses the call
    // is caught, all is put back as found at the call, and the error goes on its way.
    int CallHost(lua_State* L, ext_lua_fn fn, void* user);

    // A function of the DLL a script can hold. It is never freed and never moves: the Lua closures hold its address. A
    // closure also holds the generation it was made for, so that the one of a function since removed or replaced calls
    // nothing.
    struct HostFunction {
        std::string name;
        ext_lua_fn fn = nullptr;
        void* user = nullptr;
        uint64_t generation = 0;
    };

    // Pushes the closure of the client that calls it. Two free slots of the stack; raises when the memory runs out.
    void PushHostFunction(lua_State* L, const HostFunction& function);

    // Raises `message` as a script error with the position of the nearest script on the call stack. Does not return.
    int RaiseAtScript(lua_State* L, const char* message);

    // `state` when it is the script context in place or one of its coroutines, on the main thread; null otherwise.
    lua_State* OfContext(void* state);
    // True when `index` names a place of the stack of `L`: no pseudo-index, nothing above the top.
    bool StackIndex(lua_State* L, int index);
    // The value at such an index, in place.
    const lua_TValue* StackValue(lua_State* L, int index);
    // Runs fn(L, user) with the collector stopped, so that no finalizer of a script runs in it, and with a script
    // error raised on `L` caught: false when one was, the stack and the taint then as found. The collector is put
    // back at the very threshold found.
    bool Guarded(lua_State* L, void (*fn)(lua_State* L, void* user), void* user);

    // A number that stands for something of the client in the hands of the DLL: a slot in its low bits and, above,
    // a count that never comes back, shared by every kind of number. Never 0; 0 when the slot is out of range.
    const uint32_t NUMBER_SLOT_BITS = 24;
    uint64_t NewNumber(size_t slot);

    inline uint32_t NumberSlot(uint64_t number) {
        return static_cast<uint32_t>(number & ((1u << NUMBER_SLOT_BITS) - 1));
    }

    extern const ext_lua_api g_lua;
    extern const ext_interface_api g_interface;
    extern const ext_net_api g_net;
    extern const ext_files_api g_files;
    extern const ext_widgets_api g_widgets;
    // The player is in a world, and it is drawn.
    bool IsInWorld();
    // The number of the table "widgets" for an object, a new one the first time; 0 for null and when none is left.
    uint64_t WidgetNumber(FrameScript_Object* object);
    // The object of such a number; null once it is destroyed.
    FrameScript_Object* WidgetObject(uint64_t number);
    // The same when it is a frame, when it is a texture or a text, and when it is a texture; null too off the main thread.
    CSimpleFrame* WidgetFrame(uint64_t number);
    CSimpleRegion* WidgetDrawn(uint64_t number);
    CSimpleTexture* WidgetTexture(uint64_t number);
    // The same for a frame or anything it holds, for an animation, and for a group of them.
    CScriptRegion* WidgetRegion(uint64_t number);
    CSimpleAnim* WidgetAnimation(uint64_t number);
    CSimpleAnimGroup* WidgetAnimationGroup(uint64_t number);

    // The clothes of a window as the DLL gave them; null for a display, a race or a sex that is unknown.
    std::unique_ptr<ModelOutfit> OutfitOf(const ext_model_outfit& given);

    // The part of "widgets" about the script types an extension declares.
    int ApiDeclareScript(const char* kind, const char* name, const char* arguments);
    int ApiRunScript(uint64_t widget, const char* name, int count);
    // Whether the load of an interface has some to serve.
    bool AreScriptsDeclared();
    // The files of an interface are about to load: the frames made from here on know the types declared so far.
    void ScriptTypesServe();
    void ScriptTypesContextClosed();
    void ScriptTypesForget();

    extern const ext_objects_api g_objects;
    extern const ext_xml_api g_xml;
    extern const ext_progress_api g_progress;
    extern const ext_shaders_api g_shaders;
    extern const ext_looks_api g_looks;
    extern const ext_rows_api g_rows;
    extern const ext_drawing_api g_drawing;
    extern const ext_characters_api g_characters;
    extern const ext_variables_api g_variables;
    extern const ext_spells_api g_spells;
    extern const ext_amounts_api g_amounts;
    extern const ext_items_api g_items;
    extern const ext_sound_api g_sound;
    extern const ext_stages_api g_stages;
    extern const ext_addons_api g_addons;
    extern const ext_hooks_api g_hooks;
    extern const ext_speaker_api g_speaker;
    extern const ext_models_api g_models;
    extern const ext_tables_api g_tables;

    // What each table drops when the DLL goes.
    void InterfacePublish();
    // What the loads of the interface have to do is not the same any more.
    void RefreshLoadWork();
    void InterfaceForget();
    void NetForget();
    void FilesForget();
    void WidgetsPublish();
    void WidgetsForget();
    void ObjectsForget();
    void XmlPublish();
    void XmlForget();
    void VariablesPublish();
    void VariablesForget();

    // The script context has closed: what was kept of it, functions, widgets and objects, is forgotten.
    void KeptContextClosed();
    void WidgetsContextClosed();
    void ObjectsContextClosed();
    void XmlContextClosed();
    void SoundContextClosed();
    void StagesContextClosed();
    void ProgressForget();
    void ShadersForget();
    void LooksForget();
    void RowsForget();
    void DrawingForget();
    void CharactersForget();
    void SpellsForget();
    void AmountsForget();
    void ItemsForget();
    void SoundForget();
    void StagesForget();
    void AddonsForget();
    void HooksForget();
    void SpeakerForget();
    void ModelsForget();
    void TablesForget();

    // The part of "spells" about the spells that replace others.
    int ApiSetReplacements(int on);
    uint32_t ApiReplacement(uint32_t spell);
    int ApiSetReplacementsChanged(void (*fn)(void));
    void ReplacementsForget();

    // The part of "spells" about their charges.
    int ApiSetCharges(const ext_spell_charges* categories, uint32_t count);
    int ApiCharges(uint32_t spell, ext_spell_charges* out);
    void ChargesForget();
}
