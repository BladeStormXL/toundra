#ifndef EXT_TABLES_H
#define EXT_TABLES_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * The tables the client gives to its extension host DLL behind get(name, version) of ext_host_api.h: "lua",
 * "interface", "net", "files", "widgets", "objects", "xml", "progress", "shaders", "looks", "rows", "drawing",
 * "characters", "variables", "spells", "amounts", "items", "sound", "stages", "addons", "hooks", "speaker", "models" and "tables", each
 * with the version its section names. This header stands alone.
 *
 * Every function of "lua", "interface", "net", "files", "widgets", "objects", "xml", "looks", "drawing", "characters",
 * "variables", "spells", "amounts", "items", "sound", "stages", "addons", "hooks" and "speaker" is called on the main thread, the one
 * that calls ext_host_start; from another thread it does nothing and answers 0, null or -1. The few exceptions say so.
 * The functions of "progress", "shaders", "rows" and "tables" may be called from any thread, but those of "rows" about what the
 * client reads and about its spells, and `set_giver` of "tables".
 *
 * Strings are the client's own bytes, zero-terminated unless a length is given. A function pointer given to the client
 * is null to remove it. When the DLL is unloaded the client forgets every function it was given: a script that still
 * holds one of its Lua functions gets a script error.
 *
 * The tables serve until the call of EXT_HOST_STAGE_CLOSING has returned. The client then forgets every function it
 * was given, and each function of a table does nothing and answers 0, null, -1, EXT_FILE_NOT_FOUND or
 * EXT_ROWS_NONE.
 *
 * A table grows at its end only: struct_size says how far it goes.
 */

/* The version to ask `get` for, and the one each table carries. */
#define EXT_LUA_VERSION 1u
#define EXT_INTERFACE_VERSION 2u
#define EXT_NET_VERSION 1u
#define EXT_FILES_VERSION 2u
#define EXT_WIDGETS_VERSION 1u
#define EXT_OBJECTS_VERSION 1u
#define EXT_XML_VERSION 1u
#define EXT_PROGRESS_VERSION 1u
#define EXT_SHADERS_VERSION 1u
#define EXT_LOOKS_VERSION 1u
#define EXT_ROWS_VERSION 1u
#define EXT_DRAWING_VERSION 1u
#define EXT_CHARACTERS_VERSION 1u
#define EXT_VARIABLES_VERSION 1u
#define EXT_SPELLS_VERSION 1u
#define EXT_AMOUNTS_VERSION 1u
#define EXT_ITEMS_VERSION 1u
#define EXT_SOUND_VERSION 1u
#define EXT_STAGES_VERSION 1u
#define EXT_ADDONS_VERSION 1u
#define EXT_HOOKS_VERSION 1u
#define EXT_SPEAKER_VERSION 1u
#define EXT_MODELS_VERSION 1u
#define EXT_TABLES_VERSION 1u

/* ---- "lua", version 1: the Lua of the client as it is, and the things a DLL cannot do by itself. */

/*
 * A function the client calls from Lua. `state` is a frame of its own: the arguments are 1 to top. It answers how many
 * values, from the top, are its results; or -1 to raise the value on top as a script error.
 *
 * `state` is the state Lua called it on. Inside a coroutine that is the coroutine, not the context in place that
 * `state` of this table answers: values are read and pushed on the one, an event is signalled on the other.
 *
 * Which functions of this table may raise a script error, a jump that must only start under `protect`:
 *   never: state, top, set_top, type, to_boolean, to_number, raw_geti, push_nil, push_boolean, push_number, is_secure,
 *   keep_function, call_function, drop_function, is_function, forward_function, get_global. is_function runs nothing
 *   of Lua that allocates. The others stop the collector while they work, so that no finalizer of a script runs inside
 *   them, and put it back at the very threshold found; when the memory runs out they answer 0 (get_global: -1) or do
 *   nothing.
 *   call_function and forward_function keep it stopped while `push` runs and let it run, at the threshold found,
 *   from the call of the kept function to its return, as for any script. Lua looks at the collector once
 *   more as a call returns: a finalizer that raises in that span, the return included, is an error of the call,
 *   answered 0 through the error handler, though the function may have run to its end;
 *   when the memory runs out only: check_stack, which answers 0 for a stack it will not grow to; protect, for the
 *   stack it grows. The errors of `fn` are its answer, and so is what a finalizer raises when the collector is
 *   looked at as `fn` returns: -1, though `fn` returned. It is -1 too, and `fn` is not called, when there is no
 *   memory for what its first use in a context makes;
 *   as_own raises nothing of its own, and passes on what `fn` lets through, which the text below forbids;
 *   raw_set, when the key is nil or NaN, or when the memory runs out;
 *   `next`, when the key on top is not one of the table;
 *   push_lstring, create_table, and to_lstring on a number, which it turns into a string in place: each may run a
 *   step of the collector, and so the finalizer of a script, which may raise anything; push_lstring and
 *   create_table, and raw_set and set_field when they make a table grow, also raise for a size no block of the client
 *   can hold (16 MB of bytes, of slots of a table);
 *   set_field, when the value at `index` is not a table, when the memory runs out, and whatever the metatable of
 *   the table raises when it has one;
 *   error, always.
 * Inside `as_own` no finalizer runs: there the collector raises nothing, the other causes stay.
 *
 * The collector takes its turn when a script calls a registered function or the method of an object, before `fn` runs,
 * and in what the scripts do themselves. What the functions of the tables allocate waits for one of these: a host that
 * makes many things in one function of set_frame, or in one `as_own`, has them all in memory until then.
 *
 * next and raw_set want a table at `index`, raw_geti too: nothing checks it.
 *
 * Raise an error only on the state your function was given, or on the one `state` answers: the client follows an
 * error on these two and on no other, a coroutine kept from an earlier call included.
 *
 * to_lstring on a number turns it into a string in place, on the stack. The string keeps the taint the number carried,
 * inside `as_own` too.
 */
typedef int (*ext_lua_fn)(void* state, void* user);

typedef struct ext_lua_api {
    uint32_t struct_size;
    uint32_t version;

    /* The script context in place, null when there is none. It changes at each load of the interface. */
    void* (*state)(void);

    /* lua.h, same meaning, same indexes. Those that push, set or convert may raise a script error: see `protect`. */
    int (*top)(void* state);
    void (*set_top)(void* state, int index);
    int (*check_stack)(void* state, int extra);
    int (*type)(void* state, int index);
    int (*to_boolean)(void* state, int index);
    double (*to_number)(void* state, int index);
    const char* (*to_lstring)(void* state, int index, size_t* length);
    int (*next)(void* state, int index);
    void (*raw_geti)(void* state, int index, int n);
    void (*raw_set)(void* state, int index);
    void (*set_field)(void* state, int index, const char* key);
    void (*push_nil)(void* state);
    void (*push_boolean)(void* state, int value);
    void (*push_number)(void* state, double value);
    void (*push_lstring)(void* state, const char* bytes, size_t length);
    void (*create_table)(void* state, int array, int records);

    /*
     * Raises a script error; does not return. The message gets the "file:line:" of the nearest script on the call
     * stack, the one that called the registered function. Only from inside `protect`: the jump goes to it over the
     * frames of your function, without running the destructors of their C++ objects.
     */
    void (*error)(void* state, const char* message);

    /*
     * Calls fn(state, user) under lua_pcall, through a C function of the client. The top `args` values are its
     * arguments and are removed. Answers the number of results, now on top; or -1 with the error value on top, also
     * when `fn` answers -1 or more results than its stack holds. A wrong use (no function, `args` below 0 or above the
     * top) answers -1 with a message on top and calls nothing; a null state, or a stack that cannot grow by three
     * more values, answers -1 with nothing pushed. `fn` gets the state given here. Nests.
     *
     * The taint: found with one on the code that runs, it is left as found. Found without, and `fn` ended with one, by
     * a result or by an error: the code is left with that one, as after the protected call of the scripts. So a host
     * that read something of an addon inside `protect` runs on as tainted, and so does the script that called it.
     * Where no taint can rise (`as_own`, a load notice, the functions of set_frame and set_receive) nothing changes.
     * An error that leaves an `as_own` inside `fn` first puts the taint back as that `as_own` found it. A finalizer
     * that runs inside `fn` leaves none; one that raises is an error of `fn`, whose value carries the taint it has.
     */
    int (*protect)(void* state, int args, ext_lua_fn fn, void* user);

    /* Nonzero when no taint of an addon is on the code that runs. */
    int (*is_secure)(void* state);

    /*
     * Runs fn(user) as the code of the client, for what it pushes and writes: the taint is set aside and cannot rise,
     * and no finalizer runs, since the collector is stopped until `fn` returns; then all is put back as found. What
     * `fn` pushes is clean. Nests, inside a load notice too.
     *
     * A script that `fn` runs keeps the usual rules: one run by `execute` or by an event is tainted by the functions
     * of an addon it calls, and the metatable of an addon that `set_field` runs is run with the taint of the addon.
     *
     * `fn` must return: no script error may leave it. Call `protect` inside it, around whatever may raise:
     *     as_own(Work, state);   and in Work:   if (protect(state, 0, Push, 0) < 0) { ... the error is on top ... }
     * From a frame or a notice nothing catches an error and it ends the client. When one does leave `fn`, raised on
     * the state of the function that called as_own or on the context, the taint and the collector are put back as
     * found before it goes on.
     */
    void (*as_own)(void (*fn)(void* user), void* user);

    /* ---- From here on: struct_size of 216 and more. A client that says 176 does not have them. */

    /*
     * Keeps the value at `index` when it can be called: a function, or a table or a userdata whose metatable holds
     * a function under `__call`. The metatable is read raw, one hidden behind `__metatable` too, and no metamethod
     * runs. It is kept with the security it has at this moment: the taint of the code that runs just after the
     * value was copied or, when that is none, the one the value itself carries; so an addon's when the code or the
     * value is tainted, none otherwise. It is the same where the taint of the code is set aside: inside `as_own`, in
     * a load notice, in the functions of set_frame and set_receive. There the taint of a container is not seen: a
     * clean value reached through a table that an addon chose is kept clean. Keep such a value outside `as_own`,
     * where reading the table taints the code. Answers a number that stands for it, never the
     * same number twice, never 0; or 0 when the value at `index` is none of these, when `index` names no place of
     * the stack (pseudo-indexes are refused), when `state` is not of the context in place, or when the memory runs
     * out. `state` may be a coroutine. The taint of the code that runs is left as found. In what follows "the kept
     * function" is this value, whatever its kind.
     *
     * A table or a userdata whose `__call` is gone when it is called: an ordinary script error of that call.
     *
     * All that is kept is forgotten when the context closes, at each load of the interface, and when the DLL goes:
     * the numbers are then unknown for good.
     */
    uint64_t (*keep_function)(void* state, int index);

    /*
     * Calls a kept function on the context in place, whatever state the caller runs on. `push` is called once with
     * the context, inside the protected call: it pushes the arguments and answers how many they are, the top values;
     * null for no argument. The stack `push` is given holds one value, the kept function at index 1: it leaves that
     * one in place, pushes above it, and may read and write nothing else of the context. It raises an error only on
     * the state it is given, never on the one its caller was given, which may be a coroutine.
     *
     * Answers 1 when the function returned, and 0 in two ways. Nothing was called and no handler is told: `kept` is
     * unknown, dropped or of a context that is gone, or the stack has no room for the call before `push` is called.
     * Or the error went to the error handler of the interface, as an error of any script of a frame does: the
     * function raised; `push` raised or let an error through, answered -1 with the error value on top, or answered
     * more values than its stack holds; or the stack has no room left after what `push` pushed. The memory running
     * out is a 0 no handler is told of, whenever it happens. The results of the function are dropped. Nothing stays
     * on the stack.
     *
     * Security. A function kept with a taint runs with that taint, whatever the taint in place. A function kept
     * without one changes nothing: the taint in place at the call stays, so the function runs secure only when no
     * taint is in place, and a function of the client called by way of tainted code runs tainted. `push` runs with
     * the same taint, and what it pushes carries it. After the call the taint is what it was before, in every case,
     * inside `as_own` and `protect` too.
     *
     * No global is set for the call: no `this`, `event` or `arg1`. The function may drop itself, keep and drop
     * others, and call others, while it runs.
     */
    int (*call_function)(uint64_t kept, int (*push)(void* state, void* user), void* user);

    /* Forgets a kept function; one that runs goes on to its end. An unknown number does nothing. */
    void (*drop_function)(uint64_t kept);

    /*
     * 1 when the value at `index` of `state` is the very one `kept` keeps, by raw equality: the same function, the
     * same table, the same userdata. 0 for another value, a closure of the same code included, for an unknown or
     * dropped number, a state that is not of the context in place, an index that names no place of the stack.
     * `state` may be a coroutine. Raises nothing, runs no script, pushes nothing and leaves the taint as it was.
     */
    int (*is_function)(uint64_t kept, void* state, int index);

    /*
     * call_function, with the values of `from` from the index `first` to its top passed after those `push` pushed,
     * as they are: any type, nil too, the same tables and functions, each copy with the taint of its value. None
     * when `first` is past the top. `from` is the state of the registered function that runs, the context or a
     * coroutine of it, and `first` an index as that function sees them: the values are copied before the protected
     * call is entered. The copies taint neither each other nor the code that runs. A function of a script learns the
     * taint of a value when it reads it, as with any argument. A function of the client that reads its arguments
     * in place, as nearly all do, learns nothing: it runs with the taint the call began with, whatever they carry.
     *
     * `push` sees the very stack it sees under call_function: the kept function at index 1 and nothing else. The
     * forwarded values are not on it. It raises an error only on the state it is given, never on `from`.
     *
     * `from` is as found afterwards, its top, its values and their taint, also when the function raised. 0, nothing
     * called and no handler told, when `from` is null or not of the context in place, when `first` is below 1, and
     * when the stack of the context has no room for the values before `push` is called. When the room is missing
     * after what `push` pushed, the 0 goes through the error handler; the other answers are those of call_function.
     */
    int (*forward_function)(uint64_t kept, int (*push)(void* state, void* user), void* user, void* from, int first);

    /* ---- From here on: struct_size of 224 and more. */

    /*
     * Pushes the value of the global `name` of the context in place, read raw: no metamethod runs. Answers its Lua
     * type; for a global that is absent, nil is pushed and the answer is 0. `state` may be a coroutine; the globals
     * are those of the context, never the environment of a function. It needs one free slot on the stack, which you
     * ask for with check_stack.
     *
     * -1 with nothing pushed: `name` is null, the key cannot be made because the memory runs out, `state` is null or
     * not of the context in place. Raises nothing, and runs neither a script nor a finalizer.
     *
     * Security. The same as a script that reads the global: the value on the stack keeps the taint it carries, and
     * the code that runs takes that taint. Where the taint of the code is set aside (`as_own`, a load notice, the
     * functions of set_frame and set_receive) the code takes none, as for every read there: the value on the stack
     * still carries its own, but bytes taken from it with to_lstring and pushed again are clean. Read a global outside
     * `as_own` when its text goes back to a script.
     */
    int (*get_global)(void* state, const char* name);
} ext_lua_api;

/* ---- "interface", version 2: functions, events and loads. */

#define EXT_INTERFACE_GLUE 1u  /* login and character screens */
#define EXT_INTERFACE_GAME 2u  /* game interface, each reload included */
#define EXT_INTERFACE_ADDON 4u /* the files of one addon */

typedef struct ext_interface_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * Which functions of this table may raise a script error:
     *   never: set_event_names, event_index, set_load, set_login_tooltip, set_login_closing, load_files and execute,
     *   where an error of a script goes to the error handler of the interface, and register_function, which writes
     *   with the collector stopped, so that no finalizer of a script runs inside it, and answers 0 when the memory
     *   runs out;
     *   signal_event: when the memory runs out, and when a step of the collector falls due while the client
     *   prepares the call of a handler, outside any protected call, and runs the finalizer of a script that raises.
     *   Inside `as_own` of "lua" no finalizer runs. The errors of the handlers go to the error handler.
     */

    /*
     * A global function, written without taint into every new context when it is made, written again over the
     * functions of the client just before the first file of the glue and of the game interface, and at once into the
     * context in place. The name is copied. The client pushes a C function of its own that calls `fn`; when `fn`
     * answers -1, it raises the value on top as the script error. `fn` runs unprotected: call `protect` of "lua" first
     * thing in it. Again with the same name: replaces it, and a script that kept the old function gets a script error
     * when it calls it. Null: removes it, unless a script has put something else under the name; the function of the
     * client that had this name comes back at the next load only. 1, or 0: no name, nothing to remove, or something to
     * register for which the memory ran out, and then nothing changed. A removal does not fail: when the memory runs
     * out in it, what the scripts find under the name may stay, and raises a script error when it is called.
     *
     * "Table.Name", in a client that gives the table "objects": the entry `Name` of the global table `Table`. One dot,
     * with a text on each side; any other name with a dot answers 0. The table is made, without taint, when the global
     * is absent. A global that is not a table is left alone: the answer is 0 and nothing changed. Without a script
     * context the answer is 1, and a line goes to the log of the client if it turns out so when the entry is written.
     * Everything is read and written raw. A removal leaves the table, and leaves the entry too when a script has put
     * something else there.
     *
     * The two writings, when the context is made and before the first file of the glue or of the game interface, both
     * come before any file of the interface; nothing is written at the load of an addon.
     */
    int (*register_function)(const char* name, ext_lua_fn fn, void* user);

    /*
     * `fn` is called each time the event table of the glue or of the game interface is about to be created, with the
     * names of the client; it may put another array and another count in place, longer, the names of the client first
     * and unmoved (the same pointers). The client copies the added names: the array and its names are yours and are
     * read during the call only. A null or empty added name makes an index without an event. An array that does not
     * follow this is refused whole, with a line in the log of the client.
     */
    void (*set_event_names)(void (*fn)(uint32_t where, const char* const** names, uint32_t* count));

    /*
     * The index of an event in the table in place, by name without case; -1 when it is not there. `hint`: the last
     * answer, looked at first; -1 for none. It changes between the glue and the game interface.
     */
    int32_t (*event_index)(const char* name, int32_t hint);

    /*
     * Signals an event to the frames that registered it. `state` is the context in place (`state` of "lua"); on its
     * stack the name of the event then its arguments, `count` counting both; they stay there. Nothing is done for
     * another state, an index out of the table or a count the stack does not hold. A function called on a coroutine
     * got another state: it pushes the event on `state()` of "lua".
     */
    void (*signal_event)(void* state, uint32_t index, int count);

    /*
     * Called before the first file of a load (`after` 0) and after the last one (1), registered functions in place,
     * as the code of the client, as inside `as_own` of "lua": the taint of an addon is set aside and no finalizer
     * runs during the call. What the call leaves on the stack of the context is removed. `addon` is null when `where`
     * is not EXT_INTERFACE_ADDON.
     */
    void (*set_load)(void (*fn)(uint32_t where, int after, const char* toc, const char* addon));

    /*
     * Runs a script without taint; `name` is its chunk name. An error goes where a script error of the interface
     * goes. Nothing is done without a context.
     */
    void (*execute)(const char* source, const char* name);

    /*
     * Loads files of the interface, .lua or .xml, in this order, now, as the client loads those of a table of contents.
     * Into the login screens and into the game interface; a client before the one that says so here answers 0 in the
     * game. Ask EXT_TABLE_NEEDS(ext_interface_api, load_files) first, as for the two members below.
     *
     * `addon` null: the scripts get no value. Else each script file, those an XML names included, gets
     * ... = (`addon`, a table), one table for the whole call. The names and `addon` are copied. A later call with the
     * same `addon`, the case of A to Z ignored, gives the same table with what the scripts have put in it, until the
     * context ends: a reload, a logout, the login screens left. A DLL that is unloaded and comes back in the same context
     * finds it again. It is a new one for each call in a client without `shares_addon_tables`. An addon the client
     * itself loads has a table of its own, whatever its name.
     *
     * The files, and all they include, come from the archives and from the folders the client opened as archives, never
     * from a loose file, whatever the name. What a script asks for while it runs, a texture for instance, or an addon it
     * has loaded, is looked for as usual.
     *
     * Each file starts without taint, as those of the addons of the client, with the collector at work. In the game a
     * global that an addon of the player wrote is tainted: a file that reads it or calls it goes on with that taint, and
     * what it makes from there on is tainted. So does a file after a script error, when the error handler is the one of
     * an addon. The next file of the list starts without. In combat the files load too, and
     * each function refuses what it refuses to the scripts of the client.
     *
     * When, in the login screens: once their first file is about to load, so from a script file of theirs, from an OnLoad,
     * from the function of set_load for EXT_INTERFACE_GLUE with `after` 1, and later from a script function, an event or
     * a frame. In the game: the same, from the first file of its table of contents on (after them only, in a client before
     * the one that says so here), so before the addons of the player, until the interface begins to go. The texts the
     * client later formats are taken as they stand when that list ends: one that a file of yours replaced has to take the same values.
     *
     * A load may be asked from a file of another load, 8 deep at most. Asked from an OnLoad, a frame of the files that
     * inherits a virtual template still being loaded at that moment is made without it, with a line in the log.
     *
     * 1: the files were gone through. `failed`, which may be null, gets how many did not load: a file that is not
     * there, an XML that cannot be parsed, a script that does not compile or stops on an error. The files after it
     * load all the same. A file that an XML names is not counted: it is told in the log of the client. Every script
     * error goes to the error handler of the scripts. When the login screens or the game interface end during the
     * call, the files left are counted and not loaded.
     *
     * 0: nothing is loaded, `failed` is not written: neither interface is there, or it is going, which for the game is
     * from the start of a reload or of a logout, PLAYER_LOGOUT included, and when the client closes from just after
     * EXT_HOST_STAGE_CLOSING, where files still load; in the function of set_load for EXT_INTERFACE_GLUE or EXT_INTERFACE_GAME with
     * `after` 0; inside a function given to the table "xml"; a taint in place, or one that is set aside; loads nested more
     * than 8 deep; more than 1024 files, or a null one; a name that is not ASCII, does not start with Interface\, holds ..
     * or :, ends with neither .lua nor .xml, or has 260 characters or more; no memory.
     *
     * The taint keeps an addon of the player from asking through a function of yours. A taint that these tables have set aside
     * counts as well: inside `as_own` of "lua", in the functions they call to tell of something, and in the scripts that a
     * function of theirs runs, as signal_event does. It does not count where the client itself has cleared it, as when it
     * loads an addon of its own: there the load is accepted. So it is where no taint was in place, as in the function of
     * set_load for EXT_INTERFACE_GAME and in that of set_frame. And there is one function of yours where a taint set aside
     * does not count: `load` of the table "addons".
     *
     * What the functions of "xml" are told of a file, they are told here too. The function of set_load is not called, and
     * ADDON_LOADED is not signalled: use signal_event. No addon is added to the list of the client. What is loaded lasts as
     * long as the script context: ask again each time the login screens come back, and after each load of the game
     * interface, a reload included.
     */
    int (*load_files)(const char* const* files, uint32_t count, const char* addon, uint32_t* failed);

    /*
     * Whether the login screens have the frame type GameTooltip, from the next time they load: ask it before. Its
     * methods there are those of every frame and AddFontStrings, SetMinimumWidth, GetMinimumWidth, SetPadding,
     * GetPadding, IsOwned, GetOwner, SetOwner, GetAnchorType, SetAnchorType, ClearLines, AddLine, AddDoubleLine,
     * AddTexture, SetText, AppendText, FadeOut and NumLines. The others read the player or the world and are not there.
     * The game keeps all of them. 1, or 0 when nothing was done.
     */
    int (*set_login_tooltip)(int on);

    /*
     * `fn` is called when the login screens end, for the game or for a reload, before anything of them is destroyed:
     * their frames and their scripts are there. As the code of the client, as the function of set_load. Files are
     * no longer loaded from it. It is not called when the client closes: EXT_HOST_STAGE_CLOSING comes before that end.
     * 1, or 0 when nothing was done.
     */
    int (*set_login_closing)(void (*fn)(void));

    /* 1: load_files gives an addon the same table in every call. Ask EXT_TABLE_NEEDS(ext_interface_api, shares_addon_tables) first. */
    uint32_t shares_addon_tables;
    uint32_t reserved; /* 0 */
} ext_interface_api;

/* ---- "net", version 1: the messages the client does not know. */

/* The longest body `send` takes: with the four bytes of the opcode, what a size on two bytes can say. */
#define EXT_NET_SEND_MAX 0x7FFBu

typedef struct ext_net_api {
    uint32_t struct_size;
    uint32_t version;

    /* The first opcode the table of the client does not hold. */
    uint32_t (*first_opcode)(void);

    /*
     * `fn` gets every whole message (two bytes of opcode at least) from first_opcode() on: its body after the opcode,
     * already marked read, valid during the call. Nonzero: taken; 0: dropped as without you. `time` is the time of
     * reception of the client. It outlives a connection.
     *
     * No taint is in place during the call, also when the message is handled while a script runs: the client sets
     * the taint aside around it and puts it back after.
     *
     * Size: the client reads a message of up to 0x7FFFFF bytes, on a size of two bytes up to 0x7FFF and of three
     * above; the body comes whole whatever the receives it was cut into.
     *
     * Inside a message that packs several (SMSG_MULTIPLE_PACKETS) the inner ones carry no length: for an opcode from
     * first_opcode() on, the body is all that follows in the pack, and nothing after it is read as a message.
     */
    void (*set_receive)(int (*fn)(uint32_t opcode, uint32_t time, const uint8_t* body, uint32_t size));

    /* Nonzero while a connection to a world server exists and can carry a message. */
    int (*connected)(void);

    /*
     * Sends the four bytes of `opcode` then the body. 1, or 0 when not connected, when `body` is null with a size, or
     * when the body is longer than EXT_NET_SEND_MAX: the message then needs a size on three bytes, which a server is
     * not known to read from a client.
     */
    int (*send)(uint32_t opcode, const void* body, uint32_t size);

    /*
     * Called when the client is about to ask the server for a new character, first thing, before its own message is
     * built: a message sent from it goes first. Test `connected`: the client gives up after it when it is not.
     */
    void (*set_character_create)(void (*fn)(void));
} ext_net_api;

/* ---- "files", version 2: the files of the client, read as they are, and the names it asks for. */

/*
 * The client may take its files from a CASC storage in place of the archives (`storageFolder` of Config.wtf). "The archives"
 * are then that storage, and "a folder the client opened as an archive" is one of the loose folders over it
 * (`storageLooseFolders`): all that is said below holds, with these differences.
 * - A name answers for the language of the client (`language` of ext_host_api.h) or for all languages. A file that is there
 *   for another language only is not found, by its name or by its number.
 * - A damaged file answers EXT_FILE_NOT_READ, and the client goes on.
 * - `list` knows the names of the storage's own list. A file known by its number alone has none and is not told.
 *
 * A file by its number. Wherever a path is taken, by a function of these tables, by a script function or by an attribute of a
 * .xml file, a text of digits alone is the file of that number: "12345", from 1 to 4294967295 with no zero in front. Another
 * text of digits, 0 or 007, is a name as any other. A loose file whose whole name is such a number cannot be reached by it. A
 * client whose table has no `number` does not have this rule: ask EXT_TABLE_NEEDS(ext_files_api, number).
 * - From a storage the number is enough, whether the file has a name or not. From archives it becomes the name that the tables of
 *   names of the data (ModelFilePath, TextureFilePath, SoundFilePath) give it: a number without one is a file that is not there. A script
 *   that keeps digits for another day keeps them for the day of another client too.
 * - A number says nothing of what the file is: no extension is put behind it, and a picture may be a BLP or a TGA.
 * - What tells a path tells the digits when it was given digits: Texture:GetTexture(), Model:GetModel(). Each region has the
 *   text it was given, also when another region shows the same file by its name.
 * - Texture:SetTexture(12345), a whole number from 2 on with no other number after it, is the file too. SetTexture(1) and
 *   SetTexture(r, g, b) stay colours.
 * - The client asks for its tables (DBFilesClient\*.dbc, *.db2) and for the files of the interface (*.lua, *.xml, *.toc) by
 *   name, with a storage too. Of the models, textures, sounds, buildings and tiles that newer data names by a number it asks by the
 *   number: a resolver and a provider see the digits, and with archives the name the tables of names give, the digits only for a
 *   number they do not have.
 * "fdid\<number>.<extension>" is the same file as the digits, for a DLL made before them. The client writes it nowhere.
 */

#define EXT_FILE_OK 0
#define EXT_FILE_NOT_FOUND 1 /* no such file, or the archives are not open yet */
#define EXT_FILE_TOO_LARGE 2 /* larger than `max_size`; nothing written */
#define EXT_FILE_NOT_READ 3  /* size unknown, or not read whole: a damaged file; nothing written */
#define EXT_FILE_COMING 4    /* the server has it, this computer not yet: it comes, ask again; nothing written */

/* What `where` answers. */
#define EXT_FILE_WHERE_UNKNOWN 0 /* no such file */
#define EXT_FILE_WHERE_COMING 1  /* the server has it, this computer not yet */
#define EXT_FILE_WHERE_HERE 2

/*
 * EXT_FILE_NOT_READ is rare: when a file inside an archive cannot be read, a damaged archive for instance, the client
 * usually shows its own error and ends, for `read` as for its own reads.
 */

/*
 * For `read` and `exists`: the file of this very name, in an archive or in a folder the client opened as an archive; the
 * resolver and the provider are not asked. With or without this flag, neither function finds a file that lies loose
 * beside the archives.
 */
#define EXT_FILE_RAW 1u

/*
 * For `read` and `exists`: the file comes from an archive, or from a folder the client opened as an archive, never from
 * a loose file, whatever the name. Names are ASCII: another, one with .. or :, or one that starts with a separator is not
 * found. The provider is not asked. The resolver is, unless EXT_FILE_RAW is there too. A client whose table has no
 * `list` ignores this flag: ask EXT_TABLE_NEEDS(ext_files_api, list) before you count on it.
 */
#define EXT_FILE_ARCHIVES 2u

/* The size of `other` in a resolver of names, zero included. */
#define EXT_FILE_NAME_SIZE 260u

/*
 * A resolver of names: the client is about to look for `name`. Write another name into `other`, zero-terminated, and
 * answer nonzero for the client to look for that one instead; answer 0 to change nothing. It may be called from any
 * thread and by two at once. `read` and `exists` called from inside it do not ask it again.
 */
typedef int (*ext_file_resolver)(const char* name, char* other, uint32_t size);

/*
 * A provider of files that are in no archive and on no disk: the client is about to look for `name`. Answer nonzero
 * when the file is yours, after one call of `write` with all of its bytes, or without a call for an empty file; the
 * client copies them during the call. Answer 0 and the client goes on to the disk and the archives. A null `write`
 * only asks whether the file is there. It may be called from any thread and by two at once. What it asks of `read`
 * and `exists` comes back neither to it nor to the resolver. Names come as the client writes them, here and in a
 * resolver: compare without regard to case, and take / for \.
 */
typedef int (*ext_file_provider)(const char* name, void (*write)(void* user, const void* bytes, uint32_t size), void* user);

typedef struct ext_files_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * The whole file, its bytes as they are stored, in one call of `write` (none for an empty file). Without
     * EXT_FILE_RAW it is the copy the client itself would open, the resolver and the provider asked. Any thread.
     *
     * `write` must not block: when the client closes it waits for a `read` still running on another thread before
     * its archives close, five seconds at most, and again when the host stops. A read that lasts longer uses archives that
     * are closed, which may crash; a DLL still inside one at the stop is left loaded.
     */
    int (*read)(const char* name, uint32_t flags, uint32_t max_size, void (*write)(void* user, const void* bytes, uint32_t size), void* user);

    /* Nonzero when the client would find the file; `flags` as for `read`. Any thread. */
    int (*exists)(const char* name, uint32_t flags);

    /*
     * One resolver for every name the client opens or looks for without naming an archive. A name of the code of the
     * interface (Interface\FrameXML, Interface\GlueXML) is only ever changed into another such name, and so never
     * into a loose file. Main thread; it returns once no thread is inside the old resolver. Never from a resolver.
     * The resolver must not block: every file the client opens waits for it, and so does this function.
     */
    void (*set_resolver)(ext_file_resolver fn);

    /*
     * One provider, asked after the resolver and with the name it gave, whenever the client opens a file or looks for
     * one without naming an archive. Never asked for the code of the interface (Interface\FrameXML, Interface\GlueXML),
     * by the name the client asks for or by the one the resolver gave. Main thread, never from a resolver or a
     * provider; it returns once no thread is inside the old provider. The provider must not block, as a resolver.
     */
    void (*set_provider)(ext_file_provider fn);

    /*
     * The names right inside one folder, "" for the top one, each once whatever its case: the files that `read` finds
     * there with EXT_FILE_RAW and EXT_FILE_ARCHIVES, and the folders. `name` has no path, is good during the call only,
     * and the names come in the order of their lower case. An archive tells its names by its own list of files: one
     * without a list tells none. No loose file, nothing of the resolver or of the provider. Names are ASCII: a file or a
     * folder with another name is left out.
     *
     * 1 when it was looked at, a folder that is nowhere included: then without a call of `fn`. 0: a null argument, a
     * folder that is not ASCII, with .. or : or that starts with a separator, no archive open. Any thread; `fn` must not
     * block, as `write`. The list of every archive is read at each call: ask once and keep the answer.
     */
    int (*list)(const char* folder, void (*fn)(void* user, const char* name, int is_folder), void* user);

    /*
     * The number of the file the client would open for this name, the resolver asked. 0: no such file, or it has no number that is
     * known: from an archive, from a loose file, from the provider. Digits answer themselves when that file is there. Any thread.
     */
    uint32_t (*number)(const char* name);

    /*
     * Where the file is that the client would open for this name, one of EXT_FILE_WHERE_*. The game may be played before all of its
     * files have come from the server: `exists` says yes for those too. Any thread.
     *
     * What a `read` of one that is not here does:
     * - on the main thread it answers EXT_FILE_COMING at once and has the file come, from the end of the start of the engine on, on
     *   the login screens as in the world. Before that it waits for the file, and also while the client loads the login interface, the
     *   game interface (again after a reload too) or an addon, and while it makes the game ready on the way into the world;
     * - on a thread of the client that parses a file, as in a hook, it never waits: EXT_FILE_COMING;
     * - on any other thread it waits. When the server is silent for too long it answers EXT_FILE_COMING, and the file comes later.
     * One the server does not have, or that came damaged, answers EXT_FILE_NOT_READ. No such answer without a server.
     *
     * DBFilesClient\ and Interface\, but for the pictures of the maps of the zones (Interface\WorldMap\), are whole on this computer
     * before the first interface is loaded, on a first start as on one after the server has a newer build: only then does the login
     * screen open. A file of them the server did not give is the exception, and the player is told. At EXT_HOST_STAGE_ENGINE they are
     * still on their way, and a `read` waits for the one it is asked for. At EXT_HOST_STAGE_ARCHIVES nothing can be read yet.
     */
    int (*where)(const char* name);

    /*
     * Has a file come that is not here yet, before those that nobody asked for. Ask again as often as you like, it is brought once.
     * Nonzero while it is on its way; 0: it is here, there is no such file, or the server does not have it. Any thread.
     */
    int (*bring)(const char* name);
} ext_files_api;

/* ---- "widgets", version 1: the frames, regions, fonts, animations and animation groups behind the script tables. */

/*
 * What a character of a window looks like, for set_model_outfit: the numbers a server tells of a mirror image, in its order.
 * `skin` to `facial_hair` are those of a 3.3.5 character, whatever the body. `items` are rows of ItemDisplayInfo, 0 for
 * nothing: head, shoulders, shirt, chest, waist, legs, feet, wrists, hands, back, tabard.
 */
typedef struct ext_model_outfit {
    uint32_t struct_size;
    uint32_t display; /* CreatureDisplayInfo: the models it is for */
    uint32_t race;    /* ChrRaces */
    uint32_t sex;     /* 0 or 1 */
    uint32_t class_id;
    uint32_t skin;
    uint32_t face;
    uint32_t hair_style;
    uint32_t hair_colour;
    uint32_t facial_hair;
    uint32_t items[11];
} ext_model_outfit;

/* What a frame gives up of the mouse, for set_mouse. */
#define EXT_MOUSE_NO_MOTION 1u /* it is never the frame under the mouse: no OnEnter, no tooltip, no highlight */
#define EXT_MOUSE_NO_CLICKS 2u /* it gets no press of any button; the wheel is not concerned */

/*
 * A widget is a number, never an address: one for an object as long as it lives, never given again to another
 * object, never 0. It is dead when the object is destroyed, when the context closes (each load of the interface)
 * and when the DLL goes. On a dead number, a number made up, or one of another kind, every function answers 0 or
 * null: a check tells them apart, not luck.
 *
 * Every function is called on the main thread. From another thread and after the closing stage each answers 0 or
 * null and does nothing.
 *
 * No function of this table ever raises a script error. from_script, alive, type, is_type, name, parent, shown,
 * visible, scale, alpha, mouse_focus, tooltip_line and thumb_held run nothing of Lua that allocates. push, rect, set_model_display,
 * set_model_outfit, keep_model and run_script stop the collector while they work, so that no finalizer of a script runs inside them,
 * and put it back at the very threshold found; push and rect answer 0 when the memory runs out.
 *
 * What a function reads is what the script method of the same name answers at that moment; where the object has no
 * such method the answer is 0 or null.
 */
typedef struct ext_widgets_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * The frame, region (texture, font string, title region), font, animation, animation group or control point
     * behind the script table at `index`; 0 when there is none. The rule is the one of the methods for `self`: a table
     * that holds its object at the key 0, of one of these types. It raises nothing, runs no metamethod and leaves the
     * taint as found. `state` may be a coroutine; a null state, one that is not of the context in place, and an index
     * that names no place of the stack (pseudo-indexes are refused) answer 0.
     */
    uint64_t (*from_script)(void* state, int index);

    /*
     * Pushes the script table of the widget on `state`, which may be a coroutine: the very table the scripts hold.
     * 1, or 0 with nothing pushed: a dead widget, a state that is not of the context in place, a stack that cannot
     * grow. The value pushed carries the taint of the code that runs, as any value pushed.
     */
    int (*push)(void* state, uint64_t widget);

    /* 1 while the number stands for an object. */
    int (*alive)(uint64_t widget);

    /* What GetObjectType answers: "Frame", "Button", "Texture", "FontString", "Font", "AnimationGroup"... Valid for good. */
    const char* (*type)(uint64_t widget);

    /* What IsObjectType answers, the types it comes from included; the case is ignored. A null type: 0. */
    int (*is_type)(uint64_t widget, const char* type);

    /* What GetName answers, null for none. Valid until the object is renamed or dead: copy it to keep it. */
    const char* (*name)(uint64_t widget);

    /* What GetParent answers: the frame of a region, the group of an animation, the region of a group; 0 for none and for a font. */
    uint64_t (*parent)(uint64_t widget);

    /* IsShown and IsVisible, 1 or 0: frames, textures and font strings. 0 for the others. */
    int (*shown)(uint64_t widget);
    int (*visible)(uint64_t widget);

    /*
     * What GetRect answers, in the units of GetLeft: left, bottom, width, height. A null pointer is not written.
     * 1, or 0 with nothing written: not a region, or a region whose place is not known (no anchor).
     *
     * A layout that is pending is done first, as the methods do. It can run OnSizeChanged scripts, and so change or
     * destroy widgets, the asked one included: then 0. Look every number you hold up again after this call.
     * The taint is left as found. The collector is stopped while the layout runs, these scripts included: an error
     * of such a script goes to the error handler, and nothing is raised.
     */
    int (*rect)(uint64_t widget, float* left, float* bottom, float* width, float* height);

    /* What GetEffectiveScale answers: frames. 0 for the others. */
    float (*scale)(uint64_t widget);

    /* What GetAlpha answers: frames, textures, font strings and fonts. 0 for the others. */
    float (*alpha)(uint64_t widget);

    /*
     * The frame under the mouse, 0 for none: what GetMouseFocus answers in the game, on the login screens too. Ask
     * EXT_TABLE_NEEDS(ext_widgets_api, mouse_focus) first, as for the members below, each by its own name.
     */
    uint64_t (*mouse_focus)(void);

    /*
     * The font string at the left of a line of a tooltip, or at its right when `right` is not 0. Lines are counted from 1
     * to the last one the tooltip has, shown or not. 0: another line, or not a tooltip. A tooltip gets its lines after
     * its OnLoad, or by AddFontStrings.
     */
    uint64_t (*tooltip_line)(uint64_t tooltip, uint32_t line, int right);

    /*
     * `fn` is called each time a tooltip with an owner has computed its size from its lines, its width and height set
     * and its layout not done yet: change them there to correct them. As the code of the client, as the function of
     * set_load of "interface". It may change the size, the points and the look of this tooltip and of its lines, and
     * nothing else. It is not called again for the same tooltip while it runs. In the game too. 1, or 0 when nothing
     * was done.
     */
    int (*set_tooltip_sized)(void (*fn)(uint64_t tooltip));

    /*
     * `fn` is called once for each widget that got a number, just after the number died: its object is being destroyed, or
     * the context has closed, and then it is called for all that were left, in no order. It may come inside a call of
     * yours, as a load whose template fails. Only drop your own data there. Until it returns no function of the tables of
     * this header does anything on the main thread, but for `close` of "progress", which still closes a window: each
     * answers as it does after the closing stage. It must return. It is not called for the numbers that die when the DLL
     * goes or when the closing stage is over. 1, or 0 when nothing was done.
     */
    int (*set_ended)(void (*fn)(uint64_t widget));

    /*
     * The model frame shows this creature display, at once or when it is next shown, and again after each hide. A display with
     * clothes of its own (CreatureDisplayInfoExtra) wears them, in a PlayerModel too. 0 empties the frame. SetUnit,
     * SetCreature and ClearModel of a script take its place, and it takes the place of theirs; a unit that is out of range
     * leaves the model there, which nothing dresses any more. As after them, the camera is the one of the whole body once the
     * model is loaded: set yours after that.
     *
     * For PlayerModel and DressUpModel. It moves, sizes and shows no frame, so it works in combat. The OnUpdateModel of the
     * frame may run inside the call. 1, or 0 with nothing changed: a dead widget, another kind of frame (TabardModel too), a
     * display no file has; and as for set_model_outfit when the memory runs out.
     */
    int (*set_model_display)(uint64_t widget, uint32_t display);

    /*
     * The clothes and the face of the models this frame shows of `outfit->display`, by set_model_display or by SetCreature:
     * worn at once when it shows one, and each time it does later. They are kept with the frame, so the outfit may come before
     * the display or after it. Never worn by the model of a unit (SetUnit, RefreshUnit), whatever its display. It wins over the
     * clothes the display has of its own, and is worn as in the world: a newer body has the newer pieces, a 3.3.5 body stays
     * one. No weapons, no colours of a guild. Of a DressUpModel, Undress and TryOn change what is worn and Dress puts the
     * outfit back.
     *
     * One outfit for a frame; a new one takes the place of the last, and is copied. Null takes it off: a model that wore it is
     * made again, with its camera as at first. An item display no file has is left out. A class or a
     * number of the look above 255 counts as 0, and one of the look the race does not have becomes another it has.
     *
     * 1, or 0 with nothing changed: as above, a struct_size too small, a display, a race or a sex that is unknown. 0 too when
     * the memory runs out or the interface closes inside the call, where the frame may be left empty or bare. When the DLL
     * goes the outfits come off and the frames that set_model_display filled are empty.
     */
    int (*set_model_outfit)(uint64_t widget, const ext_model_outfit* outfit);

    /*
     * The model of the frame plays this animation (a row of AnimationData) from now on, and so does each model it shows later,
     * that of a unit too, from the moment it is read. The client no longer puts standing back, nor makes the model step when a
     * script turns it (SetRotation). SetSequence of a script still works: what it plays stays until this is called again or
     * another model comes. `variation`: from 0, one of those the model has of this animation; -1, or one it has not, for any.
     * Where the model lacks the animation it plays the one the client falls back to, as in the world.
     *
     * One that plays once stays in its last pose; OnAnimFinished tells its end, and at each turn that of one that loops. Call
     * this again, with the same numbers too, to play it from the start. `animation` -1: as before, the model stands.
     *
     * For the frames of set_model_display. 1, or 0 with nothing changed: a dead widget, another kind of frame, a number below
     * -1 or above 65535.
     */
    int (*set_model_animation)(uint64_t widget, int32_t animation, int32_t variation);

    /*
     * `fn` is called once for each model put in a PlayerModel or a DressUpModel from now on, by you, by a script or by the
     * client, once it and what it wears can be drawn: after the OnUpdate scripts of a frame and before the interface is drawn, so
     * what you do there is in that very picture. The client has set its camera by then: set yours there. Two may have been drawn
     * before: one put from inside OnUpdateModel, which runs while the window is drawn, and one that waits for the model of a
     * helm, of shoulders or of a weapon, whose body the client shows meanwhile. For nothing to be seen before, have the frame
     * hidden and kept (keep_model), and show it here.
     *
     * Clothes given to a model already told of are not told, a model made again is. A model that is replaced before is not told,
     * nor is one that never can be drawn, as when its file is missing: have a time limit of your own. A hidden frame is told of
     * too, when it has a model; nothing is told while the window of the client is minimised.
     *
     * As the code of the client, as the function of set_load of "interface": do nothing for a script that the client refused
     * it. One function; null for none. 1, or 0 when nothing was done.
     */
    int (*set_model_ready)(void (*fn)(uint64_t widget));

    /*
     * `on` not 0: hiding the frame, or one it is in, leaves its model there, and what set_model_display or SetCreature asks of
     * the hidden frame is made at once instead of when it is next shown, so that it can be ready before. The model is neither
     * animated nor drawn while hidden, and goes on from there. Never the model of a unit (SetUnit): that one goes at each hide
     * and is made again. It costs the memory of the model for as long as the frame lives.
     *
     * 0: as before, and the model of a frame that is hidden goes now. For the frames of set_model_display, whose OnUpdateModel
     * may run inside the call. 1, or 0: a dead widget, another kind of frame, or the memory ran out.
     */
    int (*keep_model)(uint64_t widget, int on);

    /*
     * `fn` is told of each press (`down` 1) and each release (0) of a button of the mouse, on the login screens too, before a
     * frame gets it. `button`: 1 left, 2 right, 3 middle, 4 and 5; none past them is told. `widget`: the frame about to get it,
     * 0 for none. For a press that is the one that holds the mouse since an earlier press, else the one under the mouse, or
     * with set_mouse the first there that takes this button; for a release the one that got the press, wherever the mouse is.
     * The world is a frame as another, and has the buttons while the mouse is hidden. A right press that only empties the
     * cursor is told with the frame that would have got it; what `fn` does to the cursor does not change which of the two it
     * is. The release that ends the drag of a window by its title is told with 0.
     *
     * It is told, no more: it takes, changes and adds nothing. The frame is chosen before `fn` runs, and kept. If it is still
     * there afterwards and still takes the mouse it gets the button, else nobody does: hiding it does not give the click to the
     * one below, and a release makes no click and drops nothing. Not told: Click of a script, a key bound to a button, what a loading screen or
     * the console takes.
     *
     * As the code of the client, as the function of set_load of "interface". So it must not do for the script of an addon what
     * the client refuses to that addon: signal an event of your own, whose scripts run with their own taint. It must return.
     * One function; null for none. 1, or 0 when nothing was done.
     */
    int (*set_mouse_button)(void (*fn)(uint64_t widget, uint32_t button, int down));

    /*
     * 1 while the player holds this slider with a button of the mouse, from inside the first OnValueChanged of the press on. A
     * press beside the thumb counts: the thumb comes there. 0 once it is released, anywhere, or the slider is hidden; once either
     * is released of two buttons that hold it; for a slider that is disabled at the press; and for what is no slider.
     */
    int (*thumb_held)(uint64_t slider);

    /*
     * Declares a script type of yours for a kind of frame, a name of `type` ("Frame", "Button", "Model", "PlayerModel"...), and
     * for the kinds that come from it. The scripts then use it as one of the client: SetScript, HookScript, GetScript, HasScript
     * and an element of <Scripts> take it, the function is kept with the frame and with the taint of who gave it, and goes with
     * the frame. The client never runs it: see run_script. Case is ignored in both names, as for those of the client.
     *
     * `name`: letters and digits after "On", 63 bytes at most. `arguments`: the names an XML body gets its arguments by,
     * "self,x,y": the frame first, always "self", then names of Lua with a comma and no blank between them, 255 bytes at most;
     * null for "self". Both are copied. One name may be declared for several kinds, each time with the same arguments.
     *
     * A body written in XML in a template that frames of several kinds share has the argument names of the first kind that loads
     * it: better avoid a name the client has on another kind, where its own arguments may have other names.
     *
     * Declare before the interface loads its files, in the function of set_load with `after` 0 at the latest: later it is for
     * the next load. A type stays for each load after that. When the DLL goes the frames keep their functions, which nobody runs.
     *
     * 1, or 0 with nothing changed: a kind there is not, a name or arguments that are not as above, other arguments than the
     * first time, or a name the client has for this kind, for one it comes from or for one that comes from it.
     */
    int (*declare_script)(const char* kind, const char* name, const char* arguments);

    /*
     * Runs what the frame has for a declared type, as the client runs its own: with the taint it was given with, whatever the
     * one in place, and an error goes to the error handler of the interface. The `count` values on top of the stack of the
     * context (`state` of "lua") are its arguments, after the frame itself: 99 at most. Each keeps the taint it was pushed with,
     * and a tainted one taints the script from its start: push what is your own inside `as_own` of "lua". They are taken off the
     * stack, also when nothing is run; not when the stack holds fewer.
     *
     * The script may do anything, destroy this frame included: look every number you hold up again after this call. The
     * collector is stopped while it runs, unless the script asks for a collection, which starts it again for the rest of the
     * script. The threshold of the collector and the taint are left as found.
     *
     * 1 when it ran, with an error too. 0 when nothing did: a dead widget or no frame, a name that is not declared for it in
     * this load, one of the client, a frame nobody gave a function for it, a wrong count, or no memory left.
     */
    int (*run_script)(uint64_t widget, const char* name, int count);

    /*
     * Lets a part of the mouse past the frame, to what lies below it: `flags`, of EXT_MOUSE_, and `buttons`, those whose
     * press it does not take, bit 0 for the button 1 of set_mouse_button to bit 4 for the button 5. 0 and 0: as before. Both
     * are for this frame, not for those in it. They stay with it through each EnableMouse, may be given before its mouse is
     * enabled, and enable nothing by themselves.
     *
     * A press goes to the first frame from the top, under the mouse and with its mouse enabled, that takes this button: one
     * frame, or nobody. All is then as for any press: that frame holds the mouse until the release, and gets a second button
     * pressed meanwhile whatever it lets past, OnMouseUp, the click and the drag, also when it never has the movement. A press
     * that is being told (set_mouse_button) has its frame already: a change holds from the next one. The world is a frame as
     * another: it clicks what is under the mouse at the press, name plates too, but shows no tooltip and no cursor of
     * its own while another frame has the movement. While it holds a button that turns the camera it has the movement too:
     * OnLeave of the frame that had it comes at the press, OnEnter after the release. What is dragged is dropped on the frame
     * that has the movement (mouse_focus).
     *
     * No script runs inside: OnLeave and OnEnter come with the next picture. But EXT_DRAWING_BLOCKED, below, is told to the
     * interface, whose handlers run inside and may do anything: look every number you hold up again after it. When the DLL goes
     * every frame is as before.
     *
     * 1, or 0 with nothing changed: a dead widget or no frame, an unknown flag, a button past the fifth. EXT_DRAWING_BLOCKED
     * in combat when the code that runs is tainted, for every frame, protected or not, and for 0 and 0 too: it decides which
     * frame below gets the click of the player. The interface is told then, as for a method of a script that is refused.
     */
    int (*set_mouse)(uint64_t frame, uint32_t flags, uint32_t buttons);
} ext_widgets_api;

/* ---- "objects", version 1: values of yours that scripts hold, with methods in C. */

/* A method. `fn` is called as a registered function is, by object:Name(...): the object is at index 1. */
typedef struct ext_method {
    const char* name;
    ext_lua_fn fn;
    void* user;
} ext_method;

/*
 * An object is a number for you and a userdata for the scripts. It lives while you hold it or while a script holds it.
 * The number is never an address, never 0 and never given again; the count is the one of the widgets and of the kept
 * functions. From the moment the collector has picked the object it is over: alive, push, hold and from_script answer
 * 0, even before `ended` is called.
 *
 * For a script, type() of an object is "userdata" and getmetatable() answers false; no field of it can be written, and
 * its methods are functions of C. The metatable and the methods carry no taint, whoever used them first.
 *
 * No function of this table ever raises a script error or runs a script. from_script, alive, hold and release allocate
 * nothing in Lua. create and push may: they stop the collector while they work, so that no finalizer of a script runs
 * inside them, put it back at the very threshold found, and answer 0 when the memory runs out. The taint of the code
 * that runs is left as found by all of them.
 */
typedef struct ext_objects_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * A type of objects, with or without a script context. The name and the methods are copied, `methods` may be null
     * when `count` is 0. Answers its number, good until the DLL goes, through every load of the interface; or 0: an
     * empty name or one already used, a method without a name or a function, the same method twice. A method is no
     * metamethod, whatever its name.
     *
     * `ended`, which may be null, is called once for each object that is over. It can come long after the last hold and
     * the last script let go, when the collector gets there, and at the latest when the script context closes. It can
     * come from inside any call that allocates in Lua, `create` included: no function of any table may be called in it,
     * and it raises nothing. When the script context closes, at each load of the interface, it is called for every
     * object, held or not, before the next context is made. It is never called once the call of EXT_HOST_STAGE_CLOSING
     * has returned; a method called later raises the error of a function that was removed.
     */
    uint32_t (*add_type)(const char* name, const ext_method* methods, uint32_t count, void (*ended)(uint64_t object));

    /*
     * A new object, held once. 0: no such type, no script context, or the memory runs out. No block of the Lua of the
     * client is larger than 16 MB, which leaves room for 524288 objects at once.
     */
    uint64_t (*create)(uint32_t type);

    /*
     * The object at `index`, when it is one of this type: the value there is the very userdata made for its number. 0
     * for any other value, a type that is not its own, an object that is over, a state that is null or not of the
     * context in place, an index that names no place of the stack. `state` may be a coroutine. It does not hold the
     * object: hold it before you keep the number.
     */
    uint64_t (*from_script)(void* state, int index, uint32_t type);

    /*
     * Pushes the object on `state`, which may be a coroutine: the same value each time. 1, or 0 with nothing pushed:
     * an object that is over, a state that is not of the context in place, a stack that cannot grow. The value carries
     * the taint of the code that runs, as any value pushed.
     */
    int (*push)(void* state, uint64_t object);

    /* 1 while the number stands for an object. */
    int (*alive)(uint64_t object);

    /* Holds the object once more. 1 held, 0 the object is over. */
    int (*hold)(uint64_t object);

    /*
     * Takes one hold back, `create` counting for one. With the last, the object lives as long as a script holds it.
     * On an object that is not held, or that is over: nothing.
     */
    void (*release)(uint64_t object);
} ext_objects_api;

/* ---- "xml", version 1: the interface files while the client loads them. */

/*
 * What `set_element` tells. A level is one element loaded into the object: its own, or a template. The function given
 * to set_element must ignore a moment it does not know: a later client may tell more of them the same way, and
 * `moments` says which ones a client tells.
 */
#define EXT_XML_BEFORE 1u /* the level is about to be loaded */
#define EXT_XML_AFTER 2u  /* the level is loaded, what the class of the object reads of it included */
#define EXT_XML_WHOLE 3u  /* every level is loaded; the OnLoad of the object has not run */
#define EXT_XML_BASE 4u   /* between BEFORE and AFTER: what every region reads of the level is loaded, nothing else */

/* What `level_taint` answers for a level that has no taint. Never the number of a taint. */
#define EXT_XML_CLEAN 1u

/* An element of an interface file. */
typedef struct ext_xml_node ext_xml_node;

/*
 * The three functions given to this table run on the main thread as the code of the client, as inside `as_own` of
 * "lua": the taint of an addon is set aside, no finalizer runs unless a script they run asks for a collection, and all
 * is put back as found after the call. What they leave on the stack of the context is removed, and of a coroutine that
 * runs. They must return, with `protect` around whatever may raise. A script error that leaves one all the same, raised
 * on the context or on a coroutine that runs, stops there, with a line in the log of the client, and the load goes on.
 * Each may be replaced or removed at any time; a call that runs goes on to its end.
 *
 * No function of this table ever raises a script error, and only load_template allocates in Lua: the text there says
 * what it catches. The others touch neither Lua nor the taint, but for run_with, which sets the taint its
 * function runs with. The function given to set_done runs as the three above do.
 *
 * A node is good during the call that gave it and never after. Outside such a call every function that takes one
 * answers 0 or null. Names of elements and keys of attributes are compared without regard to case. Every text given
 * to the client is copied; a text it gives is good until the node changes, or to the end of the call.
 *
 * Not told and not covered: the text of SimpleHTML, key bindings, the files of Battle.net, control points, fonts, and
 * the lists of templates a script gives to CreateTexture, CreateFontString, CreateAnimationGroup and CreateAnimation,
 * which take one name.
 */
typedef struct ext_xml_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * `fn` gets each interface file that was read and parsed, before anything of it is loaded: the files of the tables
     * of contents, those they include and those of the addons. `file` is the name the client opened, `root` the
     * outermost element (Ui). This is the only call in which the tree may be changed, and only the tree of `root`.
     * What is added is loaded with the taint of the file, as the rest of it.
     */
    void (*set_parsed)(void (*fn)(const char* file, ext_xml_node* root));

    /*
     * `fn` is told of each frame, region (texture, font string, title region), animation group and animation made from
     * an element, or by a script from a template; a frame a script makes has an element in every case, made of the
     * arguments of CreateFrame. `widget` is its number in "widgets", `node` the element of the level, to be read only.
     *
     * The order, for an element that inherits a template: BEFORE of the element, BEFORE of the template, BASE of the
     * template, AFTER of the template, BASE of the element, AFTER of the element, WHOLE of the element. For an object a
     * script makes from a template with another function than CreateFrame, the level and the node are those of the
     * template. At WHOLE the frames inside a frame
     * and the animations of a group are whole themselves and their OnLoad has run. The node is null at WHOLE of an
     * animation inside a group. The layer a frame gives to a region, and the place a button, a slider or a status bar
     * gives to its textures, are set after the WHOLE of the region.
     *
     * BASE is told for each level of a frame, a texture, a font string and a title region, and never for an animation
     * group or an animation. The level has then given the object what every region reads, and no more: its size, its
     * anchors, its place under the key of parentKey in its parent, and its animation groups, each whole. Not read
     * yet: whether it is hidden, the strata, the layers, the frames, the Scripts and all else a frame reads, and what
     * the class of the object reads, such as the file of a texture or the text of a font string. The templates of the
     * level are loaded before, each with its own BEFORE, BASE and AFTER. BASE is told only by a client whose
     * `moments` says so.
     *
     * A hidden frame that is shown at its WHOLE gets its OnShow there, before its OnLoad, and once more after it.
     *
     * A script `fn` runs may destroy the object: the client looks its number up after the call, and leaves the rest of
     * the element out when it is dead. The function of a script that was making it then answers nil.
     */
    void (*set_element)(void (*fn)(uint32_t moment, uint64_t widget, const ext_xml_node* node));

    /*
     * `fn` gets each script file named by a table of contents, a Script or an Include element, once read and before it
     * is compiled: `text`, `size` bytes and no zero after them. Answer nonzero with another source in `other` and its
     * size in `other_size` to have that one run instead: it is copied as `fn` returns, and runs under the name and with
     * the taint of the file. The checksum of the interface stays the one of the file. 0, or a null `other`: the file
     * runs as it is. Never called for a file under the WTF folder, whichever way its name is written, nor for the
     * scripts written inside an interface file.
     */
    void (*set_source)(int (*fn)(const char* file, const char* text, size_t size, const char** other, size_t* other_size));

    /* The name of the element. */
    const char* (*name)(const ext_xml_node* node);

    /* The text in the element, its pieces put together; null for none. */
    const char* (*text)(const ext_xml_node* node);

    /* The value of an attribute; null when it is not there. */
    const char* (*attribute)(const ext_xml_node* node, const char* key);

    /* The attribute at `index`, from 0. 1, or 0 with nothing written past the last. A null pointer is not written. */
    int (*attribute_at)(const ext_xml_node* node, uint32_t index, const char** key, const char** value);

    /* The nodes around; null for none. A template has no parent and no next. */
    ext_xml_node* (*parent)(const ext_xml_node* node);
    ext_xml_node* (*first_child)(const ext_xml_node* node);
    ext_xml_node* (*next)(const ext_xml_node* node);

    /*
     * The changes: in the call of set_parsed that runs, the innermost one, on the nodes of its tree. For any other
     * node, one that was removed included, they answer 0 or null and change nothing.
     *
     * set_name: 0 for an empty name. set_text: null or empty takes the text away. set_attribute: replaces, or adds at
     * the end; a null value takes the attribute away, and 1 is the answer when there was none; 0 for an empty key.
     */
    int (*set_name)(ext_xml_node* node, const char* name);
    int (*set_text)(ext_xml_node* node, const char* text);
    int (*set_attribute)(ext_xml_node* node, const char* key, const char* value);

    /*
     * A place in the tree is a parent and its child `before`, null for the last place; a `before` that is not a child
     * of `parent` is refused. add: a new element. copy: a copy of the node and of all under it, which may go under the
     * node itself. move: 0 for the root and for a place under the node itself. remove: 0 for the root; the node and all
     * under it can be read to the end of the call and have no other use, its own parent and next are null.
     */
    ext_xml_node* (*add)(ext_xml_node* parent, ext_xml_node* before, const char* name);
    ext_xml_node* (*copy)(const ext_xml_node* node, ext_xml_node* parent, ext_xml_node* before);
    int (*move)(ext_xml_node* node, ext_xml_node* parent, ext_xml_node* before);
    int (*remove)(ext_xml_node* node);

    /*
     * Loads one more level into `widget`, a texture, a font string, an animation group or an animation: the template
     * `name`, one name. Only in the function of set_element, at BEFORE or AFTER of this very widget, not at BASE, and
     * not while the function runs for another one inside it. The level has its own BEFORE and AFTER: the function is entered again
     * before this one returns. As with `inherits`, what is loaded last wins: a level writes what it says, and a few
     * values it does not say (the offset of an animation group, what an animation changes) go back to their default.
     *
     * 1, or 0: another moment, a widget that is dead or of another kind, a template that is missing or that is being
     * loaded, itself or by way of another; or a script error stopped the load, told to the error handler of the
     * interface unless the memory ran out, and what was loaded until then stays. The templates it took are free after it.
     *
     * A template stays as it is while it is loaded, by this function or otherwise. When a file of the client defines in
     * that time one of the name of a template of an addon, the new one takes its place once the load of the old one is
     * over; it never takes the place of another one of the client, and one of an addon takes the place of none. A frame
     * reads its template twice, once for all but its child frames and once more for these: a definition that comes
     * during the first serves the second.
     *
     * Security. The level is loaded with the taint of the template when it has one, else with the one that was in place
     * where the client called the function of set_element, or with the one of the script that runs when that is
     * tainted. That the function itself runs as the code of the client changes nothing. The taint, the stack and the
     * threshold of the collector are as found after it. The collector is stopped while the level is loaded, the OnLoad
     * scripts of the animations of a region included: nothing is raised, and no finalizer runs unless a script of the
     * level asks for a collection, which starts the collector again for the rest of the level.
     */
    int (*load_template)(uint64_t widget, const char* name);

    /* ---- From here on: struct_size of 176 and more. A client that says 152 does not have them. */

    /*
     * A number that stands for the taint of the level the function of set_element is told of. Only in that function,
     * at BEFORE, BASE or AFTER of this very widget and not while the function runs for another one inside it.
     *
     * The taint of a level is the one of the template, when the level is a template that has one, a template an
     * addon defined, or an element written inside such a template, at any depth: the animations in a template of a
     * texture are of the addon of that template. Else it is the one that was in place where the client called the
     * function: the one of the file that is loaded, or of the script that makes the object when that script is
     * tainted. EXT_XML_CLEAN when there is none.
     *
     * The client changes what is in place for a frame only: while it loads a template into a frame, the taint in
     * place is the one of the template, none for a template of its own, whoever makes the frame, and what the client
     * writes for that level is clean. So a template of the client answers EXT_XML_CLEAN in a frame an addon makes,
     * in a file or by CreateFrame, as does an element inside that template; in a texture or another object an addon
     * makes it answers the taint of the addon.
     *
     * 0 for no answer: another moment, another widget, another function of this table or none, or no number is
     * left (sixteen million taints). One taint has one number, the same at each call. A number is good until the
     * client closes, across a reload of the interface too, and there is nothing to free. It is no address and tells
     * nothing of one; it is no number of "widgets" either.
     *
     * Raises nothing, runs no script, and touches neither Lua nor the taint.
     */
    uint64_t (*level_taint)(uint64_t widget);

    /*
     * Runs `fn(data)` once, before it returns, with the taint `taint` stands for, a number level_taint answered: what
     * `fn` pushes, writes and makes carries that taint, and a script it calls runs with it, as if the addon itself ran
     * there; a script run by `execute` of "interface" or inside `as_own` of "lua" does not, since these put the taint
     * aside. A tainted value `fn` reads puts its own taint in place for the rest of `fn`, as it does for the code of
     * the client that reads it: what is written from there on carries the taint of that value. With EXT_XML_CLEAN
     * the taint in place stays, and changes the same way: in the function of set_element that is none, inside
     * another `fn` of run_with it is the one of that `fn`. So run_with never takes a taint away.
     *
     * Only in the functions given to set_element, at any moment, and to set_done, and in what they
     * call. 1, or 0 with `fn` not called: a number level_taint never answered, a null `fn`, any other place.
     *
     * After `fn` the taint is the one found, and what `fn` left on the stack of the context, and of a coroutine that
     * runs, is removed. The collector stays as the function of set_element or set_done has it: no finalizer runs
     * unless a script `fn` runs asks for a collection.
     *
     * Raises nothing of its own and allocates nothing in Lua. `fn` must return, with `protect` around whatever may
     * raise. A script error that leaves `fn` all the same is one that leaves the function of set_element or set_done
     * it was called in: it stops there, with a line in the log of the client, the taint and the stacks are put back
     * as that function found them, and the load goes on.
     */
    int (*run_with)(uint64_t taint, void (*fn)(void* data), void* data);

    /*
     * `fn` is told once of the end of each outermost load: the load of an object that begins while no other runs.
     * Such a load is the one of a frame an interface file makes at its top, or of an object a script makes while no
     * load runs: a frame by CreateFrame, with a template or without one; a texture, a font string, an animation
     * group or an animation by the function that creates it, with a template. `widget` is the number of that object
     * in "widgets".
     *
     * `complete` is 1 when the object is whole and alive: every level of it and of all it holds is loaded, the
     * WHOLE of each was told and its OnLoad has run. For an object a script makes, `fn` is called before the function
     * of the script returns. An OnLoad that fails with a script error does not stop a load: the client tells its
     * error handler and goes on.
     *
     * `complete` is 0 when the object was destroyed during the load, or when a script error stopped the load: one
     * raised through the client itself where no script of the load catches it, as when the memory runs out or a
     * metamethod of the table of an object raises, and caught further out, by the script that was making the object
     * or by the client. `fn` is then called where the error is caught, before what catches it goes on, and maybe
     * with no memory left. `widget` is then only good to drop what waits for it: the object may be dead or half
     * made.
     *
     * An object made inside another load has no call of its own, the one of the outermost object stands for it:
     * an element inside the element, and what a script makes while the load runs, in an OnLoad or in the function of
     * set_element. When `fn` is called the load is over: what `fn` makes begins an outermost load, with its own call
     * before this one returns.
     *
     * No call: for an object a script makes without any level, such as CreateTexture without a template; for an
     * object that got no number; for a load that had begun when `fn` was given. An object made inside such a load
     * after `fn` was given counts as outermost.
     *
     * `fn` runs as the three functions at the head of this table do, and level_taint answers 0 in it.
     */
    void (*set_done)(void (*fn)(uint64_t widget, int complete));

    /* ---- From here on: struct_size of 184 and more. */

    /*
     * The moments this client tells the function of set_element: bit (1 << moment) for each, so 30 for BEFORE,
     * AFTER, WHOLE and BASE. A client whose struct_size ends before this member tells BEFORE, AFTER and WHOLE and no
     * other: read it as 14 there. It is the same from the start of the client to its end.
     */
    uint32_t moments;
} ext_xml_api;

/* ---- "progress", version 1: a window of the client that shows how far a job is. */

/*
 * Every function may be called from any thread, and two threads may be in them at once: `close` while an `update` runs is
 * safe. Not from DllMain: `open` and `close` wait for a thread that starts or ends, which Windows holds back until DllMain
 * returns. They work from ext_host_start on, before the game has a window or a graphics device and while it plays.
 *
 * The window lives and is drawn on a thread of its own: it needs no message of the thread that opened it, which may work
 * without a pause. Several may be open at once; each is placed a step beside the others.
 *
 * It is made of the standard controls of the system, 440 by 134 pixels inside its frame at 96 dots per inch, more on a
 * screen that is scaled: a message of four lines at most, the rest is cut, and under it a bar and a cancel button. Its
 * place: the upper left corner of the screen without the taskbar, of the screen the game is on once the game has a window.
 *
 * While the game has a window this one takes no focus, not even when it is clicked, and it stays above a game that fills
 * its screen.
 *
 * The player cancels, with EXT_PROGRESS_CANCEL, by the cancel button or the button of the title bar: the cancel button turns
 * grey, is_cancelled answers 1 from then on, and it is yours to stop the job. The window stays until `close`. Without the
 * flag the cancel button is grey from the start, and the player can only move or minimise the window.
 *
 * What is still open when the call of EXT_HOST_STAGE_CLOSING has returned is closed by the client, and so is what the DLL
 * leaves open when it is unloaded.
 */

/* A window. 0 is none. A number is never used again. */
typedef uint64_t ext_progress_handle;

/* Flags of a description. */
#define EXT_PROGRESS_CANCEL 1u   /* the player may cancel */
#define EXT_PROGRESS_NO_TOTAL 2u /* the bar never has a total, whatever the totals given: it fills over and over */

/*
 * What `open` shows. The texts are UTF-8, copied during the call, at most 8192 bytes of each. Each may be null: the title
 * and the label of the cancel button then get the default of the client, the message shows nothing.
 */
typedef struct ext_progress_desc {
    uint32_t struct_size; /* sizeof(ext_progress_desc) */
    uint32_t flags;       /* EXT_PROGRESS_* */
    const char* title;    /* of the window */
    const char* message;  /* above the bar; \n starts a new line */
    const char* cancel_label; /* & underlines the next letter, && is one & */
    uint32_t total; /* the steps of the job; 0: not known, as with EXT_PROGRESS_NO_TOTAL until an update gives a total */
} ext_progress_desc;

typedef struct ext_progress_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * Opens a window and returns once it exists. 0 when it cannot be made, or for a description that is null, smaller
     * than the one of this version, or with a flag that is not one of those above.
     */
    ext_progress_handle (*open)(const ext_progress_desc* desc);

    /*
     * `current` steps of `total` are done; `total` 0: not known. `message` replaces the text, null leaves it as it is, ""
     * empties it. It waits for nothing: the window shows the last state given, thirty times a second. 1; 0 for a handle
     * that is not open.
     */
    int (*update)(ext_progress_handle handle, uint32_t current, uint32_t total, const char* message);

    /* 1 once the player has cancelled, else 0; 0 for a handle that is not open. */
    int (*is_cancelled)(ext_progress_handle handle);

    /* Closes the window and returns once it is gone. 1; 0 for a handle that is not open. */
    int (*close)(ext_progress_handle handle);
} ext_progress_api;

/* ---- "shaders", version 1: the translated Direct3D 9 programs of the client. */

/*
 * The client draws with Vulkan. The Direct3D 9 programs of the game (.bls files) are translated once and kept in a pack,
 * Cache\Vulkan\Shaders.pack: the first start makes it from the .bls files of the open archives, or of the storage the
 * client takes its files from, behind a window, between EXT_HOST_STAGE_ENGINE and the graphics device. A program the pack
 * does not hold is translated by its first draw, which waits for it. That is the case of the programs of a patch added after the pack was made, and of a file whose name is in
 * no "(listfile)" of the archives or of the storage: one in a patch folder without that file, or one that only a provider of "files" knows.
 *
 * Every function may be called from any thread, from ext_host_start on.
 */

/* The most bytes of code of one program, and of a whole .bls file. */
#define EXT_SHADERS_CODE_MAX 0x10000u
#define EXT_SHADERS_FILE_MAX 0x1000000u

/* What `add` and `add_file` answer. */
#define EXT_SHADERS_NOTHING 0      /* null or empty arguments, no memory, or the client closes: some may be added */
#define EXT_SHADERS_ADDED 1        /* the pack holds them all, translated now or before */
#define EXT_SHADERS_REFUSED 2      /* the pack holds all but those `refused` was called for */
#define EXT_SHADERS_NOT_SHADERS 3  /* neither a program nor a whole .bls file; nothing added */
#define EXT_SHADERS_NOT_FOUND 4    /* no such file, or the archives are not open yet */
#define EXT_SHADERS_TOO_LARGE 5    /* more than EXT_SHADERS_FILE_MAX bytes; nothing added */
#define EXT_SHADERS_NOT_READ 6     /* the file cannot be read whole, or is still to come from the server */

/* What `rebuild` answers; 0 when nothing is asked. */
#define EXT_SHADERS_THIS_START 1
#define EXT_SHADERS_NEXT_START 2

/* Flags of ext_shaders_info. */
#define EXT_SHADERS_READY 1u /* the pack was found or made; without it, it is still to be made at this start */
#define EXT_SHADERS_MADE 2u  /* it was made at this start */
#define EXT_SHADERS_AGAIN 4u /* `rebuild` was called for it and has not taken place */

typedef struct ext_shaders_info {
    uint32_t struct_size; /* sizeof(ext_shaders_info), set by you before the call */
    uint32_t flags;       /* EXT_SHADERS_READY and the others */
    uint32_t programs;    /* the distinct programs */
    uint32_t modules;     /* their translations: a program has one for each way it is drawn */
    uint32_t refused;     /* those of the modules that stand for a program that cannot be translated */
    uint32_t added;       /* those of the modules that are not in the file yet: the end of the client writes them */
    uint64_t bytes;       /* the size of the file */
} ext_shaders_info;

/*
 * Called for each program that cannot be translated, during `add` or `add_file` and on their thread. `permutation` is its
 * number in the .bls file, 0 for a program alone; `why` is a line in English, valid during the call.
 */
typedef void (*ext_shaders_refused)(void* user, uint32_t permutation, const char* why);

typedef struct ext_shaders_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * What the pack holds. 1, or 0 for a null structure or a size smaller than this one. It waits while the pack is
     * written, a few tenths of a second.
     */
    int (*info)(ext_shaders_info* info);

    /*
     * Asks for the pack to be made again from the archives. Until the call of EXT_HOST_STAGE_ENGINE has returned it is
     * made at this start: EXT_SHADERS_THIS_START, and what was added at this start stays. Later it is made at the next
     * start: EXT_SHADERS_NEXT_START; the pack in use does not change. 0 when the demand cannot be written in the Cache
     * folder.
     */
    int (*rebuild)(void);

    /*
     * Has the pack hold programs: the bytecode of one (vs_1_1 to vs_3_0, ps_1_1 to ps_3_0), or a whole .bls file. Each
     * is translated in the ways the client draws it, a pixel program with and without the alpha test, a vertex program
     * with the bones of a model in registers and in a buffer when it can draw one: no draw waits for it later. One way is
     * left to the first draw, a vertex program with clip planes.
     *
     * It only fills the pack. The program is drawn when the client loads the same bytes as a .bls file, from an archive
     * or from the provider of "files". The pack is lost with a new version of the client or a `rebuild`: call it at each
     * start, for a program that is there it costs a few microseconds.
     *
     * It works on the calling thread, a few milliseconds for a large program of the game: a whole file on the main thread
     * during the game is a pause that can be seen. `refused` may be null; it must not block, as `write` of "files".
     */
    int (*add)(const void* bytes, uint32_t size, ext_shaders_refused refused, void* user);

    /*
     * `add` for a .bls file by its name (Shaders\Pixel\ps_3_0\Name.bls), read as the client would: the resolver and the
     * provider of "files" are asked. From EXT_HOST_STAGE_ENGINE on for a file of the archives.
     */
    int (*add_file)(const char* name, ext_shaders_refused refused, void* user);
} ext_shaders_api;

/* ---- "looks", version 1: the choices that make the look of a character, for the newer player models. */

/*
 * A character is drawn from one choice (a row of ChrCustomizationChoice) for each option of its model (ChrModel). A
 * list gives choices to a subject: EXT_LOOK_CREATION, the character of the creation screen, or the GUID of a player,
 * wherever that player is drawn: selection screen, world, frames of the interface, and the corpse that player leaves.
 * A list is kept by subject, also when nobody of that subject is there: set before the character comes, it is the look
 * it comes with. An option the list does not name, or whose entry is left out, is decided by the five bytes of
 * appearance, then by the class, then by its first choice open to a new character. So without a list a character has
 * the look of its bytes.
 *
 * When a list changes on a character that is drawn, the old look stays until the new one is whole. The last list wins.
 * A list that names another model has the model made again, on every screen.
 *
 * A list lives until clear or until the DLL is unloaded: a change of race, sex or class on the creation screen, leaving
 * it, a logout and a reload of the interface keep it. After a change of race or sex its entries are
 * EXT_LOOK_OTHER_MODEL. As all that the client was given, the lists go when EXT_HOST_STAGE_CLOSING has returned.
 *
 * Where several characters of one subject are there (a unit of the world and its copies in frames of the interface),
 * state, list and shown speak of the character itself, never of a copy.
 *
 * Without the newer files a list is kept and answers its revision, `newer` is 0 and its fates are
 * EXT_LOOK_NOT_JUDGED.
 *
 * Main thread only, from any screen. No function raises a script error, runs a script or touches the taint. The
 * function of set_shown runs as the code of the client, outside any script.
 */
#define EXT_LOOK_CREATION 0ull      /* the subject of the creation screen */
#define EXT_LOOK_CHOICES_MAX 64u    /* the longest list */

/* The places of hide_worn. Left and right are those of the character. */
#define EXT_LOOK_LEFT_SHOULDER 0x1u
#define EXT_LOOK_RIGHT_SHOULDER 0x2u
#define EXT_LOOK_HELMET 0x4u
#define EXT_LOOK_BELT_BUCKLE 0x8u

/* What becomes of an entry. Judged on the character of the subject. */
#define EXT_LOOK_KEPT 0u             /* drawn */
#define EXT_LOOK_UNKNOWN_CHOICE 1u   /* no such choice in the tables */
#define EXT_LOOK_OTHER_MODEL 2u      /* its option is one of another model: another race or sex */
#define EXT_LOOK_OPTION_MISMATCH 3u  /* it names another option than the one of its choice */
#define EXT_LOOK_DUPLICATE_OPTION 4u /* a later entry names the same option */
#define EXT_LOOK_NEEDS_CHOICE 5u     /* it needs another choice the look does not have */
#define EXT_LOOK_NOT_JUDGED 255u     /* no character of the subject with a newer model */

typedef struct ext_look_choice {
    uint32_t option; /* ChrCustomizationOption; 0: the one of the choice */
    uint32_t choice; /* ChrCustomizationChoice */
} ext_look_choice;

typedef struct ext_look_state {
    uint32_t revision;       /* of the last set or clear; 0: never set. One counter for all subjects, it only grows */
    uint32_t shown_revision; /* the one the character shows whole; revision when it is done. 0 with a 3.3.5 model */
    uint32_t drawn;          /* 1: a character of the subject is there; 0: none, and all but revision is 0 */
    uint32_t newer;          /* 1: it is drawn with a newer model; 0: with a 3.3.5 one, which a list does not change */
    uint32_t model;          /* ChrModel */
    uint32_t race, sex, class_id; /* on the creation screen, those chosen there now */
    uint32_t set_count;      /* entries of the list */
    uint32_t kept_count;     /* those that are EXT_LOOK_KEPT */
} ext_look_state;

typedef struct ext_looks_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * Sets the list of a subject in place of the one it had; copied. Of two entries for one option the later wins. A
     * count of 0 is clear. A list that leaves the same choice for every option as the one it has changes nothing, in
     * whatever order; `list` then answers the entries first given. Answers the revision; 0, and nothing is done, when
     * `choices` is null with a count, when the count is above EXT_LOOK_CHOICES_MAX, or when the data has no newer looks:
     * so it is before the client has read its tables, which it does after EXT_HOST_STAGE_ENGINE and before the first
     * load of the login screen (set_load of "interface").
     */
    uint32_t (*set)(uint64_t subject, const ext_look_choice* choices, uint32_t count);

    /* Forgets the list of a subject. Answers the revision; 0 when the subject never had a list. */
    uint32_t (*clear)(uint64_t subject);

    /* Fills `size` bytes of `out` at most. 1 for any subject; 0 when `out` is null. */
    int (*state)(uint64_t subject, ext_look_state* out, uint32_t size);

    /*
     * The list as it was set, and in `fates`, when not null, what becomes of each entry, judged now. Writes `capacity`
     * entries at most; answers the count of the list, so that a null `out` counts.
     */
    uint32_t (*list)(uint64_t subject, ext_look_choice* out, uint32_t* fates, uint32_t capacity);

    /*
     * The whole look of the character of the subject: one choice for each option of its model, in the order of the
     * options, whether it comes from the list, the bytes or a default. Same rule for `capacity` and the answer; 0
     * without a character drawn with a newer model. It is the look the list asks for now: the character shows it once
     * shown_revision is revision.
     */
    uint32_t (*shown)(uint64_t subject, ext_look_choice* out, uint32_t capacity);

    /*
     * Called when a character of `subject` shows a look whole for the first time, then each time the revision it shows
     * changes. Never from inside `set` or `clear`; they may be called from it, what they change is told later. One
     * function; null to remove it. An item put on is not told, nor the copies the frames of the interface make of a
     * character, nor a character drawn with a 3.3.5 model.
     */
    void (*set_shown)(void (*fn)(uint64_t subject, uint32_t revision));

    /*
     * Has the client not draw what a subject wears at `places`, EXT_LOOK_LEFT_SHOULDER and the others together, and draw
     * it at all the other places: 0 shows everything again. It works with 3.3.5 models too, and without the newer files.
     *
     * The model worn there is hidden, with its particles, its light, its shadow and the glow of its enchantment. What a
     * spell or another effect holds at the same point stays, and the item is worn as before. The hair, the ears and all
     * else a helmet covers are drawn again while it is hidden.
     *
     * It is kept by subject as a list is, but apart from it: clear leaves it, and set_shown is not called for it. It
     * holds for all that the character puts on later, through a change of model and a loading screen, in the frames of
     * the interface, on the corpse and while a player has the look of somebody else, clothes included. It ends with the
     * next call or when the DLL is unloaded: then everything is shown again. A character that is drawn changes in the
     * coming frames and keeps its model.
     *
     * Some newer armour is one piece that moves with the bones of the body, both shoulders together. It is never hidden,
     * nor is what it covers shown.
     *
     * Answers 1 when it is done, or kept while nobody of the subject is there; 2 when it is too, but the character now
     * wears such a piece at one of `places`, which is still drawn; 0, and nothing changes, for a bit that is no place.
     * The answer is of what is worn now: the same call again judges it anew and changes nothing.
     *
     * Ask EXT_TABLE_NEEDS(ext_looks_api, hide_worn) first.
     */
    int (*hide_worn)(uint64_t subject, uint32_t places);
} ext_looks_api;

/* ---- "rows", version 1: the 3.3.5 tables of the game (.dbc) as the client holds them, read only. */

/*
 * A row is at a place, from 0, in the order of the file. A column is its number in the 3.3.5 file, from 0: an element of
 * an array is a column of its own, and so is a column of one byte. A localised text is 17 columns, and any of them gives
 * the text of the language of the client. The names of the columns are not here.
 *
 * These are the rows of the 3.3.5 files alone. The client never changes one from a newer table (.db2): `newer` says that an
 * extension gave it such a one beside the table, whose rows "tables" answers.
 *
 * The client reads its tables once, after EXT_HOST_STAGE_ENGINE and before the first load of the login screen (set_load
 * of "interface"): until then `find` answers null, and so it does in ext_host_start. From then on a table, a place and a
 * text hold until the client closes, and may be kept.
 *
 * Any thread, without a lock. A table that `find` did not give, a place or a column there is not, a null `out`: 0 or
 * null, EXT_ROWS_NONE from `place`, and nothing is written.
 *
 * What the client reads can be changed, from the main thread: `use_newer` before it reads its tables, `give_spells` once
 * it has read them, and a spell that is in no list when it is first needed (set_spell_giver). What `find` and the others answer
 * stays the 3.3.5 file; `spell` answers what the client uses.
 */
#define EXT_ROWS_NONE 0xFFFFFFFFu /* no such row */

typedef struct ext_rows_table {
    uint32_t struct_size; /* sizeof(ext_rows_table), set by you before the call */
    uint32_t rows;        /* the places are 0 to rows - 1 */
    uint32_t columns;     /* of the 3.3.5 file, a localised text counted as its 17 */
    int32_t least_id;     /* the lowest and the highest number of a row; both 0 without rows */
    int32_t most_id;
    int32_t newer;        /* 1: the client also has the rows of a .db2 of this name; else 0 */
} ext_rows_table;

/*
 * A spell given whole. Each field means what the column of Spell.dbc means, and holds the numbers of the 3.3.5 client:
 * its kinds of effects, auras, targets and powers, its flags. Four things are given by value where the file has the number of
 * a row of another table: the cast time, the duration, the range, and the radius of an effect.
 *
 * Set all of a struct to 0 first, then what the spell has. 0 is "none" everywhere, but for `equipped_item_class`: -1.
 *
 * The four structs grow at their end only. `struct_size` is the sizeof of yours, the same in all the elements of one array: it
 * is also the step from one to the next. What a shorter one does not have counts as 0.
 */

/* The most effects of a spell, whose places are 0 to 31, the most costs, and the most visuals of its list. */
#define EXT_SPELL_EFFECTS_MOST 32u
#define EXT_SPELL_COSTS_MOST 8u
#define EXT_SPELL_VISUALS_MOST 256u
#define EXT_SPELL_VARIABLES_MOST 4096u /* bytes, without the 0 at the end */

/* ext_spell_effect::has */
#define EXT_SPELL_EFFECT_RADIUS 1u /* the three of the radius are read; without it the effect has no radius */

typedef struct ext_spell_effect {
    uint32_t struct_size; /* sizeof(ext_spell_effect) */
    uint32_t index;       /* its place in the spell, 0 to 31, each once; places may be left out. The one at 0 says what the spell mainly is */
    uint32_t has;         /* EXT_SPELL_EFFECT_ flags */

    int32_t effect; /* what it does; 0: nothing */
    int32_t aura;   /* what its aura does, for an effect that puts one on */

    /* The amount goes from base_points + 1 to base_points + die_sides, and grows by points_per_level. */
    int32_t base_points;
    int32_t die_sides;
    float points_per_level;
    float points_per_combo;  /* more for each combo point */
    float bonus_coefficient; /* the share of the spell power */

    int32_t target_a;
    int32_t target_b;
    float radius; /* in yards */
    float radius_per_level;
    float radius_most;
    int32_t chain_targets;
    float chain_amplitude; /* what each next target of a chain gets of the one before; the texts show it too */

    int32_t aura_period; /* in milliseconds, of a periodic aura */
    float amplitude;     /* what the amount is multiplied by for some kinds, as the health of a leech */
    int32_t mechanic;
    int32_t misc_value;
    int32_t misc_value_b;
    int32_t item;            /* the item it makes or needs */
    int32_t trigger_spell;   /* the spell it casts or teaches */
    uint32_t class_mask[4];  /* the spells of the class it changes, against `class_mask` of ext_spell */
} ext_spell_effect;

/*
 * One of the costs of a spell that has several, or whose cost depends on an aura: it counts while `required_aura` is 0 or is on the
 * caster. The first that counts is what the scripts are told and what the texts name; all that count must be paid, and the tooltip
 * shows each of them.
 *
 * A kind of power above 6 has no bar in this client and the unit has no amount of it: the client never refuses a cast for it, and
 * leaves that to the server. Its cost is shown when `text` names a text of the interface that is there, and not at all otherwise.
 */
typedef struct ext_spell_cost {
    uint32_t struct_size; /* sizeof(ext_spell_cost) */
    int32_t power_type;   /* as in ext_spell */
    int32_t cost;
    int32_t cost_per_level;
    float cost_percent; /* as power_cost_percent */
    int32_t per_second;
    int32_t per_second_per_level;
    int32_t required_aura; /* a spell whose aura the caster must have for this cost; 0: always */
    const char* text;      /* for a kind above 6: the name of a text with one %d, "HOLY_POWER_COST"; copied; null: not shown */
} ext_spell_cost;

/*
 * One of the visuals of a spell that has several. Of those whose conditions all hold, the ones of the highest priority are left, and one
 * of them is drawn by lot: `probability` is its weight beside the others, any size, and one of weight 0 is taken only when all of them have 0.
 *
 * A condition is a number of yours: the client has no table of them and asks the function of set_visual_condition ("spells") whether
 * one holds. 0: none. Without that function one with a condition is never taken.
 *
 * The choice is made when a cast starts, or when it goes if nobody saw it start, and is that of the whole cast: what is held, what
 * flies, the impact, the channel, the area and the auras it puts on. An aura or an area whose cast was not seen makes its own, and
 * keeps it until it ends.
 */
typedef struct ext_spell_visual {
    uint32_t struct_size; /* sizeof(ext_spell_visual) */
    int32_t visual;       /* a row of SpellVisual.db2; one that is not there is left out of the choice */
    int32_t priority;
    float probability;
    uint32_t caster_player_condition;
    uint32_t caster_unit_condition;
    uint32_t viewer_player_condition; /* the viewer: the player of this client */
    uint32_t viewer_unit_condition;
} ext_spell_visual;

/* What the two functions of set_spell_giver answer beside 0 and 1: the DLL is not ready to say, ask again. */
#define EXT_SPELL_LATER 2

/* ext_spell::has. Without its flag the spell has none, and the fields are not read. */
#define EXT_SPELL_CAST_TIME 1u /* without it: at once */
#define EXT_SPELL_DURATION 2u
#define EXT_SPELL_RANGE 4u /* without it: on the caster */

/* The highest number of a spell. */
#define EXT_SPELL_ID_MOST 0xFFFFFFu

typedef struct ext_spell {
    uint32_t struct_size; /* sizeof(ext_spell) */
    int32_t id;           /* 1 to EXT_SPELL_ID_MOST */

    /* In the language of the client, UTF-8, copied. Null is the empty text. */
    const char* name;
    const char* subtext; /* the line under the name: "Rank 2" */
    const char* description;
    const char* aura_description;

    const ext_spell_effect* effects; /* in any order; null for none */
    uint32_t effect_count;           /* 0 to EXT_SPELL_EFFECTS_MOST */
    uint32_t has;                    /* EXT_SPELL_ flags */

    /* What it is. */
    uint32_t school_mask;
    int32_t category; /* SpellCategory */
    int32_t dispel_type;
    int32_t mechanic;
    int32_t defense_type;
    int32_t prevention_type;
    uint32_t attributes[8]; /* Attributes, then AttributesEx, ExB to ExG */
    int32_t class_set;      /* the class whose modifiers count */
    uint32_t class_mask[4];
    int32_t difficulty; /* SpellDifficulty */

    /* Its times, in milliseconds. The levels are those above base_level. */
    int32_t cast_time;
    int32_t cast_time_per_level;
    int32_t cast_time_least;
    int32_t duration; /* -1, with duration_most -1: until it is taken off */
    int32_t duration_per_level;
    int32_t duration_most;
    int32_t recovery_time;
    int32_t category_recovery_time;
    int32_t start_recovery_category; /* 133: the global cooldown */
    int32_t start_recovery_time;

    /* Its range, in yards: on an enemy, and on a friend. */
    float range_least;
    float range_most;
    float range_least_friend;
    float range_most_friend;
    uint32_t range_flags; /* 1: melee, 2: ranged weapon */
    float speed;          /* of its missile, in yards a second; 0: it hits at once */
    int32_t missile;      /* SpellMissile */

    /* Its cost, when it has one alone. With a cost_count the six from power_type to power_per_second_per_level are not read. */
    int32_t power_type; /* -2: health, 0 to 6: mana, rage, focus, energy, happiness, runes, runic power, 7 to 127: see ext_spell_cost */
    int32_t power_cost;
    int32_t power_cost_per_level;
    float power_cost_percent; /* of the base power, to four places after the point; what it makes of that power loses its own: 0.4 of 1250 is 5, of 1200 it is 4 */
    int32_t power_per_second;
    int32_t power_per_second_per_level;
    int32_t rune_cost;     /* SpellRuneCost */
    int32_t power_display; /* PowerDisplay */

    /* Its levels. */
    int32_t base_level;
    int32_t spell_level;
    int32_t max_level;
    int32_t max_target_level;

    /* What ends it, what sets it off, how it stacks. */
    uint32_t interrupt_flags;
    uint32_t aura_interrupt_flags;
    uint32_t channel_interrupt_flags;
    uint32_t proc_flags;
    int32_t proc_chance;
    int32_t proc_charges;
    int32_t stacks; /* the most its aura takes */

    /* What the caster must be. */
    uint32_t shapeshift_mask[2];
    uint32_t shapeshift_exclude[2];
    int32_t caster_aura_state;
    int32_t caster_aura_state_exclude;
    int32_t caster_aura_spell;
    int32_t caster_aura_spell_exclude;
    uint32_t facing_flags;
    int32_t spell_focus;      /* SpellFocusObject */
    int32_t areas;            /* AreaGroup */
    int32_t min_faction;
    int32_t min_reputation;
    int32_t required_aura_vision;

    /* What the target must be. */
    uint32_t target_flags;
    uint32_t target_creature_types;
    int32_t target_aura_state;
    int32_t target_aura_state_exclude;
    int32_t target_aura_spell;
    int32_t target_aura_spell_exclude;
    int32_t max_targets;

    /* What it takes. */
    int32_t totem[2];
    int32_t totem_category[2]; /* TotemCategory */
    int32_t reagent[8];
    int32_t reagent_count[8];
    int32_t equipped_item_class; /* -1: none. 0 is a class of items */
    int32_t equipped_item_subclasses;
    int32_t equipped_item_slots;

    /*
     * How it shows. `visual`: the one it has, and the one for a player who wants less blood, 0 when it is the same. Each is looked
     * up as for a spell of Spell.dbc: the row of SpellVisual.db2 when the client uses that file and it has the number, else the
     * one of SpellVisual.dbc. An icon is a row of SpellIcon, or the number of a file when `icon_file` is not 0: a script is then given
     * its digits where it had a path ("files" says what takes them). The active one is shown while the spell is on.
     */
    int32_t visual[2];
    int32_t icon;
    uint32_t icon_file;
    int32_t active_icon;
    uint32_t active_icon_file;
    int32_t priority; /* of its visual, among the auras of a unit */
    int32_t stance_bar_order;
    int32_t modal_next_spell;
    int32_t description_variables; /* SpellDescriptionVariables, for a row of the client's own file; not read with a variables_text */

    const ext_spell_cost* costs; /* in the order they are looked at; null for the one above */
    uint32_t cost_count;         /* 0 to EXT_SPELL_COSTS_MOST */
    uint32_t reserved;           /* 0 */

    /*
     * The visuals it chooses from. `visual` is then what it has when none of them counts, and may be 0; it is looked up in SpellVisual.db2
     * alone as soon as one of the list is there. A player who wants less blood sees visual[1] when it is not 0, whatever the list says.
     */
    const ext_spell_visual* visuals; /* in any order; null: `visual` alone */
    uint32_t visual_count;           /* 0 to EXT_SPELL_VISUALS_MOST */
    uint32_t visuals_reserved;       /* 0 */

    /*
     * The text that defines the $<name> of its description and of the one of its aura, whole, as the column Variables of
     * SpellDescriptionVariables holds it: "$damage=${$m1*2}", one after another, each made of those before it. Copied. Null or
     * empty: the row description_variables names, when there is one. At most EXT_SPELL_VARIABLES_MOST bytes. A name that is not
     * defined stays in the text as it is written; one that is not defined yet is 0 for another that is made of it. A name has 29
     * bytes at most, a formula between its braces 255: a longer formula, or one with braces inside, defines nothing.
     */
    const char* variables_text;
} ext_spell;

typedef struct ext_rows_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * The table of a name, that of its file without folder and ending ("Spell"), in any case. Null when the client does
     * not hold it, or when the struct_size of `out` is smaller than this one. `out` may be null. It searches a list:
     * keep the table.
     */
    const void* (*find)(const char* name, ext_rows_table* out);

    /* The place of the row of a number, the last one when several have it; EXT_ROWS_NONE when there is none. */
    uint32_t (*place)(const void* table, int32_t id);

    /* The number of the row at a place. In a file without a column for it, it is the place. 1, or 0. */
    int (*id)(const void* table, uint32_t place, int32_t* out);

    /*
     * The 32 bits of a column, a whole number or a float; a column of one byte is widened without sign. 1, or 0, also for
     * a text.
     */
    int (*number)(const void* table, uint32_t place, uint32_t column, uint32_t* out);

    /* The text of a column, "" for an empty one; null for a column that is not a text. */
    const char* (*text)(const void* table, uint32_t place, uint32_t column);

    /*
     * Whether the client asks for the newer table of a name, as `find` names one: "CreatureDisplayInfo" for CreatureDisplayInfo.db2.
     * It does, of the extension that gives them ("tables"), unless `use` is 0: then it does not ask for it, and the 3.3.5 one alone
     * counts; a table without a 3.3.5 file has no rows. The newer tables that need it, and those that would be drawn wrong without
     * it, go with it, as when nobody gives it. The last call for a name counts. A DLL that is unloaded before the client reads its
     * tables takes its choices with it.
     *
     * From ext_host_start on, EXT_HOST_STAGE_ARCHIVES and EXT_HOST_STAGE_ENGINE included. 1; 0 for a name the client reads no
     * .db2 of, and once it has begun to read its tables. Main thread.
     */
    int (*use_newer)(const char* name, int use);

    /*
     * The function that gives the spells. The client calls it once, on the main thread, when it has read all its tables, the
     * 3.3.5 ones and the newer ones, and before anything asks for a spell. During the call `find` and the functions above
     * answer, and so does the table "files": `read` gives a file of the archives or of the storage by its path, and waits for
     * one that a server has still to send. There is no script context yet.
     *
     * From ext_host_start on, EXT_HOST_STAGE_ARCHIVES and EXT_HOST_STAGE_ENGINE included. One function; null to remove it. 1; 0
     * once the client has begun to read its tables. Main thread.
     */
    int (*set_giver)(void (*fn)(void));

    /*
     * Gives whole spells, from inside the function of set_giver only, in one call or in several. They are copied, texts and
     * effects too, and count once that function has returned: for its number a given spell stands in the place of the one of
     * Spell.dbc, and none of its columns is mixed with it. A number Spell.dbc does not have is a new spell.
     *
     * Answers how many were taken. One that is refused is left out whole, and Spell.dbc answers for its number when it has it. A
     * line in Logs\Extensions.log names each of the first 50 with the reason, and one more line counts the others, in every build
     * of the client:
     * - a struct_size that is not that of the first of the array; when that one is smaller than the first struct of this name, which
     *   ended with description_variables, none is taken, and one line says it;
     * - a number out of 1 to EXT_SPELL_ID_MOST, or already given;
     * - more effects, costs or visuals than the client takes, null `effects`, `costs` or `visuals` with a count, an `index` above 31
     *   or that is there twice;
     * - a float that is no number, or infinite; a power_cost_percent beyond 1000000, or below its opposite; a probability below 0;
     * - a variables_text longer than EXT_SPELL_VARIABLES_MOST;
     * - a power_type below 0 but for -2, or above 127;
     * - effect 0 teaches a language (39) or skins (95), with a misc_value the client has no language or no kind of skin for.
     * Nothing else is a reason to refuse. A kind of effect or of aura the client does not know is taken, and does nothing. So is any
     * other value it does not know, a kind of dispel, an aura state, a vision, a standing, a misc_value, a level past its tables:
     * nothing matches it, a condition that asks for it is not met, and a level past the last one of a table counts as the last.
     *
     * 0 at any other moment, for a null `spells`, and from another thread.
     */
    uint32_t (*give_spells)(const ext_spell* spells, uint32_t count);

    /*
     * The two functions that answer for the spells that are in no list: a number that Spell.dbc does not have and that give_spells did
     * not give. There may be hundreds of thousands of them, and each is made when the client first needs it.
     *
     *   exists   1 when there is a spell of this number, 0 when there is none. Cheap: it makes nothing. For lists and links.
     *   give     gives the spell of this number, with give_spell, before it returns, and answers 1; 0: there is no such spell.
     *
     * Either may answer EXT_SPELL_LATER while the DLL still reads its files. The client then goes on as without the spell and does not
     * remember it as a "no": it asks `give` again at the start of a later frame, once in a frame at most for one number, until the
     * answer is another one. When the spell is there at last, what was shown without it is made again: the auras of the units, the
     * spells of the player, the buttons and the tooltip, whose scripts get the events of a change. Nothing has to be asked for this.
     * When the answer is a "no" at last, or the DLL goes, the button of such a spell is empty. 16384 numbers may wait: the client
     * does not wait for one more, and asks again when it next needs it.
     *
     * The client asks `give` once for a number and remembers the answer, "no" too, until it closes or until set_spell_giver is
     * called again: then it forgets each "no". What give_spell took counts, whatever `give` does next: the spell is there when
     * `give` answers 0 or EXT_SPELL_LATER, and when a script error leaves it, and the number is not asked for again. Without a
     * spell that was taken, an answer of 1 and a script error count as 0. A spell that was given stays as it is and where it is
     * until the client closes, also once the DLL is gone. A number out of 1 to EXT_SPELL_ID_MOST is not asked for.
     *
     * Both are called on the main thread only, at any time from the function of set_giver on, once that one has returned: from
     * inside a script, a packet or the drawing of a frame. They must not wait, nor run a script. `give` may ask `spell` and
     * `spell_exists` for other numbers; the number being given is "no such spell" until it is there. Another thread of the client
     * that meets an unknown number goes on without it, and the client asks at the start of the next frame.
     *
     * A walk over all the spells, as the search of a spell by its name, sees those of Spell.dbc, those of give_spells, and those given
     * here so far. None makes the others.
     *
     * From ext_host_start on. `exists` may be null: `give` alone then says it. A null `give` removes both. 1, or 0. Main thread.
     */
    int (*set_spell_giver)(int (*exists)(int32_t id), int (*give)(int32_t id));

    /*
     * Gives one spell, copied as by give_spells: from inside `give`, the spell it was asked for and no other; from inside the
     * function of set_giver, any. 1; 0 when it is refused, for the reasons of give_spells, and `reason` then holds the
     * same short text as the line in Logs\Extensions.log, zero-terminated and cut at `size` bytes. `reason` may be null.
     */
    int (*give_spell)(const ext_spell* spell, char* reason, uint32_t size);

    /*
     * A spell as the client uses it, whatever it came from: Spell.dbc, give_spells or `give`, which this asks when it has to. The
     * effects are in the order of their places, those that do nothing left out; the times, the range and the radii are by value, and
     * `costs` holds each cost, also of a spell with one alone. The six of the first cost are in the struct too. `visuals` is its
     * list, the highest priority first.
     *
     * It is made at the first question, and holds with all it points to until the client closes. Null while `give` answers
     * EXT_SPELL_LATER too: spell_exists tells the two apart. `struct_size` of the spell, of its effects, of its costs and of its
     * visuals are those of the client: go from one to the next by them, and read no further. Null: no such spell, or the function
     * of set_giver has not returned yet. Main thread.
     */
    const ext_spell* (*spell)(int32_t id);

    /*
     * Whether there is a spell of this number, given or not: nothing is made when `exists` was set. 1, 0, or EXT_SPELL_LATER. 0 for
     * each until the function of set_giver has returned. Main thread.
     */
    int (*spell_exists)(int32_t id);
} ext_rows_api;

/* ---- "drawing", version 1: how frames, textures and texts are drawn, beyond what the 3.3.5 interface can ask for. */

/*
 * Each function names a widget by its number of the table "widgets", and changes how it is drawn from the next frame on. A
 * widget nobody asks anything for is drawn as before. All of it goes with the widget, and is put back when the DLL goes;
 * the levels, and the alphas that groups kept, stay as they are then.
 *
 * Each function that sets answers 1 when it is done, 0 when it is refused, with nothing changed: a dead number, a widget of
 * another kind, a value out of range, a flag this version does not know, the client that closes, another thread. set_clip,
 * set_level, set_scale and EXT_LOOK_FLAT of set_look answer EXT_DRAWING_BLOCKED as well: the frame, or that of the texture or
 * text, is protected, in combat, and the code that runs is tainted.
 * The interface is told of it as when a method of a script is refused; the request has to wait for the end of the combat.
 * The stock state may be asked for at any time, whatever was set before, but it is a change like any other: these four answer
 * EXT_DRAWING_BLOCKED for it too on such a frame.
 *
 * Nothing here raises a script error or touches the stack of a script.
 */
#define EXT_DRAWING_BLOCKED (-1)

/* What `can` answers. */
#define EXT_DRAWING_CAN_PROGRAM 1u /* the newer program of the interface, from the files of the player, is there and ready */
#define EXT_DRAWING_HELD 2u        /* protected frames are held now, in combat: what InCombatLockdown tells a script */

/* What the rectangle of a frame cuts, for set_clip. */
#define EXT_CLIP_CHILDREN 1u /* the frames below it, at any depth, with all they hold */
#define EXT_CLIP_OWN 2u      /* its own textures and texts */
#define EXT_CLIP_MOUSE 4u    /* what is cut away takes no mouse either: buttons, wheel, drag, OnEnter and OnLeave */

/* What a frame no longer follows, for set_level. */
#define EXT_LEVEL_FIXED 1u  /* the level of its parent */
#define EXT_STRATA_FIXED 2u /* the strata of its parent */
#define EXT_LEVEL_KEEP 4u   /* not a tie: the frame stays at the level it has, and `level` has to be 0 */

/* What is repeated instead of stretched, for ext_drawing_picture. */
#define EXT_PICTURE_REPEAT_X 1u
#define EXT_PICTURE_REPEAT_Y 2u

/* A part of a file, with borders that do not stretch, for set_picture. */
typedef struct ext_drawing_picture {
    uint32_t struct_size;
    uint32_t flags; /* EXT_PICTURE_ */
    /* The part, 0 to 1. A left above the right mirrors it, and so does a top above the bottom. */
    float left, top, right, bottom;
    /*
     * The borders, in pixels of the file, by the side of the texture they are drawn on: margin_left starts at `left` in a
     * mirrored part too. All four 0: no borders, the whole part is the middle.
     */
    float margin_left, margin_top, margin_right, margin_bottom;
    float scale;   /* units of the interface for one pixel of the file, for the borders and for what is repeated */
    uint32_t zero; /* has to be 0 */
} ext_drawing_picture;

/* The most masks a texture can have. */
#define EXT_MASKS_MOST 3u

/* What holds beside the rectangle of a mask, for ext_drawing_mask. */
#define EXT_MASK_LAST_PIXEL 0u    /* its last pixel goes on */
#define EXT_MASK_REPEATS 1u       /* the mask comes again */
#define EXT_MASK_ALL_SHOWS 2u     /* it hides nothing there */
#define EXT_MASK_NOTHING_SHOWS 3u /* it hides all there */

/*
 * A mask of a texture, for set_masks. At the corners outside_x wins when it is one of the last two EXT_MASK_, but outside_y
 * does on a mask whose coordinates a script has turned by a quarter.
 */
typedef struct ext_drawing_mask {
    uint64_t texture;   /* the number of another texture */
    uint32_t outside_x; /* EXT_MASK_, to the left and right of it */
    uint32_t outside_y; /* EXT_MASK_, above and below it */
} ext_drawing_mask;

/* What the newer program does to a texture, for set_effect. All 0 but angle_to, which is 1: nothing. */
typedef struct ext_drawing_effect {
    uint32_t struct_size;
    uint32_t flags; /* has to be 0 */
    float grey;     /* 0 its colours to 1 all grey, before the vertex colour. The grey of SetDesaturated goes over it */
    float sharp;    /* 0 smooth to 1 each pixel of the file a clean square; only seen on a texture larger than its file */
    /*
     * The part drawn, in turns: 0 is the top, 0.25 the right, 0.125 the corner between them whatever the shape. From the first
     * to the second, clockwise; a second one under the first goes across the top. 0 and 1: all. Twice the same: nothing.
     */
    float angle_from, angle_to;
    float angle_soft; /* the width of the fade at both ends, in turns, half of it on each side of the angle */
    uint32_t zero;    /* has to be 0 */
    /* From nothing at each side to all of it this far inside, in units of the interface. */
    float soft_left, soft_top, soft_right, soft_bottom;
} ext_drawing_effect;

/* What an animation changes on its target, and the numbers of `from` and `to` it goes through, for ext_drawing_animation. */
#define EXT_ANIMATE_ALPHA 1u       /* a texture, a text, a frame with all below it: the alpha, 0 to 1 */
#define EXT_ANIMATE_SCALE 2u       /* a texture, a frame with all below it: how many times as wide, how many times as high */
#define EXT_ANIMATE_MOVE 3u        /* a texture, a text, a frame with all below it: to the right, up, in units of the interface */
#define EXT_ANIMATE_TURN 4u        /* a texture, a frame with all below it: turns, clockwise */
#define EXT_ANIMATE_COORDINATES 5u /* a texture: how far the coordinates go to the right in the file, and down */
#define EXT_ANIMATE_FRAMES 6u      /* a texture: the cells of a sheet, one after the other; no numbers */
#define EXT_ANIMATE_ANGLES 7u      /* a texture: angle_from and angle_to of set_effect */
#define EXT_ANIMATE_COLOUR 8u      /* a texture, a text: the vertex colour, red, green, blue, alpha, 0 to 1 */

/* Adds to the state of the target; without it the state is replaced. */
#define EXT_ANIMATION_ADD 1u
/* EXT_ANIMATE_ALPHA only: while it waits for its start it holds its first alpha, as all others do without a flag. A client without it answers 0. */
#define EXT_ANIMATION_HOLD_START 2u

/* What an animation does in place of what its class does, for set_animation. */
typedef struct ext_drawing_animation {
    uint32_t struct_size;
    uint32_t property; /* EXT_ANIMATE_ */
    uint64_t target;   /* the number of a frame, a texture or a text, of any parent; 0: what the group is on */
    float from[4];     /* at the start; what the property does not use is not read */
    float to[4];       /* at the end */
    /* The point that stays in place in a scale or a turn, in the rectangle of the target: 0, 0 is its upper left, 1, 1 its lower right. */
    float origin_x, origin_y;
    uint32_t flags; /* EXT_ANIMATION_ */
    /*
     * For EXT_ANIMATE_FRAMES: the sheet has columns by rows equal cells, read by rows from the top, each from left to right.
     * `frames` is how many of them are used, 1 to all. Each has the same time, and the last one holds at the end.
     */
    uint32_t columns, rows, frames;
} ext_drawing_animation;

/* What a group does when it ends, for set_group_end. */
#define EXT_GROUP_KEEP_ALPHA 1u /* what its alpha animations change keeps the last alpha */
#define EXT_GROUP_KEEP_FRAMES 2u /* the targets of its EXT_ANIMATE_FRAMES still show the last cell */

/* How a text is laid out, for set_text. */
typedef struct ext_drawing_text {
    uint32_t struct_size;
    uint32_t max_lines;  /* 0: no limit, also when the XML has a maxLines */
    float scale;         /* times the height of the font, 0.01 to 100; 1 is the stock size */
    int32_t fade_start;  /* the first letter that fades, from 0; -1: no fade */
    int32_t fade_length; /* from it to nothing, in letters, 1 or more; 0 is right only without a fade */
    uint32_t flags;      /* has to be 0 */
} ext_drawing_text;

/* How a widget is drawn, for set_look. */
#define EXT_LOOK_OWN_ALPHA 1u    /* a frame, a texture, a text: the alpha of what it is in does not fade it */
#define EXT_LOOK_FLAT 2u         /* a frame: it is drawn as one piece with the frames below it */
#define EXT_LOOK_WHOLE_PIXELS 4u /* a texture, a text: its edges are drawn on whole pixels */

typedef struct ext_drawing_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * The bits EXT_DRAWING_CAN_PROGRAM and EXT_DRAWING_HELD that hold at the call. The first comes shortly after the start,
     * once the program is read and ready, and stays: ask when a window is made, not once when the DLL starts. The second
     * comes and goes with each combat. It reads no file and may be called often.
     */
    uint32_t (*can)(void);

    /*
     * The rectangle of the frame cuts what the flags EXT_CLIP_ say; 0 cuts nothing, and so does EXT_CLIP_MOUSE alone. The
     * rectangle is the one of the moment: it follows the frame. Of a clipping frame in another, what both show is left. A
     * frame without a size or a place hides all it cuts. Models, and what a ScrollFrame holds, are cut to whole pixels.
     */
    int (*set_clip)(uint64_t frame, uint32_t flags);

    /*
     * The level of the frame, 0 to 10000, in one step; the frames below it move by the same step, as with SetFrameLevel,
     * but for those with EXT_LEVEL_FIXED. The flags hold until the next call. A frame with EXT_LEVEL_FIXED keeps its
     * number when its parent moves, is changed or is raised, and when the client closes the gaps between the levels in
     * use, which it does each time a window is raised; without the flag the number can change then, the order does not.
     * When that frame is itself raised, by a script or by a click on a toplevel one, its number does change.
     *
     * A frame in the strata WORLD, the one the world itself is drawn in, wants level 1 or more: at level 0 what it has in
     * the draw layer BACKGROUND is drawn under the world.
     *
     * With EXT_LEVEL_KEEP no level moves: only the two flags above are set, or given back when they are left out.
     */
    int (*set_level)(uint64_t frame, int32_t level, uint32_t flags);

    /*
     * The order of a texture or a text within its draw layer, -128 to 127, 0 by default. A higher one is drawn above. With the
     * same number a text is above a texture, and two textures have no order. What draws itself, a model or a ScrollFrame, is
     * above them all. SetDrawLayer of a script puts it back to 0.
     */
    int (*set_sub_level)(uint64_t region, int32_t sub_level);

    /*
     * What a texture shows of its file, in place of the coordinates of the scripts: those are kept, GetTexCoord still reads
     * them, and they are back with null. The struct is copied. The picture stays with another file and is fitted again to
     * each new size of the texture.
     *
     * The corners have the size of their borders. The edges and the middle are stretched, or repeated from the left and from
     * the top; the last piece is cut. A texture smaller than its borders shrinks all four, and what is repeated, by the
     * same scale. No piece shows a pixel of the file beside its own. A texture that would need more than 1024 pieces is
     * repeated by the newer program; without it, it is stretched instead, with a line in the log.
     *
     * Refused: a part outside 0 to 1 or without a size, a negative border, borders wider than the part, a scale of 0 or
     * less, and borders or repeats on a texture that has a sweep. The borders are compared with the part only when the file
     * is read already; else they are made to fit later.
     */
    int (*set_picture)(uint64_t texture, const ext_drawing_picture* picture);

    /*
     * Turns the shape of a texture, clockwise, in turns: 0.25 is a quarter. The origin is a point of its own rectangle: 0, 0
     * is the upper left, 1, 1 the lower right, and it may lie outside. 0 or a whole turn is the stock shape. It holds for
     * each new size and place, also of a sliced or cut texture. Animations of the scripts move the turned shape around the
     * points of the rectangle that is not turned, and SetRotation of a script still turns the coordinates in it. An origin
     * further than 10000 either way is refused.
     *
     * The rectangle others are anchored to does not turn.
     */
    int (*set_turn)(uint64_t texture, float turns, float origin_x, float origin_y);

    /*
     * Up to EXT_MASKS_MOST masks, in place of those the texture had; the array is copied. A count of 0 takes them away. The
     * alpha of each mask multiplies that of the texture, where the two lie on the screen; the colours and the alpha the mask
     * is given do not count. The order is free, and one texture can be the mask of many.
     *
     * A mask is a texture of any frame, with its file, place, size, turn, picture and animations, read at each draw. While it
     * is in a list it is not drawn itself; out of all of them it is drawn again. Hidden, by itself or with its frame, without
     * a file or while its file is read, it hides nothing. When it dies it leaves the lists. With coordinates a script has
     * turned by another angle than a quarter, "beside it" is beside its whole file.
     *
     * Without EXT_DRAWING_CAN_PROGRAM, and with a blend mode other than BLEND and ADD, the texture is drawn as if it had no
     * masks, and these stay hidden. DISABLE and ALPHAKEY count as BLEND once a colour or an alpha below 1 is set.
     *
     * Refused: more than EXT_MASKS_MOST, the texture itself, anything that is not a texture, an unknown EXT_MASK_.
     */
    int (*set_masks)(uint64_t texture, const ext_drawing_mask* masks, uint32_t count);

    /*
     * Grey, sharp pixels, a sweep and soft edges; null takes them away. The struct is copied. It goes with masks, set_turn and
     * clipping. The sweep turns around the middle of the whole texture, also of a cut one, and turns with set_turn. Soft edges
     * are for upright textures: on a turned one they are not drawn. Sharp pixels do nothing on a texture with sliced masks.
     *
     * Without EXT_DRAWING_CAN_PROGRAM, and with the blend modes set_masks names, a grey of 0.5 or more is that of
     * SetDesaturated and the rest is not drawn: a sweep shows the whole texture.
     *
     * Refused: grey, sharp or an angle outside 0 to 1, a width under 0 or over 10000, and a sweep on a texture whose picture
     * has borders or repeats. A picture that is only a part of a file goes with a sweep.
     */
    int (*set_effect)(uint64_t texture, const ext_drawing_effect* effect);

    /*
     * With 0, a Cooldown or a StatusBar no longer draws what its class draws: the shade, the edge and the flash at the end of
     * the first, the bar of the second. Its textures, texts and child frames stay. 1 gives it back. Any other frame: 0.
     *
     * Nothing else changes: values, scripts and the place of the bar go on. A Cooldown keeps its time, stays shown for the
     * second its flash takes, then hides with all it holds.
     */
    int (*set_own_drawing)(uint64_t frame, int on);

    /*
     * What an animation does, whatever its class, in place of what the class does; null gives that back. The struct is
     * copied. Its time, delays, order, smoothing, loops and scripts stay those of the animation. It may be asked for while the
     * group plays. A protected frame may be the target, in combat too.
     *
     * Only the drawing changes. What a script reads of the target, its alpha, size or coordinates, is what it would be without
     * the animation, the mouse finds the target where it was, and what is anchored to it stays.
     *
     * When: with the group, as the animations of the client. In its start delay an animation holds `from`, a sheet its first cell,
     * as said below; an alpha changes nothing then, unless it has EXT_ANIMATION_HOLD_START. Once it is through it holds its last
     * numbers until the group ends, loops or is stopped. Then the target is as before, at once, in the delay as well. Paused, or
     * while the frame of the group is hidden, it holds what it had. A target that is hidden is changed as well.
     * A group whose animations take no time at all changes nothing, and as in the stock client it never ends.
     *
     * Several on one target: they work together, also those of several groups. Of those that replace one property the one
     * that began last holds; what the others add goes on top, and a scale multiplies. A replaced turn stands in place of that
     * of set_turn. Animations of the client on the same target go on below: a move adds up, a replaced alpha hides theirs.
     *
     * The hold: from the start of the group to its own, and once it is back there in a loop that bounces, the animation holds
     * `from`: what grows from a half after two seconds is a half until then, what fades in is not seen. It does not hold while
     * another changed animation of the same property of the same target has begun, in the same order or in another group,
     * whichever of them adds: of one that grows at 0 seconds and one that shrinks back at 3 the second changes nothing before, and
     * a group that begins last hides nothing of one that plays until its own delay is over. Of several that wait in one order the
     * first to start holds; of several groups that wait it is as said above for several on one target. In a later order it holds
     * from the moment the order comes, not before: until then the target is as it was, or as the orders before left it. One that
     * a script stops by itself holds nothing. A change given in the delay holds at the next picture.
     * A group that ends on its way back with EXT_GROUP_KEEP_ALPHA keeps the first alpha.
     *
     * A target is changed after the update of all frames, whichever of them comes first. When it dies, the animation goes on
     * in time and changes nothing.
     *
     * A frame that is scaled, moved or turned is one piece: its textures, texts and child frames go around the one origin with it,
     * and what set_clip cuts is cut where it is drawn. Models, films, the minimap, the areas of quests and what a ScrollFrame shows
     * follow in place and size but do not turn. The letters are stretched, not made anew: a text is a little rough meanwhile. Mouse
     * hits stay in the rectangles at rest.
     *
     * EXT_ANIMATE_COORDINATES and EXT_ANIMATE_FRAMES stay inside the part of the file in use: that of set_picture, else the
     * coordinates of the scripts. For the first 1 is the whole width or height of the part, without its borders; the picture
     * goes to the left and up when the numbers grow. What repeats, by set_picture or as a tiled file, comes in again on the
     * other side; else the last pixel goes on. A mask does what set_masks says beside it. The coordinates of a texture with a
     * sweep do not move, nor those of a mask with borders or repeats, nor of a texture of more than 1024 pieces, or of more than
     * 500 when it has masks or an effect. On coordinates a script has turned by another angle than a quarter both do nothing.
     * EXT_ANIMATION_ADD says nothing for a sheet.
     *
     * EXT_ANIMATE_ANGLES needs what a sweep needs, and does nothing while the picture has borders or repeats.
     *
     * Refused: what is not an animation, an unknown property, one the target does not have, an unknown flag,
     * EXT_ANIMATION_HOLD_START with another property than the alpha, a colour or an alpha outside 0 to 1, or -1 to 1 with
     * EXT_ANIMATION_ADD, any other number over 10000 either way, a sheet without cells or with more frames than cells, and
     * EXT_ANIMATE_ANGLES on a picture with borders or repeats.
     */
    int (*set_animation)(uint64_t animation, const ext_drawing_animation* change);

    /*
     * What a group does each time it ends by itself or by Finish; 0 gives the stock end back. With EXT_GROUP_KEEP_ALPHA what
     * its alpha animations changed keeps the last alpha, those of the client included, just as if a script had called SetAlpha
     * with it before OnFinished: GetAlpha reads it, the next SetAlpha changes it, and the group starts from it when it plays
     * again. A gradient stays one, and there GetAlpha still reads 1. Stop keeps nothing. The alpha of EXT_ANIMATE_COLOUR is
     * not kept. What another group of the client adds to the same alpha at that moment is kept with it. What is kept already
     * stays when the flag, or the DLL, goes.
     *
     * With EXT_GROUP_KEEP_FRAMES the target of an EXT_ANIMATE_FRAMES still shows the cell it had at the end, in place of the
     * whole sheet. It is of the drawing only: GetTexCoord reads what a script gave. The whole sheet is back when the group
     * plays again or is asked to stop, after its end too; when the texture gets other coordinates, another file or another
     * part by set_picture, by a script or by an extension, the same ones again change nothing; and when the animation, the flag
     * or the DLL goes. A sheet of another group shows its own cells over it while it plays. A client that does not know the flag
     * answers 0 and leaves the group as it was.
     */
    int (*set_group_end)(uint64_t group, uint32_t flags);

    /*
     * The lines, the size and the fade of a text; null takes them away. The struct is copied and stays with another text, font
     * or width. What a script reads as width and height is that of the lines shown, at their size; GetStringWidth is, as it
     * was, that of the shown text on one line. GetFont, GetText and SetAlphaGradient read and write what they did.
     *
     * A text with more lines ends with "..." in the last one. No code is cut in two: an icon is there or not, a colour holds
     * for the points, and a link that is cut can still be clicked. A text with a height shows no more than fits in it. One
     * without a width has the lines its text was given.
     *
     * The letters are made anew for the size. Above 32 pixels they are stretched, as those of the client are. The icons grow
     * with them; the shadow and the spacing between two lines stay as they were.
     *
     * The fade counts what is drawn: letters and spaces, no codes. It takes the place of the gradient of the scripts, and may be
     * changed at each frame. It ends near fade_length. Above about 20 letters the length is coarse: 21, 26, 32, 43, 64 and 128
     * are all there are, half of that on a text of half the alpha. Icons fade with the letters beside them. A text that fades is
     * drawn without its shadow.
     *
     * Refused: what is not a text, a scale outside its range, a fade_start under -1 or over 100000, a fade_length under 0, or of
     * 0 with a fade; for the text an EditBox writes in, any scale but 1. Its cursor does not know of lines that are cut.
     */
    int (*set_text)(uint64_t string, const ext_drawing_text* text);

    /*
     * The flags EXT_LOOK_ of a widget; 0 is the stock look.
     *
     * EXT_LOOK_OWN_ALPHA: neither the alphas of the frames above count, nor what animations make of them. On a frame all below it
     * starts from its alpha. Hidden with its parent it is hidden all the same. GetEffectiveAlpha still reads the stock number,
     * with the alphas above in it. An alpha animation of the client on such a frame starts from its own alpha. Set the flag while
     * none plays: at its end the frame goes back to the alpha it had by the flag of its start.
     *
     * EXT_LOOK_FLAT: the frame is drawn at its level with all the frames below it, whatever their levels: nothing of another
     * frame comes between them. In it they are ordered as before, by level and draw layer. The flat frames of a level are drawn
     * above its other frames, in the order they were shown. A flat frame in it is one piece at its own level there, and a frame
     * with EXT_LEVEL_FIXED is drawn in it too. A frame in another strata is not. In a ScrollFrame the flag changes nothing:
     * each frame is drawn that way there. Clips and sub-levels work as before. It costs draws: the flat frame shares none
     * with others. Any change in it, as a time that is written anew at each frame, builds all of it again, not one layer of a
     * level: keep what changes all the time out of large ones.
     * The mouse still goes by the levels: a button below a flat frame, with a higher level than the window drawn over it,
     * takes the click. Two windows that may overlap want levels further apart than their buttons go, and are raised as before.
     *
     * EXT_LOOK_WHOLE_PIXELS: only the drawing changes, at each draw, also while an animation or the frame moves it. Each edge
     * goes to the nearest pixel, so that two textures side by side still meet. A side of less than three pixels has the same
     * number of them everywhere, at least one; there it can leave a pixel free to the texture beside it, or cover one of it. A
     * texture turned by another angle than a quarter stays as it is, and so does the place of a mask on what it masks. The
     * letters of a text are on whole pixels already; with the flag they stay there while an animation moves their frame, but not
     * while it is scaled or turned.
     *
     * Refused: EXT_LOOK_FLAT on a texture or a text, EXT_LOOK_WHOLE_PIXELS on a frame, an unknown flag. EXT_DRAWING_BLOCKED only
     * when EXT_LOOK_FLAT would change; then nothing of the call is done.
     */
    int (*set_look)(uint64_t widget, uint32_t flags);

    /*
     * The scale of a texture or a text, 0.01 to 100, times that of its frame; 1 is the stock size. As SetScale of a frame does,
     * it works on the size and on the offsets of the anchors, and the units a script gives and reads on the region are its
     * own: GetWidth of a size that was set does not change. One that comes from two anchors is that of the rectangle, which does
     * not grow, divided by the scale. The letters of a text are made anew for the size. What is anchored to the region follows.
     *
     * Refused: what is no texture or text, a scale outside its range, and any but 1 for the text an EditBox writes in.
     */
    int (*set_scale)(uint64_t region, float scale);

    /*
     * Plays a group from the middle: Play, then the first update of the group counts `seconds` more, 0 to 86400. That is
     * what a slow frame does: the orders pass one after the other, and the scripts are told once of each end that was passed.
     *
     * Of a group that loops whole loops are left out first, there and back for one that bounces, so that OnLoop is told once at
     * most. Past the end of one that does not loop, the group ends at that update, with OnFinished. When the frame of the group
     * was updated before the call, one picture can show the start, as with Play. While that frame is hidden the seconds wait.
     *
     * Stop before that update forgets the seconds, in OnPlay too: the answer is 1 all the same. As Play of the scripts it may be
     * called in combat.
     *
     * 0: what is not a group, `seconds` outside its range or no number, a group without animations or without a length, and one
     * that plays or is paused, its OnFinished and OnStop included. Stop it first: that runs its scripts.
     */
    int (*play_from)(uint64_t group, float seconds);

    /*
     * Moves the corners of a texture from their places: eight numbers, x then y for the upper left, the lower left, the upper
     * right and the lower right corner. Units of the texture as SetWidth has them, x to the right, y up. They are copied, all
     * eight at each call; null, or eight zeros, is the stock shape. They hold for each new size and place.
     *
     * The corners move first, then the turn and the animations take the whole, around the point they had. The rectangle stays,
     * for GetRect and for what is anchored to it; a frame that clips cuts the shape as it is drawn.
     *
     * The shape is made of triangles: with uneven corners a picture bends along their sides. Flat colours, and a gradient along
     * a side that is not bent, look right.
     *
     * With borders or a repeated piece, a sweep or soft edges, and as the mask of another texture, the corners stay at rest;
     * the numbers are kept and hold again once the other thing is taken off. EXT_LOOK_WHOLE_PIXELS does nothing to a texture
     * whose corners are moved. An animated sweep shows the moved shape only in a picture where it is a whole circle: do not use
     * both. The sharpness of set_effect is that of the rectangle at rest. A texture without a width or a height stays without.
     *
     * Refused: what is not a texture, a number further than 10000 either way, or that is none.
     */
    int (*set_corners)(uint64_t texture, const float* offsets);
} ext_drawing_api;

/* ---- "characters", version 1: the list of characters of a realm, the answers of the server, a new character. */

/*
 * The states of the list, for set_list. "The list" is what GetNumCharacters and GetCharacterInfo of the scripts answer: inside
 * the function they answer what is said here.
 */
#define EXT_CHARACTERS_ASKED 1u   /* asked of the server, the waiting box just opened. The list in place, empty after GetCharacterListUpdate */
#define EXT_CHARACTERS_ARRIVED 2u /* the new list, in its order, before UPDATE_SELECTED_CHARACTER and CHARACTER_LIST_UPDATE. No character is selected yet: select none here */
#define EXT_CHARACTERS_FAILED 3u  /* the request ended and no list of it is shown: `code` says why. The list in place, as for 1 */
#define EXT_CHARACTERS_CHANGED 4u /* one character has another name, look, race or flag; the order is the same */
#define EXT_CHARACTERS_EMPTIED 5u /* no list: a login to a realm has ended, or the player cancelled. Told once until a list is asked for or arrives */
#define EXT_CHARACTERS_SHOWN 6u   /* after the events of an arrival, one character being selected */

/* The most characters of one list and of one order. */
#define EXT_CHARACTERS_MOST 255u

typedef struct ext_character {
    uint32_t struct_size;
    uint32_t map;
    uint64_t guid;
    const char* name;
    uint32_t zone;
    uint32_t guild;
    uint32_t flags;     /* of the server, with what a new name or its declined forms changed since */
    uint32_t customize; /* of the server: the changes of look, race and faction that wait; none once one is done */
    uint8_t race, class_id, sex, level;
    uint8_t first_login; /* 1: never entered the world */
    uint8_t look[5];     /* skin, face, hair style, hair colour, facial hair */
    uint8_t reserved[6]; /* zero */
} ext_character;

typedef struct ext_character_list {
    uint32_t struct_size;
    uint32_t state;                  /* EXT_CHARACTERS_ */
    const ext_character* characters; /* with ARRIVED, CHANGED and SHOWN: entry i is GetCharacterInfo(i + 1); null when there is none */
    uint32_t count;
    uint32_t character_size;             /* from one character to the next: use it, not sizeof */
    int32_t code;                        /* with FAILED a code of the client: 2 cancelled, 3 disconnected, 4 not connected, 45 a damaged or too long list, or another; else 0 */
    uint32_t region, battlegroup, realm; /* the numbers of the realm, 0 when the login server gave none */
    const char* account;                 /* the account in upper case, as its folder in WTF\Account; "" before a login */
} ext_character_list;

/* What a request of the character screens asked, and how it ended, for set_answer. */
#define EXT_ANSWER_CREATION 1u
#define EXT_ANSWER_DELETION 2u
#define EXT_ANSWER_CUSTOMIZATION 3u
#define EXT_ANSWER_RACE 4u
#define EXT_ANSWER_FACTION 5u

#define EXT_ANSWER_REFUSED 0u /* by the server */
#define EXT_ANSWER_DONE 1u    /* by the server; the client has done nothing of it yet */
#define EXT_ANSWER_ENDED 2u   /* cancelled, disconnected, never sent, or another request took its place */

typedef struct ext_character_answer {
    uint32_t struct_size;
    uint32_t what;     /* EXT_ANSWER_CREATION to EXT_ANSWER_FACTION */
    uint64_t guid;     /* 0 for a creation: the server gives none */
    const char* token; /* with REFUSED, the name of the text of the stock box, a global of the scripts, or null when that text has no name; null with the others */
    int32_t code;      /* of the server; -1 when it gave none */
    uint32_t result;   /* EXT_ANSWER_REFUSED, DONE or ENDED */
} ext_character_answer;

typedef struct ext_characters_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * `fn` is called at each state above. ARRIVED, CHANGED and EMPTIED come before UPDATE_SELECTED_CHARACTER and
     * CHARACTER_LIST_UPDATE of that change, SHOWN after them. CLOSE_STATUS_DIALOG comes before ARRIVED, before CHANGED for a
     * new name or declined names, and after CHANGED for another look, race or faction. The
     * numbers of the realm and the account are there in every state. All it is given is valid during the call only.
     *
     * One request gives ASKED, then ARRIVED and SHOWN, or FAILED: also when the player cancels or the connection is lost after
     * the server has answered and before the list is shown. A cancel gives FAILED, then EMPTIED, even when EMPTIED was the
     * last state before ASKED. When a script asks again from an event of an arrival, ASKED comes before SHOWN, and SHOWN then
     * has no character. A request whose place another request of the login screens took is not told further. Entering the
     * world and a reload of the login screens end the list, and a request that runs, without a call.
     *
     * It runs as the code of the client, as inside `as_own` of "lua", and must return: a script error that leaves it ends
     * there, with a line in the log. It may call every function of this table, itself removed or replaced included. A request
     * from inside it is told at once, inside the call that runs. Do not ask again at ASKED, nor at FAILED, which comes
     * back at once while the client is not connected: do it from a later frame. More than eight calls inside one another are
     * not made, with a line in the log.
     *
     * While a function is set the event CHARACTER_LIST_UPDATE has one argument, the number of characters.
     *
     * 1; 0 from another thread.
     */
    int (*set_list)(void (*fn)(const ext_character_list* list));

    /*
     * These characters first, in this order; the others after them, in the order of the server, so that a new one comes last.
     * A `count` of 0 gives the order of the server back. The array is copied. A GUID given twice counts at its first place;
     * one the list does not hold does nothing.
     *
     * It holds from the next answer of the server, that of a request that runs included while it has not come: set it at ASKED
     * at the latest. The list in place does not move. Ask for the list to see it at once (GetCharacterListUpdate), but not
     * while a dialog of the scripts is open for a deletion or a new name: it holds a place, not a GUID, which would then be
     * that of another character. The character last played stays the one selected when a list arrives, or without it the one
     * that took its place; the one on the customization screen stays the same.
     *
     * The client keeps that character as a position in this order (lastCharacterIndex), on disk too, but not the order itself:
     * set the same one at each start, and do not take it back when you stop. From this call to the next list shown, that
     * number is a position in the new order while the list in place has the old one: do not select by it meanwhile.
     *
     * 1, or 0 with nothing changed: a null array with a count, or more than EXT_CHARACTERS_MOST.
     */
    int (*set_order)(const uint64_t* guids, uint32_t count);

    /*
     * The most characters a list may hold, 10 to EXT_CHARACTERS_MOST; 10 is the stock limit. A longer list is refused whole:
     * FAILED. It counts from the next list that arrives. 1, or 0 with nothing changed for another number.
     */
    int (*set_limit)(uint32_t most);

    /*
     * `fn` is told the end of each creation, deletion, customization and change of race or faction, asked while it is set.
     * All it is given is valid during the call only.
     *
     * REFUSED: the waiting box has just closed (CLOSE_STATUS_DIALOG). Answer 1 when you show the refusal, and the stock box
     * stays closed; 0 opens it. What `fn` answers counts here only.
     * DONE: before all the client does of it: closing the box, the selection, the next screen, the new request of the list
     * (EXT_CHARACTERS_ASKED) after a deletion, the changed entry (EXT_CHARACTERS_CHANGED) after a customization. The list that
     * comes back from the server is what is true.
     * ENDED: the client shows what it always shows. `code` is not -1 when the answer had come and was not shown yet: a
     * character may have been created or deleted all the same.
     *
     * Each request is told once, but for one case: the client applies the answer of a customization or of a change of race or
     * faction that the player cancelled or left, so that REFUSED or DONE may come after its ENDED, until the player enters the
     * world. The server gives no name to its answers: that of a cancelled creation which comes while another one waits is taken
     * for the answer of that one, by the client too.
     *
     * It runs as the code of the client and must return, as that of set_list; a script error that leaves it counts as 0. It
     * may take itself away. Start nothing from it, do it from a later frame: a creation, a deletion, a new name, a
     * customization, a change of race or faction and entering the world are not made inside it, with a line in the log. It may
     * ask for the list. When entering the world or declined names take the place of a request, and it asks at that ENDED, the
     * list comes first and they are not made.
     *
     * A new name, the list, the login and the realms are not told here and keep their stock boxes.
     *
     * 1; 0 from another thread.
     */
    int (*set_answer)(int (*fn)(const ext_character_answer* answer));

    /*
     * Replaces bytes of the look in every creation from now on. `look`: five bytes in the order of ext_character, skin, face,
     * hair style, hair colour and facial hair; bit i of `mask` replaces byte i, the others stay those of the stock creation.
     * The message to the server keeps its form and its size. set_character_create of "net" is called first and may call this.
     *
     * It stays after a creation, refused or not, so that the player can try another name: a `mask` of 0 stops it, do it when
     * the creation screen closes. A customization is not changed.
     *
     * The client does not check these bytes, and the server decides what it takes; a server that does not check either saves
     * them, and shows them to every player. So send only values that the 3.3.5 tables of the client have for that race and
     * sex: the client of another player may know no others.
     *
     * 1, or 0 with nothing changed: a null `look` with a mask, or a bit above the fifth.
     */
    int (*set_creation_look)(const uint8_t* look, uint32_t mask);

    /*
     * What the client says of a name for a character, by the check it makes before a creation. `code`: 87 for a good name, else
     * the code of what is wrong; `token`: the name of its text, a global of the scripts, which stays valid. Either may be null.
     * A name that ends inside a letter of several bytes gives CHAR_NAME_INVALID_CHARACTER. Nothing is sent: whether the name is
     * taken only a creation says.
     *
     * 1 when the check was made. 0, with nothing written, for a null name and before the first login to a realm, which loads
     * the rules; they stay those of the last realm joined.
     */
    int (*check_name)(const char* name, uint32_t* code, const char** token);

    /* ---- From here on: struct_size of 64 and more. */

    /*
     * Ends the login and all that came of it, and shows the login screen: the connection to the login server, being made or
     * made; that to the realm, being joined, in its queue or joined; what was asked of either. For a player who wants another
     * account or another server. A cancel in the waiting box of a realm goes to the list of realms, this does not.
     *
     * 1: it is done when the call returns, and a login may begin in the next line. The waiting box is closed
     * (CLOSE_STATUS_DIALOG), the screen is set (SET_GLUE_SCREEN, unless it is the login screen already), and the end is told
     * nowhere else: no DISCONNECTED_FROM_SERVER, no box. What the scripts opened themselves, as the list of realms, is theirs
     * to hide. A request of the list gives EXT_CHARACTERS_FAILED with the code 2, a list EXT_CHARACTERS_EMPTIED, a request of
     * set_answer EXT_ANSWER_ENDED. What those functions ask for or begin while they are told is ended too. The next login goes
     * to the realm chosen last by its name, looked up again in the list of the server it goes to.
     *
     * Asked while the client is in the middle of that work, it answers 1 as well and is done at the start of the next frame:
     * from the handler of an event of the scripts, from a function of this table, from a handler of a message of the server,
     * while the login interface is loaded again. A login begun before that frame is then ended too: begin it later. When the way
     * into the world or the download of a patch begins before that frame, the end is dropped. OnClick and OnUpdate are no such
     * place.
     *
     * A login of Battle.net is asked to end, and may still tell that it did a little later: do not begin the next one in the same
     * line there.
     *
     * 0 with nothing changed: no login begun, in the world or on the way into it, while the client downloads a patch, or from
     * another thread.
     */
    int (*end_connection)(void);
} ext_characters_api;

/* ---- "variables", version 1: settings of the extension, saved by the client with its own. */

/*
 * A declared setting is one of the client: GetCVar, SetCVar and GetCVarDefault find it, on the login screens too, and it is
 * saved while it differs from its default, without regard to case; one of the machine also at its default, once a file or a set
 * gave it a value. Names are the same in any case. RegisterCVar of a script on a declared name does nothing.
 *
 * Where it is saved, and when its value counts:
 *   EXT_VARIABLE_MACHINE    in Config.wtf. From the start: the file is read before EXT_HOST_STAGE_ARCHIVES.
 *   EXT_VARIABLE_ACCOUNT    in the file of the account. In the game from VARIABLES_LOADED on; after a logout it keeps the last
 *                           value until the next login; before, it is the default.
 *   EXT_VARIABLE_CHARACTER  in the file of the character. In the game from VARIABLES_LOADED on; elsewhere it is the default.
 * The last two are saved when the player leaves the game or reloads the interface, and go to the server with the settings of
 * the client when these do. Their file is read for each character that enters the game, and after a reload: a value set before
 * that moment is lost. A login screen that needs a value wants EXT_VARIABLE_MACHINE.
 *
 * Declare in ext_host_start. What a file holds under a name nobody has declared becomes a variable of the machine, so after one
 * session in the game without the declaration the values of the account and of the character are gone from their files.
 *
 * Any addon can change such a setting with SetCVar, in combat too. Let none decide something the client refuses to scripts,
 * and call nothing protected from the function of set_changed.
 */
#define EXT_VARIABLE_MACHINE 1u
#define EXT_VARIABLE_ACCOUNT 2u
#define EXT_VARIABLE_CHARACTER 3u

/* Why a value changed. */
#define EXT_VARIABLE_SET 1u   /* set by this table, a script or the console */
#define EXT_VARIABLE_READ 2u  /* a file was read, or its setting is not in the file */
#define EXT_VARIABLE_ENDED 3u /* back to the default: its account or its character has gone, a reload of the interface included */

#define EXT_VARIABLES_MOST 512u               /* declared settings */
#define EXT_VARIABLE_NAME_MOST 63u            /* bytes of a name */
#define EXT_VARIABLE_NAME_AND_VALUE_MOST 251u /* bytes of a name and its value together, zeros not counted */
#define EXT_VARIABLES_SAVED_MOST 32768u       /* bytes of the lines saved for the account, and again for the character */

typedef struct ext_variables_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * Declares a setting with its default. 1, also for the same declaration again. A value the file of its scope already gave
     * is kept, and set_changed is not told of it. A declaration stays until the client ends, also when the DLL goes first: the
     * values are still saved.
     *
     * 0: a name that is not 1 to 63 letters, digits, '_' and '.'; a value with a quote or a line end; a name and a value over
     * EXT_VARIABLE_NAME_AND_VALUE_MOST together; another scope or default than the one declared; a name of the client's, setting
     * or console command; more than 512.
     *
     * The client registers some of its settings late. A name declared before that becomes the client's then, with a line in the
     * log: this table no longer sets it nor tells of it. It keeps the value Config.wtf has for it, the one set for
     * EXT_VARIABLE_MACHINE included; else it gets the client's default. Give your names a prefix.
     *
     * Why 251: the 32-bit client, which may share Config.wtf, writes a line into 260 bytes, and a longer one damages the next.
     *
     * A line in the file is the name, the value and 8 bytes. When those of the account, or of the character, are more than 32768
     * bytes together, those declared last are not saved, with a line in the log.
     */
    int (*declare)(const char* name, const char* value, uint32_t scope);

    /*
     * The value of any setting GetCVar finds. Answers its length and copies it with a zero at its end, cut to `size` bytes in
     * all; `out` may be null. 0 for an empty value and for an unknown name, `out` then empty. Before the file of the machine is
     * read a declared setting has its default.
     */
    uint32_t (*get)(const char* name, char* out, uint32_t size);

    /*
     * Sets a declared setting, as SetCVar does. 1, also when it has this value already. 0, and the old value stays: not declared,
     * a value `declare` refuses, a setting set_changed is telling of now, before the file of the machine is read. SetCVar with
     * such a value leaves the old one as well.
     */
    int (*set)(const char* name, const char* value);

    /*
     * One function told on the main thread of each change of a declared setting after the value is written, whoever made it, with
     * an EXT_VARIABLE_ reason; null takes it away. Another case of the same letters is no change. Of a file it is told once all
     * its lines are read, before VARIABLES_LOADED; of the end of an account at the next frame, when the value may already have
     * been read as the default. The two texts are good during the call.
     *
     * It must return. It may set and declare others, which are told inside the call, and take itself away. The taint is set
     * aside for it.
     */
    int (*set_changed)(void (*fn)(const char* name, const char* value, uint32_t why));

    /* ---- From here on: struct_size of 48 and more. */

    /*
     * One function told of every setting that GetCVar finds and that has another value than before, whoever gave it: a script,
     * the console, a key, the client itself, an extension; those of set_changed too. Null takes it away.
     *
     * It is told at the next frame, on the main thread and on the login screens too, whatever thread made the change. Each
     * setting comes once, in the order they first changed, with the value it has then: of three changes in one frame the last
     * is told, and one that is back at its value is not. Another case of the same letters is no change. The value is in place,
     * and what the client does with it is done; one the client only takes at the next start of its graphics is told then.
     *
     * Not told: the first value of a setting, and what a file gives, at the start as when an account or a character comes in or
     * leaves. Read what you follow with `get` at the start, and again at VARIABLES_LOADED. A setting that GetCVar does not
     * answer, as the name of the account, is never told, nor is what changed before the function was set.
     *
     * The name is as the setting was made, compare it without regard to case. The two texts are good during the call. It must
     * return, and may take itself away; the taint is set aside for it. It may set settings, the one it is told of included:
     * they are told at the frame after, so two that answer each other go on for ever, one step a frame.
     *
     * 1; 0 from another thread.
     */
    int (*set_any_changed)(void (*fn)(const char* name, const char* value));
} ext_variables_api;

/* ---- "spells", version 1: what the client knows of a spell, the tools the player holds, the spells that replace others, their
 * charges, the attack that goes on by itself. */

#define EXT_HELD_TOOLS_MOST 16u

#define EXT_ATTACK_KEEP_ASKED 1u   /* the fight stays with the shots or the blows the player asked for */
#define EXT_ATTACK_SHOOT_MOVING 2u /* the first shot does not wait for the player to stand still */
#define EXT_ATTACK_SHOTS_FIRST 4u  /* with KEEP_ASKED: an attack that does not say which kind goes to the shots, at contact too */

#define EXT_CHARGE_CATEGORIES_MOST 64u /* of one call */
#define EXT_CHARGE_SPELLS_MOST 1024u   /* of one call, those of all its categories together */

/* The charges some spells of the player share. */
typedef struct ext_spell_charges {
    uint32_t struct_size;   /* sizeof(ext_spell_charges), the same in all the elements of one array */
    uint32_t category;      /* not 0; the client only tells one from another by it, and looks for it in no table */
    uint32_t left;
    uint32_t most;          /* 1 or more */
    uint32_t start;         /* of the recovery under way, in milliseconds of the clock below. Not read when `length` is 0 */
    uint32_t length;        /* of that recovery, whole, in milliseconds, 0x7FFFFFFF at most; 0: none is under way. Not read when `left` is `most` */
    const uint32_t* spells; /* the numbers of the spells of this category, of Spell.dbc or given with "rows"; null when there is none */
    uint32_t spell_count;
} ext_spell_charges;

/* Whose condition is asked, for set_visual_condition, and of which kind: the four of ext_spell_visual. */
#define EXT_CONDITION_CASTER_PLAYER 1u /* what a player is and has. The caster may be no player */
#define EXT_CONDITION_CASTER_UNIT 2u   /* what any unit is and does */
#define EXT_CONDITION_VIEWER_PLAYER 3u
#define EXT_CONDITION_VIEWER_UNIT 4u

typedef struct ext_spells_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * The description of a spell, with its numbers worked out for the player as they are now, as the window of a trainer
     * shows it: ask again when the player changes. The client asks the server nothing for it, so that a recipe without a
     * description of its own, for which the trainer shows the one of the item made, has none here.
     *
     * Answers the bytes written to `out`, UTF-8, the ending zero not counted: at most `size` - 1, and never more than 1023.
     * A longer text is cut between two letters. 0 with nothing written: no such spell, no description, no player in the
     * world, no script context, a null `out`, or a `size` that has no room for the first letter.
     */
    uint32_t (*description)(uint32_t spell, char* out, uint32_t size);

    /*
     * From now on the player of this client holds these categories of tools, numbers of TotemCategory.dbc, as if an item of
     * each were in the bags: for a cast, the totem bar, the tooltips, the window of a craft and the scripts. As with an
     * item, a better tool stands for the lesser ones of its kind. The list is copied and takes the place of the one before;
     * a `count` of 0 clears it. It stays from one character and one load of the interface to the next, until the DLL goes.
     *
     * With a player in the world the action bars, when a button of theirs changes, and the window of the craft, when it is
     * open, are told at once: their scripts run inside this call. The totem bar is told in the next frame.
     * With a category of totems it may also fill its empty slots with the totems the player knows and send them to the
     * server, as when such an item arrives.
     *
     * It only takes away a refusal of the client. The server still decides, and refuses a cast that lacks its tool. The
     * items a spell names one by one are looked for as before.
     *
     * 1, or 0 with nothing changed: more than EXT_HELD_TOOLS_MOST categories, a null list with a `count`, or a number that
     * is no category, as all are until the client has read its tables ("rows" says when).
     */
    int (*set_held_tools)(const uint32_t* categories, uint32_t count);

    /*
     * 1: from now on an aura the server put on the player may put a spell in the place of another. 0, as at the start: the
     * client does nothing with such auras. It stays from one character to the next, until the DLL goes; ask once, at the start.
     *
     * The client reads the auras by itself, and nobody gives it a pair. They are the active effects of the kinds 332, then 333.
     * The new spell is the base points of the effect plus the sides of its die, 0 or 1, in the data of the aura. The replaced one
     * is its misc value; with 0, every spell of the family of the aura that the class mask of the effect names. The player must
     * know the replaced spell, not the new one. A passive spell neither replaces nor is replaced, and a new spell the data
     * does not have replaces nothing. The first effect that fits counts, then what replaces the new spell in turn, and never a
     * spell already passed.
     *
     * The buttons of the action bars, macros included, show the new spell, answer for it to the scripts and cast it: picture,
     * range, cooldown, cost, count, GetActionInfo, tooltip. A press in the book, a cast by name and the bar of the forms
     * cast it too. A slot still holds its own spell, which alone is saved, moved and sent for it. The picture a macro shows and
     * CastSpellByID stay as they are, and so do the spells of items and of the pet. The checks of a cast apply to the new spell.
     * GetActionInfo gives 0 as the place in the book of a new spell the player does not know: an addon should use the number
     * of the spell, its fourth answer.
     *
     * When the auras or the known spells change, the buttons concerned are told at once, and the choice of a target ends when
     * it was for a spell that is no longer the right one. The scripts of the buttons run inside this call too.
     *
     * 1, or 0 with nothing changed: another value than now while a fight holds the protected actions of the player.
     */
    int (*set_replacements)(int on);

    /*
     * The spell a press on `spell` casts now: another one, or `spell` itself, as for a number that is no spell. Ask with the
     * spell of the book or of the slot, never with the answer: two auras may swap two spells.
     */
    uint32_t (*replacement)(uint32_t spell);

    /*
     * The function the client calls when the spells that replace others may have changed, after the buttons were told. The
     * tables serve inside it. It is not called for a call of set_replacements. Null for none.
     */
    int (*set_replacements_changed)(void (*fn)(void));

    /*
     * What the client does by itself in the fight of a player who knows Auto Shot, while the setting autoRangedCombat is on:
     * the flags EXT_ATTACK_. 0, as at the start: at contact it goes to blows, beyond it goes back to the shots, and it starts
     * to shoot when the player faces the target and neither runs nor turns. Without that setting or that spell nothing
     * changes. It stays from one character to the next, until the DLL goes; ask once, at the start.
     *
     * EXT_ATTACK_KEEP_ASKED: the distance no longer changes the one for the other. What the player asked for last does:
     *   - Auto Shot, or a spell that uses the ranged slot once it is sent: the shots, at contact too, and the blows stop;
     *   - Attack, or a melee ability: the blows, from afar too;
     *   - a right click, AttackTarget, StartAttack, or an attack that goes on with another target: by the distance, once.
     * A press on the button of the other kind changes it where the client by itself would stop the fight. A press on the same
     * one stops the fight. A new target and the end of the fight forget what was asked. A shot that has a least range is tried
     * once under it, for its error, and goes when the target is far enough.
     *
     * EXT_ATTACK_SHOOT_MOVING: the client also asks for the first shot while the player runs, steps aside or turns, facing the
     * target. The server decides: one that lets nobody shoot on the move holds the shot until the player stops. It does nothing
     * for a mounted player, whom the shot takes off the mount: that one still has to stand still.
     *
     * EXT_ATTACK_SHOTS_FIRST, with EXT_ATTACK_KEEP_ASKED and nothing without it: what goes by the distance above asks for the shots at
     * any distance. Attack and a melee ability still ask for the blows. A client that does not know the flag refuses the whole call:
     * ask again without it.
     *
     * None starts a fight: that still takes a press, and an action a script may not do stays refused to it.
     *
     * 1, or 0 with nothing changed for an unknown flag.
     */
    int (*set_attack_policy)(uint32_t flags);

    /*
     * States the charges of the player's character, all categories at once: what is not in the list has none from here on, and a
     * `count` of 0 takes all back. All is copied. It holds over a change of map and a reload of the interface, and goes when the
     * character leaves the world for the character list, or with the DLL. What is stated at that list is for the next character.
     *
     * The clock is the one of the client in milliseconds, 32 bits that may wrap: GetTime of the scripts gives it in seconds,
     * `now_ms` of ext_api.h and `time` of set_receive of "net" are on it too. Turn the times of your server into it. A start a
     * little ahead of the clock does no harm: the scripts hear of a recovery that starts now and ends when yours does. One from
     * before the clock was at 0, as after a restart of the computer, starts with the clock for them.
     *
     * The spells are those of the list and no other: no column of a table says it for the client, so that a spell of Spell.dbc and
     * a given one work alike. A number that is no spell yet is taken, and no spell is asked for because of it. For a spell that
     * auras put in the place of another (set_replacements), list the new one: its charges count, not those of the one replaced.
     *
     * While a charge is left, the recovery under way stops nothing: the client lets the spell go, and the scripts hear of no
     * cooldown because of it. At 0 the spell is as one on cooldown until start + length: refused with the same message and
     * nothing sent; GetSpellCooldown, GetActionCooldown (macros too), GetShapeshiftFormCooldown and the tooltips tell the recovery. From
     * that time on it goes again, though `left` is still 0 until you say otherwise: the server then decides. At 0 with a
     * `length` of 0 it is refused until you say otherwise, and shown as a spell that waits for an event: for the scripts a
     * cooldown that is not enabled.
     *
     * The rest is on top, with charges left too, and the longest counts: the global cooldown, the RecoveryTime and
     * CategoryRecoveryTime of the spell, which start with its cast when they are not 0, and the cooldowns the server sends. So
     * give no recovery of its own to a spell that is to go several times in a row. The client takes no charge away after a cast:
     * until your next statement a spell whose last charge has gone still goes to the server, which refuses it. The spells of an
     * item in use and those of the pet are not concerned.
     *
     * The scripts are told inside this call, once each: SPELL_UPDATE_CHARGES, without argument, when those of a spell changed; and
     * before it, when what they hear of a cooldown changed, ACTIONBAR_UPDATE_COOLDOWN, UPDATE_SHAPESHIFT_COOLDOWN with a bar of forms,
     * and SPELL_UPDATE_COOLDOWN. The same statement again tells nobody, and neither does one without a player in the world, as
     * during a change of map: read the charges at PLAYER_ENTERING_WORLD too. SPELL_UPDATE_CHARGES is an event of the client: an
     * extension that adds the same name with set_event_names has the same event.
     *
     * It only refuses, or takes back such a refusal: nothing here casts, nor lets a script do what is protected.
     *
     * 1, or 0 with nothing changed: a null list with a `count`, more than EXT_CHARGE_CATEGORIES_MOST or EXT_CHARGE_SPELLS_MOST, a
     * struct_size too small or not the one of the first, a category that is 0 or there twice, a `most` of 0, a `left` above it, a
     * `length` too long, null `spells` with a `spell_count`, a spell that is 0 or there twice, in one category or in two.
     */
    int (*set_charges)(const ext_spell_charges* categories, uint32_t count);

    /*
     * The charges stated for this spell: for its count on a button, and for the thin edge of a recovery while some are left, which
     * the scripts of the client do not know. Set `struct_size` of `out` before. `start` and `length` are 0 when no recovery is
     * under way; one whose end has passed is answered as it was stated, and so is a start ahead of the clock or from before it: a
     * frame of the type Cooldown takes such a start for a cooldown that is over, so give it one between 0 and GetTime. `spells` is
     * null and `spell_count` 0: they are not given back.
     *
     * 1, or 0 with `out` as it was: a spell without charges, a null `out`, a struct_size too small.
     */
    int (*charges)(uint32_t spell, ext_spell_charges* out);

    /*
     * The function that says whether a condition of a visual (ext_spell_visual) holds now: `kind` is one of EXT_CONDITION_, `condition`
     * the number the visual was given with, never 0, `caster` the guid of who casts or gave the aura, 0 for an area nobody cast, `viewer`
     * that of the player of this client, 0 without one. 1: it holds; any other answer and a script error: it does not.
     *
     * It is called on the main thread, in the middle of the start of a cast or of an aura, for each condition looked at, those of the
     * highest priority first: answer from what is known, and wait for nothing. The functions any thread may call serve inside it, no
     * other. The caster may be out of sight: the client knows no unit of its guid then. Null for none, as at the start. 1, or 0.
     */
    int (*set_visual_condition)(int (*fn)(uint32_t kind, uint32_t condition, uint64_t caster, uint64_t viewer));
} ext_spells_api;

/* ---- "amounts", version 1: the numbers of the game shown multiplied, and which effects of an aura are at work. */

/* The kinds of numbers. Energy, rage, runic power, percentages, honor, reputation and the like have none: never multiplied. */
#define EXT_AMOUNT_DAMAGE 0u         /* a blow and what of it was resisted, blocked or too much */
#define EXT_AMOUNT_HEALING 1u        /* a heal and what of it was too much */
#define EXT_AMOUNT_ABSORB 2u         /* what was absorbed of a blow or of a heal */
#define EXT_AMOUNT_THREAT 3u         /* the client writes none by itself */
#define EXT_AMOUNT_WEAPON_DAMAGE 4u  /* damage per second too */
#define EXT_AMOUNT_STAT 5u
#define EXT_AMOUNT_RATING 6u
#define EXT_AMOUNT_ATTACK_POWER 7u
#define EXT_AMOUNT_SPELL_POWER 8u
#define EXT_AMOUNT_ARMOR 9u
#define EXT_AMOUNT_BLOCK 10u         /* the block value of an item */
#define EXT_AMOUNT_RESISTANCE 11u
#define EXT_AMOUNT_HEALTH 12u
#define EXT_AMOUNT_MANA 13u
#define EXT_AMOUNT_KINDS 14u

#define EXT_AMOUNT_FACTOR_MOST 1e9

#define EXT_AMOUNTS_SHORT 1u   /* over the heads: "1.2K", "12K", then M, B, T and Q, cut and not rounded */
#define EXT_AMOUNTS_GROUPED 2u /* the digits by three, with `thousands` between them */

typedef struct ext_amount_factors {
    uint32_t struct_size;
    uint32_t flags;        /* EXT_AMOUNTS_; they change only the numbers whose factor is not 1 */
    const double* factors; /* one for each kind, in the order of EXT_AMOUNT_; above 0, at most EXT_AMOUNT_FACTOR_MOST */
    uint32_t count;        /* of `factors`: a kind past it has the factor 1, a factor past EXT_AMOUNT_KINDS is not read */
    const char* thousands; /* 1 to 7 bytes; null for "," */
    const char* decimal;   /* 1 to 7 bytes; null for "." */
} ext_amount_factors;

#define EXT_POINTS_READ 0u     /* the points of one effect, before the stacks of an aura */
#define EXT_POINTS_FINISHED 1u /* a number about to be written */

#define EXT_NO_SLOT 0xFFFFFFFFu

/* What a number of the text of a spell is made of. */
typedef struct ext_effect_points {
    uint32_t struct_size;
    uint32_t spell;   /* the one whose effect is read: the one the text names with "$12345s1", not the one of the text */
    uint32_t stage;   /* EXT_POINTS_ */
    uint32_t effect;  /* its place, 0 to 31 as the `index` of ext_spell_effect; the first of `effects` */
    uint32_t effects; /* those the number reads, a bit each: 1 for the place 0, 2 for the place 1, 4 for the place 2... */
    uint32_t stacks;  /* of the aura shown; 1 elsewhere */
    uint32_t pet;     /* 1 for a spell of the pet */
    uint32_t slot;    /* of the aura on `unit`, as SMSG_AURA_UPDATE counts them; EXT_NO_SLOT for anything but the tooltip of an aura */
    uint64_t unit;    /* who has the aura; 0 with EXT_NO_SLOT */
    float lowest;     /* yours to change. The same number twice where there is only one */
    float highest;
} ext_effect_points;

typedef struct ext_amounts_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * From now on the client shows the numbers of each kind multiplied by its factor. All is copied, and takes the place of
     * what was given before. Null gives the real numbers back, as at the start and when the DLL goes. It stays from one
     * character and one load of the interface to the next. Nothing shown is written anew: refresh the bars and the tooltips.
     *
     * Multiplied in this version of the table: COMBAT_LOG_EVENT, COMBAT_LOG_EVENT_UNFILTERED and CombatLogGetCurrentEntry,
     * COMBAT_TEXT_UPDATE, UNIT_COMBAT, and the numbers over the heads of units; the texts of the spells, wherever the client
     * writes them (`description` of "spells" too), and the cost in mana of their tooltips; the tooltips of the items: damage,
     * armor, block, stats, resistances, and the difference with what is worn; what the tooltip of a beast tells of it once its
     * lore is known. A table whose struct_size is under 24 leaves the items real: do not give it the factors of a server.
     *
     * A stat of an item has the kind of its number: 0 and 43 mana, 1 and 46 health, 3 to 7 stat, 12 to 37 and 44 rating, 38 to
     * 40 attack power, 41, 42 and 45 spell power, 47 resistance, 48 block; another one is real. Damage is multiplied before it
     * is made whole, and a product a hair off a whole number is that number. The attack power a weapon gives to the forms of a
     * druid is the one a server counts, whole(dps x 14) - 767, as soon as attack power has a factor. The name of an
     * enchantment is a text with numbers in it: see set_enchantment_text.
     *
     * In the text of a spell the kind of a number is the one of the effect it reads, from a list of the client: an effect
     * that is not in it, a number that reads no effect ("0.3 x attack power") and a percentage stay real. A number worked out
     * from several effects is multiplied as a whole when their factors are the same, and real otherwise. A plural is the one
     * of the real number. One decimal at most is written, with `decimal`, where the client writes some.
     *
     * Only what is shown changes. The client counts with the real numbers, and so do the functions of the scripts that read
     * units and items (UnitHealth, UnitStat, GetItemStats...) and the combat log written on the disk. The events carry the
     * product as it is, not rounded and with no upper limit: a "%d" of a script cuts its decimals, and holds 2147483647 at
     * most. Energy given or drained is mana when the kind of power is 0, and real otherwise. An overkill of -1, which says
     * none, stays -1. The log of a building that is hit or repaired is multiplied, the number over the building is real.
     *
     * 1, or 0 with nothing changed: a struct_size too small, an unknown flag, a null `factors` with a `count`, a factor that
     * is not a number or out of its bounds, a separator that is empty or too long.
     */
    int (*set_factors)(const ext_amount_factors* factors);

    /*
     * From now on `fn` may write the name of an enchantment in the tooltips of the items: those an item has, the bonus of its
     * sockets and what a gem gives. Null takes it away. The factors never change such a name.
     *
     * `name` is the one of the data. `value` is the number the client puts in the place of a "$i" of it, 0 for a bonus and for
     * a gem; it is real. The other numbers are in the text: the effects of the enchantment are in "rows". Answer 1 with the
     * whole name in `out`, UTF-8 with its ending zero, `size` bytes at most, 1024 or more: the client puts "Socket Bonus", the
     * time left or the charges around it. Answer 0, or 1 with an empty text, for what the client writes by itself.
     *
     * The tooltip is half written: while `fn` runs every function that is called on the main thread is refused, as the first
     * comment of this header says for another thread. "progress", "shaders" and "rows" answer. It must return.
     *
     * 1, or 0 off the main thread.
     */
    int (*set_enchantment_text)(int (*fn)(uint32_t enchantment, const char* name, int32_t value, char* out, uint32_t size));

    /*
     * From now on `fn` may change the numbers that a text of a spell takes from its effects, wherever the client writes one:
     * the amount an aura really has, a heal your server reduces. Null takes it away. It is asked twice.
     *
     * EXT_POINTS_READ, for each effect as it is read: a $s, $m or $o, and each $m of a ${...}. The points come with their sign,
     * and a $o is not yet multiplied by the ticks. Answer 0: they stay as they are. 1: `lowest` and `highest` are changed, and
     * the stacks still multiply them. 2: they are changed, and hold the stacks already.
     *
     * EXT_POINTS_FINISHED, for the number a $s, $m, $o, ${...} or $<...> is about to write: without its sign for the first
     * three, the stacks, the ticks and the sum done. A ${...} that reads no effect is not asked. One that reads the effects of
     * several spells is asked for the first it reads, and `effects` holds those of that one. 0: as it is; 1 or 2: changed.
     * Of a ${...} and of a $<...> `lowest` alone is written, of a $m `lowest`, of a $M `highest`.
     *
     * The numbers are real, percentages too: the factors come after. One that is changed is written with a decimal when it is
     * not whole, but for a ${...} changed only by what it reads, and a plural after it is its own. An answer with a number
     * that is none, or past 1e9 either way, counts as 0.
     *
     * Only texts change: what the client works out with the same points, for a trainer, a lock or a craft, does not. An aura of
     * a member of the group who is out of sight has no slot. `points` is good during the call, which comes while a text is
     * half worked out: what set_enchantment_text says of the tables and of its function holds for this one.
     *
     * 1, or 0 off the main thread.
     */
    int (*set_effect_points)(int (*fn)(ext_effect_points* points));

    /*
     * Which effects of an aura are at work: a bit each, 1 for the place 0 of the spell, 2 for the place 1, up to the place 31, as the
     * `index` of ext_spell_effect. `slot` is the one of SMSG_AURA_UPDATE, of ext_effect_points and of ext_aura in ext_api.h, whose
     * flags only have three bits for it. They come from the message: the mask of 32 bits of an aura that has the flag 0x40, the
     * three lowest bits of its flags otherwise.
     *
     * The client knows no amount of an effect, since that message has none: they are for your server to tell.
     *
     * 0: no unit of that number in sight, no aura in that slot, or none of its effects at work.
     */
    uint32_t (*aura_effects)(uint64_t unit, uint32_t slot);
} ext_amounts_api;

/* ---- "items", version 1: what the server says of an item past what the client reads, items the client keeps for as long as it
 * runs only, and a line under the name of an item. */

#define EXT_ITEM_ANSWERED 1u /* the server described the item */
#define EXT_ITEM_REFUSED 2u  /* the server knows no such item, or no longer */

#define EXT_ITEM_NAME_LINE_SIZE 1024u

typedef struct ext_items_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * `fn` is told each answer of the server about an item, after the client has stored it and before those who wait for it: a
     * tooltip that opens with the answer finds what `fn` noted.
     *   id      the number of the item;
     *   what    EXT_ITEM_ANSWERED or EXT_ITEM_REFUSED. An item may be answered again, also when nobody asked: it was changed;
     *   flags   the Flags field of the item, 0 for a refusal;
     *   tail    the bytes of the message the client did not read, `size` of them, for the call only. The server may put there
     *           what the client has no field for. Whole, whatever its length. Null with a `size` of 0 when there is none: a
     *           refusal, a message cut short, an answer to several items, of which each is told by itself.
     * It answers 1 for an item that is not to be kept on disk, else 0. An item read from the disk is not told, so that what
     * `fn` noted of it in an earlier session is missing: answer 1 for the items it notes something of. An item stays off the
     * disk until the client closes, also when it is answered again and `fn` answers 0.
     *
     * It runs as the code of the client, as inside `as_own` of "lua", and must return. 1; 0 from another thread.
     */
    int (*set_answer)(int (*fn)(uint32_t id, uint32_t what, uint32_t flags, const uint8_t* tail, uint32_t size));

    /*
     * The numbers `first` to `last`, both in it, are of items the server makes and takes back while it runs. One range, in
     * place of the one before; 0, 0 for none. The client does not write them to the disk and does not take them from it, and a
     * refusal takes away the record of one that is loaded, where it leaves that of any other item.
     *
     * Ask at the start, before the client reads its file; later, what came from the file in the range goes.
     *
     * A record goes between two frames, a quarter of a second later at most, and not while the client knows an item of this
     * number, in a bag for instance: it goes after the last one. An answer that comes before keeps it. A piece another player
     * wears stays drawn until its item is answered again.
     *
     * 1; 0 with nothing changed when `first` is above `last`, or from another thread.
     */
    int (*set_volatile)(uint32_t first, uint32_t last);

    /*
     * `fn` is asked for a line each time the tooltip of an item is written, that of a comparison too: under its name and
     * "Heroic", above how it binds. Not for a tooltip of the name alone.
     *   id      the number of the item;
     *   text    where the line goes, UTF-8, empty. `size` is EXT_ITEM_NAME_LINE_SIZE, the ending zero counted; the client puts
     *           a zero in the last byte in any case;
     *   argb    its colour, 0xAARRGGBB, white when it comes in.
     * It answers 1 to add the line; 0, or an empty text, adds nothing.
     *
     * The tooltip is half written: while `fn` runs every function that is called on the main thread is refused, as the first
     * comment of this header says for another thread. "progress", "shaders" and "rows" answer. It must return.
     *
     * 1; 0 from another thread.
     */
    int (*set_name_line)(int (*fn)(uint32_t id, char* text, uint32_t size, uint32_t* argb));
} ext_items_api;

/* ---- "sound", version 1: sounds the DLL starts and holds: their volume, their loop, their fades, their end. */

/*
 * What a sound is among those of the client: the volume of the player it follows, and the settings that turn it off. The
 * general volume and "all sound" count for each of them.
 */
#define EXT_SOUND_MASTER 0u   /* nothing else */
#define EXT_SOUND_EFFECTS 1u  /* the volume and the setting of the effects; the voices too, which have none of their own */
#define EXT_SOUND_MUSIC 2u    /* of the music. One at a time: see `play` */
#define EXT_SOUND_AMBIENCE 3u /* of the ambience */

/* ext_sound.flags */
#define EXT_SOUND_LOOP 1u /* it starts again at its end, until it is stopped */

/* The most sounds held at once, and among them the most loops. Those that fade out count until they are silent. */
#define EXT_SOUNDS_MOST 32u
#define EXT_SOUND_LOOPS_MOST 8u

typedef struct ext_sound {
    uint32_t struct_size;
    uint32_t file_id;  /* the data number of the file, for a null `file` */
    const char* file;  /* its path, as for PlaySoundFile, under 260 bytes, or its number in digits ("files"); or null */
    uint32_t channel;  /* EXT_SOUND_MASTER to EXT_SOUND_AMBIENCE */
    uint32_t flags;    /* EXT_SOUND_LOOP or 0 */
    float volume;      /* 0 to 1, cut to these: a part of what the player chose, never more */
    float fade_in;     /* in seconds; 0 or less for none */
} ext_sound;

typedef struct ext_sound_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * Starts a sound, the same on each side: it has no place in the world. `sound` gets its number, never 0, good until it
     * ends. An mp3, or a file above 1 MB, is read while it plays; another is read once and kept for the next time.
     *
     * The player is above it. A loop whose channel is off, or is turned off, is silent and stands still, and goes on from
     * there with the setting; it may be started so. A sound that plays once is refused while its channel is off; turned off
     * later, it goes on unheard to its end. When more sounds play than can be mixed, the loops go first and those that play
     * once last, after the sounds of the game: one that finds no place is soon over.
     *
     * During a film, one of the client or one a MovieFrame shows, the loops stand still and nothing starts. During a
     * cinematic of the game the channel of the music is off. What plays once and began before goes on, and is heard.
     *
     * One music at a time. A sound of EXT_SOUND_MUSIC takes the place of the one before and of the one of PlayMusic, which fade
     * out in half a second, and PlayMusic takes its place in the same way. StopMusic does not stop it. As long as it is held,
     * silent or not, the zone has no music; that of the zone comes back as after StopMusic. The music of the login screens
     * is another: StopGlueMusic stops it.
     *
     * The sounds held stop when the interface closes: a reload, the way from the login screens to the game and back.
     *
     * 1; 0 with nothing started and `sound` as it was: a struct_size too small, an unknown channel or flag, a number that is
     * not finite, no file of this name or number, too many sounds or loops held (the music it takes the place of does not
     * count), a film, a client without sound. A file that cannot be read is a sound that ends.
     */
    int (*play)(const ext_sound* what, uint64_t* sound);

    /*
     * Ends a sound: at once with a `fade` of 0 or less, else in so many seconds. One that stands still, or is not read yet,
     * ends at once. Another call during the fade changes its length. 1, or 0 for a sound that is over and for a `fade`
     * that is not finite.
     */
    int (*stop)(uint64_t sound, float fade);

    /* 1 from `play` to the end, while the file is read and while it stands still too; 0 once it fades out, or is over. */
    int (*playing)(uint64_t sound);

    /* The volume of ext_sound, from now on. 1, or 0 for a sound that is over and for a volume that is not finite. */
    int (*set_volume)(uint64_t sound, float volume);

    /*
     * From now on `fn` is told each sound that is over, once, whatever ended it: its last byte, `stop` when it is silent,
     * another music, a file that cannot be read, another audio device, the interface that closed. It is told at the start of a
     * frame, never inside a call of this table, and may call them all. The number is no longer good. Null takes it away.
     *
     * It runs as the code of the client, as inside `as_own` of "lua", and must return. 1, or 0 off the main thread.
     */
    int (*set_ended)(void (*fn)(uint64_t sound));
} ext_sound_api;

/* ---- "stages", version 1: several models in one frame, seen by one camera, each with its place and its animations. */

/*
 * A stage is shown by a frame of the type Model: the models of a shop, the trophies of a shelf, a rider and what is ridden. They
 * share one depth, so that what stands behind is hidden, one camera, and the light and the fog the scripts give to the frame.
 *
 * Its space is that of the models: z is up, a model looks along x with y on its left, and a unit is a yard of the world.
 *
 * SetLight of the frame lights all of them, newer models too, by a direction or from a point of the stage. Newer models have
 * their particles and their ribbons. Two large see-through models that cross may be drawn in the wrong order. What bends the
 * picture behind it draws nothing in a window.
 *
 * No unit is put on a stage: a stage tells nothing of the world. It moves, sizes and shows no frame, so all of it works in combat.
 *
 * The screen where a character is made can be a stage too, beside the background and the character the client has there: see
 * `client_model`.
 */

/* The most stages at once, and the most models of all of them together: those hidden or not read yet count, and those that leave. */
#define EXT_STAGES_MOST 256u
#define EXT_STAGE_MODELS_MOST 64u

/* The farthest a coordinate may be from 0, and the smallest and the largest scale. */
#define EXT_STAGE_FARTHEST 100000.0f
#define EXT_STAGE_SMALLEST 0.0001f
#define EXT_STAGE_LARGEST 1000.0f

typedef struct ext_stage_camera {
    uint32_t struct_size;
    float x, y, z;                      /* the eye */
    float target_x, target_y, target_z; /* what it looks at: 0.1 away at least, and not straight above or below the eye */
    float roll;                         /* in radians */
    float field_of_view;                /* of the DIAGONAL of the frame, as in the files of the models, in radians: 0.01 to 3 */
    float near_clip;                    /* nothing is drawn nearer than this, above 0, nor beyond far_clip */
    float far_clip;
} ext_stage_camera;

/* What to put on a stage: a display, else a file, else the number of a file. The first that is not 0 counts. */
typedef struct ext_stage_model {
    uint32_t struct_size;
    uint32_t file_id;               /* the data number of the file */
    const char* file;               /* its path, under 260 bytes, or its number in digits ("files") */
    const ext_model_outfit* outfit; /* the clothes and the face for this display, or null for those the display has of its own */
    uint32_t display;               /* CreatureDisplayInfo */
    uint32_t reserved;              /* 0 */
} ext_stage_model;

/* ext_stage_place.flags */
#define EXT_STAGE_HIDDEN 1u /* not drawn, nor what stands on it; it is read and counts all the same */

/*
 * Where a model stands. It is turned by `yaw`, to its left, then `pitch`, its front down, then `roll`, its left side up, in
 * radians, then sized by `scale`.
 */
typedef struct ext_stage_place {
    uint32_t struct_size;
    uint32_t flags;
    uint64_t parent; /* a model of the same stage: x to scale are then from its `point`; 0 for the stage */
    uint32_t point;  /* the number of an attachment of the parent, as 1 for the right hand */
    float x, y, z;
    float yaw, pitch, roll;
    float scale;     /* EXT_STAGE_SMALLEST to EXT_STAGE_LARGEST */
    float alpha;     /* 0 to 1, cut to these. That of the frame counts too, and what stands on a model fades with it */
    uint32_t reserved; /* 0 */
} ext_stage_place;

/* ext_stage_animation.flags */
#define EXT_STAGE_BLEND 1u /* it goes over from the pose of before instead of jumping */
#define EXT_STAGE_ONCE 2u  /* one that loops plays once too, and stays in its last pose */

/*
 * A weapon in a hand, as in the world: the model and the textures of the newer tables, else those of the 3.3.5 table. One that no
 * table has, or that has no model, puts nothing in the hand, and is no reason to refuse the rest.
 */
typedef struct ext_stage_weapon {
    uint32_t display;        /* ItemDisplayInfo; 0 for an empty hand */
    uint32_t inventory_type; /* of the item: 14 is a shield, on the arm; 25 and 26, what is thrown, guns, crossbows and wands, are in the right hand */
} ext_stage_weapon;

/* All that a character wears and holds. What is 0 is not worn. */
typedef struct ext_stage_clothes {
    uint32_t struct_size;
    uint32_t items[11];          /* ItemDisplayInfo, in the order of ext_model_outfit */
    ext_stage_weapon weapons[3]; /* main hand, off hand, ranged. A later one takes the place of an earlier one in the same hand */
} ext_stage_clothes;

/* `which` of `client_model` */
#define EXT_STAGE_BACKGROUND 1u
#define EXT_STAGE_CHARACTER 2u

typedef struct ext_stage_animation {
    uint32_t struct_size;
    int32_t animation; /* AnimationData; -1: the part of `key_bone` does again what the body does */
    int32_t variation; /* from 0; -1, or one the model has not, for any */
    int32_t key_bone;  /* the part of the body a key bone moves; -1 for the whole. Key bones that lie on one bone are one part */
    uint32_t start;    /* where it starts, in ms of the animation: start / speed is at most 1073741823 */
    float speed;       /* 1 as in the file, up to 100, 0.01 at least; 0: it stays in the pose at `start` */
    uint32_t flags;
} ext_stage_animation;

/*
 * A point of a model, in the space of the stage, and two directions of length 1. With a struct_size of 40, that of its first form,
 * nothing is written from `scale` on.
 */
typedef struct ext_stage_point {
    uint32_t struct_size;
    float x, y, z;
    float forward_x, forward_y, forward_z;
    float up_x, up_y, up_z;
    /*
     * How large what stands there with a scale of 1 is drawn, times its file. All is counted: the size of the point in its model, the
     * place of that model and of those it stands on, and the size the frame or the background of the screen gives them. It is the
     * length of the first direction before it was made 1.
     */
    float scale;
} ext_stage_point;

/* `flags` of `remove` */
#define EXT_STAGE_LET_END 1u /* its particles and ribbons end first */

/* `what` of the function of `set_told` */
#define EXT_STAGE_READY 1u /* the model and what it wears can be drawn, and is from now on */
#define EXT_STAGE_NEVER 2u /* its file is not there, or cannot be read. It keeps its number until it is removed */
#define EXT_STAGE_ENDED 3u /* the animation of a part is over, and the part in its last pose */
#define EXT_STAGE_GONE 4u  /* one removed with EXT_STAGE_LET_END has left, with all that stood on it: their places are free */

typedef struct ext_stages_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * Has a frame show a new stage, empty. `stage` gets its number, never 0. Of the type Model itself: no PlayerModel, nor any
     * other kind made from it. The frame must show no model of its own; one that a script gives it later is shown in place of the
     * stage, which waits until ClearModel.
     *
     * The frame of the screen where a character is made can be given too, whatever its type, while it is shown. Its stage is shown
     * beside the background and the character of the client, by the camera of the background until `set_camera`. What is added
     * is lit as the character. It is over as soon as the screen is left, and the client's models are then as if nothing had been
     * asked of them.
     *
     * The stage lives until `close`, the end of the frame or of the interface, or that of the DLL.
     *
     * 1, or 0: a dead widget, another kind of frame, one that has a model or a stage, or too many stages.
     */
    int (*open)(uint64_t frame, uint64_t* stage);

    /* Takes the stage away with all its models. Nothing more is told of them. 1, or 0 for no stage. */
    int (*close)(uint64_t stage);

    /*
     * The camera of the stage, copied. The client never moves it. Until the first call nothing is drawn. 1, or 0 for no stage and
     * for numbers other than ext_stage_camera says.
     */
    int (*set_camera)(uint64_t stage, const ext_stage_camera* camera);

    /*
     * Puts a model on the stage: at 0, 0, 0, of its own size, doing what it does by itself. `model` gets its number, never 0, good
     * until it leaves. It is read meanwhile, and drawn once it is told ready: it may be placed and animated before. A display has
     * the colours and the clothes it has in the world, not the size: that is `scale`.
     *
     * 1; 0 with `model` as it was: no stage, a struct_size too small, nothing to put, a name too long, a file number the client
     * has no file for, a display no file has, an outfit that set_model_outfit would refuse or that is for another display, a
     * reserved number that is not 0, too many models. A path where no file is is told, as EXT_STAGE_NEVER.
     */
    int (*add)(uint64_t stage, const ext_stage_model* what, uint64_t* model);

    /*
     * Where a model stands from now on. A stage costs least when `place` is called for what moves alone.
     *
     * 1; 0 with nothing changed: no model, numbers other than ext_stage_place says, a parent that is of another stage, is the
     * model itself or stands on it, or is read and has no such point. When the parent is read later and lacks the point the
     * model is not drawn.
     */
    int (*place)(uint64_t model, const ext_stage_place* place);

    /*
     * Has a part of a model play an animation from its `start`, from now on. The whole of the model goes on in the parts that were
     * given none. One the model lacks becomes the one the client falls back to, as in the world: ask `sequence` before.
     * An animation in a file of its own starts once that file is read. One the file does not mark as a loop, or with
     * EXT_STAGE_ONCE, ends, and is told; one held at a speed of 0 is not. One whose file is not there ends at once.
     *
     * 1; 0 with nothing changed: no model, numbers other than ext_stage_animation says, `animation` -1 for the whole, a model that
     * is read and has no such key bone.
     */
    int (*animate)(uint64_t model, const ext_stage_animation* what);

    /*
     * Takes a model off with all that stands on it. Their numbers are no longer good, and nothing more is told of them but
     * EXT_STAGE_GONE. With EXT_STAGE_LET_END they stay to be seen, 30 seconds at most, until their particles and ribbons are gone;
     * at once all the same where they are not seen.
     *
     * What counts among EXT_STAGE_MODELS_MOST: without the flag all of them are off the count on return. With it, `model` is told
     * EXT_STAGE_GONE once, also when it went at once or with another one it stood on, and is off the count by then. What stood on
     * it at this call is not told of by itself, and is off the count by then too: take off the whole branch. One of them that was
     * removed before with the flag is no longer part of that branch, and is told of by itself.
     *
     * 1, or 0 for no model, for one of the client and for an unknown flag.
     */
    int (*remove)(uint64_t model, uint32_t flags);

    /*
     * `fn` is told what becomes of the models of all the stages: each is told ready or never once, each end of an animation,
     * and that one has left which was removed with EXT_STAGE_LET_END: its number only names it then, and `add` may take its place.
     * `key_bone` is that of the animation, -1 for the whole and for all the others. It is told at the start of a frame, never inside a call of this table,
     * and may call them all. A hidden stage is told of too when a model is ready, so that it can be shown full.
     *
     * It runs as the code of the client, as inside `as_own` of "lua": do nothing for a script that the client refused it. It must
     * return. One function; null for none. 1, or 0 off the main thread.
     */
    int (*set_told)(void (*fn)(uint64_t model, uint32_t what, int32_t key_bone));

    /*
     * These four read a model that was told ready, and never wait for a file. 1, or 0 with nothing written: no model or one that is
     * not ready, no such thing in it, a struct_size too small, one that waits for a parent that is not ready. What they give
     * is where it is now, on a hidden stage too.
     */

    /* A camera of the file, from 0, moved by its animation, in the space of the stage. set_camera may refuse it. */
    int (*camera)(uint64_t model, uint32_t index, ext_stage_camera* out);
    /* Where an attachment is, as for ext_stage_place. 0 too when the scales of those it stands on leave it no size, or no end. */
    int (*point)(uint64_t model, uint32_t attachment, ext_stage_point* out);
    /*
     * How long the model plays this animation, in ms at a speed of 1; `variation` -1 as 0. 0 for one it has not: no other is
     * given in its place.
     */
    int (*sequence)(uint64_t model, uint32_t animation, int32_t variation, uint32_t* ms);
    /* 1 when a part of the model is moved by this key bone. */
    int (*has_bone)(uint64_t model, uint32_t key_bone);

    /*
     * The models the client itself has on the screen where a character is made: `which` is EXT_STAGE_BACKGROUND or
     * EXT_STAGE_CHARACTER. `model` gets the number of that model, the same each time, good as long as the stage. It is told of from
     * now on, and all of this table works on it but `remove`. They do not count among the models of the stages.
     *
     * The background stands where the client puts it, and in the size the screen gives it, until `place`; it stands on nothing.
     * The character stands on the point 0 of the background, and `place` may have it stand elsewhere: in the stage, or on a model
     * that was added. On a background that lacks the point it stands at 0, 0, 0. The way the scripts of the screen turn it is
     * added to `yaw`. When what it stands on is removed it goes back to the background.
     *
     * The client makes the character again for another race, sex, class or body, and reads another background for another race.
     * The number stays. Before it is seen, the new one gets the place, `alpha` and EXT_STAGE_HIDDEN of the last one, the clothes of
     * `wear`, and the models that stand on it: those whose point it lacks are not drawn. It is told ready again, once. Its
     * animations are not kept: they are for the function of `set_told` to give again.
     *
     * 1; 0 with `model` as it was: no stage, a stage of any other frame, another `which`.
     */
    int (*client_model)(uint64_t stage, uint32_t which, uint64_t* model);

    /*
     * Has a character wear and hold what `clothes` says and nothing else: that of the client, or a display with a character of its
     * own. The face stays. Null gives back the clothes of the class, or those the display came with. The clothes come once they
     * are read, and nothing is told of it. A display that has its clothes painted on its skin is not drawn until its bare skin is
     * made, for some pictures. A weapon takes the place of what the client had in that hand, and the models of the
     * stage that stand on the point stay there. The animations that go with a weapon are given by `animate`.
     *
     * It is what is seen that changes: the server is told the same when the character is made.
     *
     * 1; 0 with nothing changed: no model, one that is no character, a struct_size too small, no such type of item, a shield
     * anywhere but in the off hand.
     */
    int (*wear)(uint64_t model, const ext_stage_clothes* clothes);

    /*
     * Blurs these models of the stage, and what they wear, behind all the others, which stay sharp. That of the client that is the
     * background can be one of them, whatever it shows later. One that is not named is sharp, also when it stands on one that is:
     * a character on a blurred background. A sharp model stays hidden by what is solid before it, blurred or not; what is see-through
     * among the blurred, as smoke, is always behind it. Models of one file may be drawn as one, and are then all blurred when one is.
     *
     * `strength` is how far a point spreads, in parts of the height of the frame, so that it looks the same at any size: 0.002 is
     * soft, 0.01 clearly blurred, 0.04 leaves patches of colour; more than 1 counts as 1. It costs one more pass over the frame,
     * and may be given anew for each picture.
     *
     * All that is under the frame in its rectangle is blurred too, where the models leave the interface behind it to be seen.
     *
     * The list takes the place of the last one, and is copied. No model, or a strength of 0: as before the first call. A model
     * added later is sharp until the next call. 1; 0 with nothing changed: no stage, one that is no model of it, a strength under
     * 0 or that is no number.
     */
    int (*set_blur)(uint64_t stage, const uint64_t* behind, uint32_t count, float strength);
} ext_stages_api;

/* ---- "addons", version 1: addons that are not in the list of the client, and that the DLL answers for. */

/* The answers of `state`. */
#define EXT_ADDON_UNKNOWN 0    /* no addon of the DLL */
#define EXT_ADDON_NOT_LOADED 1
#define EXT_ADDON_LOADING 2    /* good for an addon that depends on it, as in the list of the client: a circle ends here */
#define EXT_ADDON_LOADED 3

/* Why an addon cannot be loaded: the reasons of the client, which its scripts get as "MISSING", "DISABLED"... */
#define EXT_ADDON_LOADABLE 0u /* no reason */
#define EXT_ADDON_MISSING 1u
#define EXT_ADDON_DISABLED 2u
#define EXT_ADDON_BANNED 3u
#define EXT_ADDON_CORRUPT 4u
#define EXT_ADDON_INSECURE 5u
#define EXT_ADDON_DEMAND_LOADED 6u     /* it waits to be asked for, and `demand_load` is 0 */
#define EXT_ADDON_INTERFACE_VERSION 7u
#define EXT_ADDON_INCOMPATIBLE 8u

/*
 * What the client asks about these addons. Each function may be null. A name is compared without case, as in the list of the
 * client; it may be any text a script gave, and is good during the call only.
 *
 * Except for `owns`, a function is asked about a name that the list of the client does not hold, never about another: a name in
 * that list is answered by the client, whatever `owns` says of it later. They are asked for LoadAddOn, IsAddOnLoaded,
 * GetAddOnInfo and GetAddOnMetadata with a name, and for the dependencies, needed or optional, and the LoadManagers of the
 * addons of the list. LoadWith does not know these addons, nor do the scripts that enable or disable one, IsAddOnLoadOnDemand,
 * GetAddOnDependencies, GetAddOnMemoryUsage and GetAddOnCPUUsage. The last value of GetAddOnInfo is "INSECURE" for each of them.
 *
 * They run as the code of the client, as inside `as_own` of "lua", whoever asks, and must return. A script error that leaves one
 * goes to the log of the client, and the answer is then 0.
 */
typedef struct ext_addon_source {
    uint32_t struct_size;
    uint32_t reserved; /* 0 */

    /*
     * 1: the list of the client leaves this addon out. It is not shown, not sent to the server, and not loaded by the client.
     * Asked for each folder of Interface\AddOns, of the archives and of the disk, each time the list is made: when the server
     * has accepted an account, before the characters are shown. One that is in both may be asked twice.
     */
    int (*owns)(const char* name);

    /*
     * EXT_ADDON_UNKNOWN to EXT_ADDON_LOADED, for the interface of the game, also when the login screens ask, and when the game
     * asks before its own files are loaded. Null: what `loadable` says is enough, and none of them is ever loaded. An addon that
     * the client is having `load` load is asked about too: it counts as loaded once this says EXT_ADDON_LOADED, though `load` has
     * not returned, and as loading for any other answer. When this asks the client about the name it is asked about, it is not
     * called again: the client then answers that the addon is loading while `load` loads it, and not loaded at any other time.
     */
    int (*state)(const char* name);

    /*
     * Whether an addon that `state` knows can be loaded, now or in the game. `demand_load` 0: with the interface, by itself; 1:
     * because a script or another addon asks for it. 1, or 0 with why: EXT_ADDON_MISSING to EXT_ADDON_INCOMPATIBLE in `reason`, or
     * in `dependency_reason`, `reason` left at 0, when it is one of those it needs. Both are 0 before the call. 0 without a reason,
     * or an unknown number, counts as EXT_ADDON_MISSING. Null: all that `state` knows can be loaded.
     */
    int (*loadable)(const char* name, int demand_load, uint32_t* reason, uint32_t* dependency_reason);

    /*
     * Loads an addon that `loadable` accepts and that is neither loading nor loaded, with those it needs. 1 once it is loaded, or 0.
     * The client signals no ADDON_LOADED for it and keeps no saved variables: that is yours.
     *
     * `load_files` of "interface" is accepted here even when it is an addon of the player that asks, as the client does for its
     * own addons. From this function itself only, and for as long as it runs: not inside `as_own` or `protect`, not in a function a
     * script calls, those of the files included, not in another function you gave, called meanwhile. There the rules of
     * `load_files` hold as everywhere. The functions of "files" are the exception: when it is `load` itself that calls `read`,
     * `exists` or `list`, the function handed to it, the resolver and the provider are part of that call, and load_files is
     * accepted in them. What load_files says of when an interface takes files holds here too.
     */
    int (*load)(const char* name);

    /* The text of a line of its table of contents, `key` being "Title", "Notes", "Version", "X-..."; null without one. It is copied. */
    const char* (*metadata)(const char* name, const char* key);
} ext_addon_source;

typedef struct ext_addons_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * From now on `source`, which is copied, answers; null takes it away. One at a time. Give it before an account is accepted: the
     * list in place does not change. 1, or 0 with nothing changed: a struct_size too small, or off the main thread.
     */
    int (*set_source)(const ext_addon_source* source);
} ext_addons_api;

/* ---- "hooks", version 1: any function of the client, by its name. */

/*
 * A hook puts a function of the extension in the place of one of the client. The client's own code is not changed: it goes on being
 * called, by the function `next`.
 *   before    do your work, then return next(...)
 *   after     call next(...), do your work, return its result or another
 *   instead   do not call next
 *
 * What can be hooked: nearly every function, by its name: the interface and the scripts, the units, spells and items, the network, the
 * camera, the sound, the console, and all that reads a file. A new kind of model, tile, building or picture is hooked where it is read.
 * What never can, whatever its name (`attach` says which):
 *   - what draws the world, for each object of each frame: the ground, the grass, the buildings, the models, the water, the sky and the
 *     weather, their lights and the choice of what is seen. A place for a hook there would cost time to those who have no hook. So do
 *     the mathematics, the memory, the mixing of the sound and what talks to the card. The answer is EXT_HOOK_NO_PLACE, or
 *     EXT_HOOK_KEPT where the same file also reads or builds what it draws. What the units, the spells and the interface put into the
 *     world or over it, circles, names, the minimap, can be hooked. The chains of spells cannot;
 *   - what decides what the script of an addon may do: a hook would open it to every addon (EXT_HOOK_KEPT);
 *   - what is written `inline`: its callers may hold copies a hook would not meet (EXT_HOOK_COPIED, or not in the list at all).
 *
 * The header of your functions. The program holds the list of its functions, and a build leaves the same for people beside it, in
 * <program>.hooks.txt. Search that for a name; then HookList (third-party/hook-list), from the program and its .pdb of a build of the same
 * sources, writes a C header for the functions and structures you name:
 *   HookList Toundra.exe --source <sources> --header my_hooks.h --functions "Loaded=IsAddOnLoaded;Picture=CSimpleTexture::SetTexture(CSimpleTexture*, const char*"
 * Several functions may share a name: the start of the arguments, as the list has them, tells which. The header gives for each a type
 * Loaded_fn, its name Loaded_NAME, and two numbers, Loaded_SIGNATURE and Loaded_LAYOUT. Then:
 *   static Loaded_fn next;
 *   static uint8_t Mine(const char* name) { return next(name); }
 *   hooks->attach("my extension", Loaded_NAME, Loaded_SIGNATURE, 0, (void (*)(void))Mine, (void (**)(void))&next, &number);
 * For C++ there are headers of all the functions at once, made with a build of the client by its target HookHeaders: Toundra-hooks-<commit>.zip
 * holds wxl/hooks/<source file>.hpp, a struct for each function with its type, its name and the two numbers, for the Hook of the WarcraftXL SDK.
 *
 * Between two versions of the client a name is no promise: a function may be renamed, changed, split or gone. Then `attach` puts nothing,
 * answers the reason, one of those below, and the log says it. Only a marked point (EXT_HOOK_POINT) keeps its name and its signature. The
 * signature is all that the call carries: the types by their names, the size of each enum, whether a structure passed by value goes by its bytes
 * or by its address, and all the fields of one that goes by its bytes. It does not see behind a pointer: before you read the fields of a
 * structure there, compare `layout` of `describe` with Loaded_LAYOUT.
 *
 * What a hook may count on: every call of the function anywhere in the client meets it, the arguments are those the caller gave, and the
 * caller uses the result of the hook. Several extensions may hook one function: see `attach` for their order.
 *
 * What a hook must see to:
 *   - Nothing may jump out of it: no C++ exception, no longjmp, and no script error. A function of the table "lua" that may raise one is
 *     called under its `protect`.
 *   - `next` may not come back: a function of the scripts raises script errors, and one jumps over the hook. Hold nothing across `next`
 *     there, no lock, no memory, no C++ object with a destructor, or call it under `protect` and raise the error again after.
 *   - A function that takes a `taint` runs or keeps a script in the name of its owner: pass the one received on unchanged.
 *   - It may run on any thread, and on several at once: files, pictures and models are read on others than the main one, and units move on
 *     several. The C++ headers say "Can run on other threads than the main one" of the functions the program is known to call there; without
 *     these words it is not known, so ask GetCurrentThreadId. There, use no table that asks for the main thread, "lua" first of all.
 *   - `this` is the first argument. A structure given back by value is written where the caller made room: a C declaration of the function
 *     with `self` first says it right. Strings and objects are the client's.
 */

/* What find and attach answer. */
#define EXT_HOOK_CAN 1u        /* it can be hooked; for attach: it is */
#define EXT_HOOK_NO_NAME 2u    /* no function of this name: gone, renamed, inline, or called by nobody */
#define EXT_HOOK_CHANGED 3u    /* the function has another signature in this client */
#define EXT_HOOK_NO_PLACE 4u   /* it is in a part of the client without places for hooks: what draws the world, the memory... */
#define EXT_HOOK_KEPT 5u       /* it decides what the script of an addon may do, or draws the world: no hook by name */
#define EXT_HOOK_COPIED 6u     /* it is written inline: some callers may hold a copy of it, which a hook would not meet */
#define EXT_HOOK_SEVERAL 7u    /* functions of several files have this name: write "File.cpp!name" */
#define EXT_HOOK_VARIADIC 8u   /* a varying number of arguments, which a hook cannot pass on */
#define EXT_HOOK_NO_LIST 9u    /* the program holds no list of its functions, or not a whole one */
#define EXT_HOOK_NOT_NOW 10u   /* another thread than the main one, or the client closes */
#define EXT_HOOK_ARGUMENT 11u  /* a null name, function or `next`, or more than EXT_HOOKS_MOST hooks */
#define EXT_HOOK_ALTERED 12u   /* attach only: its code is not as the client was built, or cannot be written; another program may have hooked it */

#define EXT_HOOKS_MOST 4096u

/* `flags` of ext_hook_function. */
#define EXT_HOOK_POINT 1u      /* a marked point: its name and its signature are kept from one client to the next */

typedef struct ext_hook_function {
    uint64_t signature;        /* changes with all that the call carries: types by their names, and what goes by value whole */
    uint64_t layout;           /* changes with the structures it names, behind pointers too: their size and their fields, those of their bases too */
    const char* name;          /* that of the function, also when asked by the name of a point */
    const char* text;          /* the signature as text: "int (CGUnit_C*, float)" */
    const char* file;
    uint32_t line;
    uint32_t flags;
    uint32_t state;            /* EXT_HOOK_CAN, or why not */
    uint32_t hooks;            /* how many are on it now */
    void (*code)(void);        /* the function itself, to call it as the client does, its hooks met; null unless `state` is EXT_HOOK_CAN */
} ext_hook_function;

typedef struct ext_hooks_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * Whether a hook can be put on the function of this name and signature: EXT_HOOK_CAN or the reason. Nothing is changed. The list is
     * read by the first call of a function of this table, and never when there is none.
     */
    uint32_t (*find)(const char* name, uint64_t signature);

    /*
     * The function of this name, the `which`th from 0 when several have it; their texts stay good until the client ends. 1, or 0 when there
     * is none.
     */
    int (*describe)(const char* name, uint32_t which, ext_hook_function* out);

    /*
     * Puts `mine` on the function. `who` names the extension in the log and in the report of a crash. `next` is a variable of the
     * extension the client writes before `mine` can be called: the function to call to go on, with the same arguments and result. The
     * client writes it again when the hooks after this one change, so read it at each call and keep no copy; it must stay where it is
     * as long as the hook is on.
     *
     * Several hooks on one function: the lowest `order` is called first, by the client, the next one is what `next` gives it, and the last
     * calls the function itself. Of the same order, the one attached last is called first. 0 is usual.
     *
     * Any thread may be in the function meanwhile: it ends the call it began and meets the hook at the next one.
     *
     * EXT_HOOK_CAN with the number of the hook in `hook`, or the reason, which the log says too.
     */
    uint32_t (*attach)(const char* who, const char* name, uint64_t signature, int32_t order, void (*mine)(void), void (**next)(void), uint32_t* hook);

    /*
     * Takes a hook away; the others stay, in their order. 1, or 0 for a number that is none, or when the code of the function cannot be
     * written: the hook is still on. A call that began before still runs `mine` to its end, on this thread or on another, and its `next`
     * stays good. So do not unload the code of `mine` right after: the client itself takes every hook away when the DLL goes, and leaves
     * its code in memory when another thread is still in it.
     */
    int (*detach)(uint32_t hook);
} ext_hooks_api;

/*
 * ---- Why a function of "speaker" or of "models" refuses. 1 is done, 0 is not served: another thread, or the client closes. A refusal starts
 * nothing. -1 is no answer of it. Those the text of a function does not name are for later functions.
 */
#define EXT_REFUSED_ARGUMENT   (-2)  /* null, empty, an unknown flag, a number out of its range */
#define EXT_REFUSED_SCRIPT     (-3)  /* the code of an addon is running, or has something done for it, inside `as_own` too */
#define EXT_REFUSED_MOMENT     (-4)  /* no world, or it loads */
#define EXT_REFUSED_HELD       (-5)  /* already held */
#define EXT_REFUSED_NOT_HELD   (-6)
#define EXT_REFUSED_COMBAT     (-7)
#define EXT_REFUSED_NO_UNIT    (-8)  /* the client does not know it, or it is not a unit */
#define EXT_REFUSED_PLAYER     (-9)  /* another player */
#define EXT_REFUSED_UNKNOWN    (-10) /* no such row, or the model has no such animation */
#define EXT_REFUSED_NOT_LOADED (-11) /* its model is still loading: ask again */
#define EXT_REFUSED_SETTING    (-12) /* the player has them off */
#define EXT_REFUSED_FAR        (-13)
#define EXT_REFUSED_NAME_PLATE (-14) /* its name plate is shown, which takes the place of a bubble */
#define EXT_REFUSED_DEAD       (-15)
#define EXT_REFUSED_BUSY       (-16) /* it casts, or its body does something that is not cut */
#define EXT_REFUSED_STATE      (-17) /* it swims or sleeps */
#define EXT_REFUSED_PLAYING    (-18) /* it plays that already */
#define EXT_REFUSED_OTHER      (-19) /* it plays another one now: nothing to give back */
#define EXT_REFUSED_FULL       (-20) /* too many: ask later */
#define EXT_REFUSED_MISSING    (-21) /* the body or the model does not have it */
#define EXT_REFUSED_UNSEEN     (-22) /* it is not in this picture */

/* ---- "speaker", version 1: a character speaks, gestures, plays an animation, shows an effect. */

/*
 * Units are creatures, pets, vehicles and the character of this player, never another player, by their GUIDs. All of it is for the eyes
 * and the ears of this player: nothing is sent to the server, and nothing is written in the chat.
 *
 * `bubble`, `gesture`, `emote`, `play` and `kit` can each answer EXT_REFUSED_ARGUMENT, _SCRIPT, _MOMENT, _NO_UNIT and _PLAYER, in this
 * order, before the others the text of each names in its order. They are for the extension's own code: from a function a script of an
 * addon called they answer EXT_REFUSED_SCRIPT. What an addon chose is not to be kept and acted on later either: the client cannot
 * see that.
 *
 * What a unit was asked to play is over with its end, or with the next thing it does: it goes, fights, casts, is hit, dies, changes its
 * look, plays an emote of the server. Nothing of it is held back, whatever plays. It is not put back after. `playing` tells. When a unit
 * leaves the view all of this goes with it, and nobody is told. A blow or an animation of a cast that plays when the unit starts to go
 * moves to its torso, and is over with its end there.
 *
 * Some have a sequel the client plays by itself at their end: who sat down sits and gets up again, who cast a line fishes, who dances
 * dances on. It is part of what was asked for: `playing` answers the number that was asked for, `give_back` ends it by that one.
 *
 * The character of the player goes on obeying it: a step ends the animation. Its weapons stay in its hands or on its back, where the
 * server knows them to be; those of another unit go where the animation has them.
 */

/* `type` of bubble: the colour of its text. EXT_BUBBLE_PARTY follows the setting for the bubbles of the party, the others the one for all. */
enum {
    EXT_BUBBLE_SAY = 1,
    EXT_BUBBLE_YELL = 2,
    EXT_BUBBLE_PARTY = 3,
    EXT_BUBBLE_MONSTER_SAY = 4,
    EXT_BUBBLE_MONSTER_YELL = 5
};

/* `kind` of gesture. */
enum {
    EXT_GESTURE_TALK = 1,
    EXT_GESTURE_QUESTION = 2,
    EXT_GESTURE_EXCLAMATION = 3,
    EXT_GESTURE_SHOUT = 4
};

/* A `text` of bubble is shorter than this, in bytes, without its ending zero. */
#define EXT_BUBBLE_BYTES 3000u
/* The most units that play an animation of `play` at once. */
#define EXT_PLAYS_MOST 64u
/* The most calls of `kit` in a second: for one unit, for all. */
#define EXT_KITS_OF_UNIT 4u
#define EXT_KITS_OF_ALL 32u

typedef struct ext_speaker_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * The bubble of the chat over its head, in the place of the one it has, for as long as the number of its words asks. `text`: UTF-8,
     * copied, with the codes of the chat for colours. It is allowed in combat. A name plate that comes takes it away.
     *
     * SETTING: the player has them off. FAR: beyond the distance the player has them shown at, 25 yards unless changed. NAME_PLATE.
     * DEAD. NOT_LOADED: the unit is not placed in the world yet.
     */
    int (*bubble)(uint64_t unit, uint32_t type, const char* text);

    /* The emote the chat plays with a line: `emote` of its row. STATE, then what `emote` answers. */
    int (*gesture)(uint64_t unit, uint32_t kind);

    /*
     * A row of Emotes: its animation, as `play` has it, and what a newer row shows with it.
     *
     * UNKNOWN: no such row, or the model has neither its animation nor another in its place. NOT_LOADED. DEAD. COMBAT: the unit fights.
     * BUSY: it casts or channels, takes off or lands, is knocked down, goes between the ground and the air, does something with its
     * whole body, sits where the seat moves it, is on a mount and the animation is not one of the upper body. PLAYING. ARGUMENT for a row
     * whose animation is a death.
     */
    int (*emote)(uint64_t unit, uint32_t emote);

    /*
     * An animation by its number, a row of AnimationData. The client plays it on the body or, while the unit goes, on the torso where
     * the animation is one for it; takes the form for the weapon and the one an aura has the unit play instead; and chooses what comes
     * after it at its end, as after an emote. One that has no end, or whose sequel has none, as a dance, a fall, a jump or who bends down
     * to loot, is played until `give_back` or the next thing the unit does. What `emote`, `gesture` or `play` started before is never a
     * reason for BUSY: the last one asked wins.
     *
     * The numbers of 3.3.5, to 505, go to the one the row names when the model lacks them, and are UNKNOWN when nothing but standing is
     * left. A later number is UNKNOWN when the model lacks it.
     *
     * The answers of `emote`, and FULL: EXT_PLAYS_MOST units play one. An animation of death is ARGUMENT.
     *
     * When the interface goes, for a reload or a logout, and when the DLL goes, the units that still play one do again what they would.
     * So does the character of the player with an emote or a gesture; those of other units go on.
     */
    int (*play)(uint64_t unit, uint32_t animation);

    /*
     * Ends `animation` if the unit plays it now, whatever started it: the unit does what it would do without it. Compares numbers only,
     * those of `playing`: an emote the server asked for with this animation ends too. Not refused to scripts.
     *
     * ARGUMENT: an animation of death. MOMENT. NO_UNIT. PLAYER. NOT_LOADED. OTHER: it plays another one, or one of a cast, of a take
     * off or a landing, of a fall under a blow, which are not cut.
     */
    int (*give_back)(uint64_t unit, uint32_t animation);

    /*
     * What the unit does, with its torso when that does something else than its legs: the number that was asked for, not the form the
     * model plays for it. Of any unit, other players too. Not refused to scripts.
     *
     * ARGUMENT: null. MOMENT. NO_UNIT. NOT_LOADED.
     */
    int (*playing)(uint64_t unit, uint32_t* animation);

    /*
     * A row of the SpellVisualKit of 3.3.5, once: its models, its sound, its shake. Its own animation is left out: the unit goes on with
     * what it plays. So are the four of its procedures that only the end of a spell takes off again: a colour of the unit (1), a unit that
     * stands still as a picture (11), one that is seen through (14), a thing in its hand (17). `flags` is 0.
     *
     * UNKNOWN. DEAD. COMBAT: the unit or the character of the player fights. FULL: EXT_KITS_OF_UNIT or EXT_KITS_OF_ALL in the last
     * second. ARGUMENT for a row whose animation is a death: a unit that wears one lies down.
     */
    int (*kit)(uint64_t unit, uint32_t kit, uint32_t flags);
} ext_speaker_api;

/* ---- "models", version 1: models of the DLL in the world, on a unit or free in the air. */

/*
 * A model is shown by its creature display. It belongs to a unit, creature or player, any the client has, by its GUID, or to none.
 * It is SEATED on an attachment of its unit and follows it by itself, or it is FREE and stands where `place` says.
 *
 * It is only something to see: it is never a target, has no selection circle, no name, no tooltip and no collision, makes no sound, and
 * the server knows nothing of it. It casts a shadow where the client draws those of models, and is seen in the water that reflects units.
 *
 * What belongs to a unit is seen as the unit is: with its opacity, as when it fades or is stealthed, times that of `set_opacity`; not at
 * all while the body of the unit is not shown to this player. It is also drawn larger or smaller with the unit. One of no unit is
 * seen as `set_opacity` says.
 *
 * A model goes, and its number is good for nothing from then on, when it is removed, when its unit leaves the view of the client, with
 * the world and with the DLL. A number is never given twice. When a unit changes its body, by a shape, a mount or another look, its
 * models stay with their numbers.
 *
 * The functions belong to the main thread. A model whose files are not read yet takes `seat`, `place`, `animate` and `set_opacity` all
 * the same, and shows the last of each once it is ready.
 *
 * They can each answer EXT_REFUSED_ARGUMENT, then EXT_REFUSED_MOMENT, before the others the text of each names; `remove` and `set_frame`
 * work at any moment. 1 is done, 0 is not served. EXT_REFUSED_UNKNOWN for a number that is no model, or no longer.
 */

/* The most models at once, of all units and of none, and the most of one unit. They are for the whole DLL, whatever it does for whom. */
#define EXT_MODELS_MOST 64u
#define EXT_MODELS_OF_UNIT 4u

/* The smallest and the largest `scale`, and the farthest a coordinate may be from 0. */
#define EXT_MODEL_SMALLEST 0.01f
#define EXT_MODEL_LARGEST 100.0f
#define EXT_MODEL_FARTHEST 100000.0f

/*
 * A place in the world: a yard is 1, z is up. Turned by `yaw`, to its left from the x axis, then `pitch`, its front down, then `roll`,
 * its left side up, in radians, as on a stage. `point` writes what `place` reads: a model placed where its seat is does not move.
 */
typedef struct ext_model_place {
    uint32_t struct_size;
    float x, y, z;
    float yaw, pitch, roll;
    uint32_t reserved; /* 0 */
} ext_model_place;

/* ext_model_animation.flags */
#define EXT_MODEL_BLEND 1u /* it goes over from the pose of before, in the time its file says, instead of jumping */
#define EXT_MODEL_ONCE 2u  /* one that loops plays once too. What has ended stays in its last pose until the next `animate` */

typedef struct ext_model_animation {
    uint32_t struct_size;
    uint32_t animation; /* AnimationData */
    int32_t variation;  /* from 0; -1 for any */
    float speed;        /* 1 as in the file; 0.01 to 100 */
    uint32_t flags;
    uint32_t reserved;  /* 0 */
} ext_model_animation;

/* ext_model_state.what */
#define EXT_MODEL_LOADING 1u
#define EXT_MODEL_READY 2u
#define EXT_MODEL_NEVER 3u   /* its file is not there or cannot be read. It counts until it is removed */

/* ext_model_state.flags */
#define EXT_MODEL_SEATED 1u  /* the last of `seat` and `place` was `seat` */
#define EXT_MODEL_NO_SEAT 2u /* seated on a point the body of the unit does not have now: it is not shown */
#define EXT_MODEL_ENDED 4u   /* the animation of the last `animate` is over */
#define EXT_MODEL_DRAWN 8u   /* it was drawn in the last picture */

typedef struct ext_model_state {
    uint32_t struct_size;
    uint32_t what;
    uint32_t flags;
    uint32_t animation; /* of the last `animate`, 0 before the first */
} ext_model_state;

/* What a unit is this frame, for whoever makes the way of a model around it. */
typedef struct ext_model_unit {
    uint32_t struct_size;
    float x, y, z;  /* its feet, as it is drawn: on its mount, its seat and its transport */
    float yaw;
    float height;   /* of its body as it is drawn, in yards; 0 while its model loads */
    float scale;    /* what the client multiplies the `scale` of its models by */
    float opacity;  /* 0 to 1 as it is drawn; 0 while its body is not shown */
} ext_model_unit;

typedef struct ext_models_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * A model for this unit, or for none with 0. It is not drawn before the first `seat` or `place`. `flags` is 0. `model` gets its
     * number, never 0, and 0 with a refusal. The display gives it the colours, the clothes and the opacity it has in the world, not the
     * size: that is `scale`, times that of the unit.
     *
     * UNKNOWN: no such display, or one without a model. NO_UNIT. FULL.
     */
    int (*add)(uint64_t unit, uint32_t display, float scale, uint32_t flags, uint64_t* model);

    int (*remove)(uint64_t model);

    /*
     * On an attachment of its unit from now on, by its number (1 is the right hand), `x`, `y`, `z` away from it along its own axes, times
     * the scale of the unit, and turned as it is. On a point the body lacks it is seated and not drawn, until there is a body that has it:
     * see `state`.
     *
     * NO_UNIT: the model belongs to none.
     */
    int (*seat)(uint64_t model, uint32_t attachment, float x, float y, float z);

    /*
     * Free from now on, and there. What moves is placed at each call of `set_frame`; the client moves nothing by itself, a transport
     * leaves it behind. One that leaps more than 3 yards from one picture to the next, into the view, may be missing from the first.
     */
    int (*place)(uint64_t model, const ext_model_place* place);

    /* Times the opacity of the unit. 0 to 1; 1 from the start. */
    int (*set_opacity)(uint64_t model, float opacity);

    /*
     * Plays an animation from its start. One the model lacks becomes the one the client falls back to, as in the world: ask `length`
     * before. It ends, and `state` says so, when its file does not mark it as a loop, or with EXT_MODEL_ONCE.
     */
    int (*animate)(uint64_t model, const ext_model_animation* what);

    /*
     * How long this animation of the model is, in ms at a speed of 1; `variation` -1 as 0.
     *
     * NOT_LOADED: ask again. MISSING: the model does not have it, and nothing is given in its place.
     */
    int (*length)(uint64_t model, uint32_t animation, int32_t variation, uint32_t* ms);

    int (*state)(uint64_t model, ext_model_state* out);

    /*
     * Where an attachment of a unit is in this frame, for units that have no model of the DLL too. Exact inside the function of
     * `set_frame`; elsewhere it is that of the last picture.
     *
     * NO_UNIT. NOT_LOADED: its body is not read. MISSING: its body has no such point. UNSEEN: the unit is not in this picture, and the
     * client does not work out its pose.
     */
    int (*point)(uint64_t unit, uint32_t attachment, ext_model_place* out);

    /* The unit itself, seen or not. NO_UNIT. */
    int (*unit)(uint64_t unit, ext_model_unit* out);

    /*
     * `fn` is called once for each picture of the world, when units, mounts and seats are where they are drawn and before anything is:
     * what it says is in that picture, never one late. It may call all of this table and read the components; what `add` gives is drawn
     * from the next picture on. It must return, and it is in the way of every picture: do what the models need and no more. It is not
     * called while no world is drawn.
     *
     * One function; null for none.
     */
    int (*set_frame)(void (*fn)(void* user), void* user);
} ext_models_api;

/* ---- "tables", version 1: the newer tables (.db2). The client asks for them by name, an extension gives their rows. */

/*
 * The client reads no .db2 itself: it does not know where such a file is, how it is made, nor what it says. It has a list of
 * tables it can use, each with the fields it wants and where it keeps them in a row of its own. Without a giver there are no
 * newer rows, and the client is the one of the 3.3.5 files.
 *
 * A table is given in two steps:
 *   open  finds it, checks that it has every field that is wanted, and says how many rows it gives and how many bytes of texts;
 *   fill  writes them, all in one call, into memory the client made for them.
 *
 * When: the client asks once, when it reads all its tables, after EXT_HOST_STAGE_ENGINE and before the function of set_giver of
 * "rows". It asks on several threads at once, the main one among them, each table on one thread, its `fill` on the thread of its
 * `open`: neither may count on another table that is being given, but the one that ext_wanted_table::needs names, which is always
 * filled before. The table "files" answers on all of them, and its `read` waits for a file that a server has still to send. Read each
 * file once, and keep nothing nobody asked for: the player waits.
 *
 * Tables whose rows lead to each other count together, for a newer row beside a 3.3.5 one of another table says the wrong thing. So a
 * table that is not given, for any reason, use_newer of "rows" among them, takes with it those that need it, and those that would be
 * drawn wrong without it: the client lets go what it was given of them, and says in one line what was missing. Where the rest is right
 * without it, only the parts that name its rows are left out: a spell without its beam or its sound is still the newer one. After a
 * fault that keeps you from going on, answer EXT_TABLE_NONE for all that is still to come: what was given stays, by whole groups.
 *
 * What the rows are is for the giver to say, with these rules:
 * - each number of a row once. When it is there twice the first one counts, and of two files that of the language of the client
 *   comes before the one without a language, which adds the rows the other does not have;
 * - a row whose bytes cannot be read, in a part of a file under a key, is left out. Files have such rows as a rule: no need to say it;
 * - the rows stay in the order of their files.
 */

/* ext_table_field::kind */
#define EXT_FIELD_NUMBER 1u /* a whole number without sign */
#define EXT_FIELD_SIGNED 2u /* a whole number with a sign, which is that of the width the file gives the field */
#define EXT_FIELD_FLOAT 3u  /* 32 bits; `size` is 4 */
#define EXT_FIELD_TEXT 4u   /* a const char*; `size` is 8 */

/*
 * One field of a table, and where the client keeps it.
 *
 * `name` is the one of the public definitions of these tables (WoWDBDefs), letter for letter: "StartEvent". The number of the row, in
 * the row of the file or beside it, has its name there, "ID" in most tables and "FileDataID" in a few, and so has the field that ties a
 * row to its parent. The number of the row is the first field of every table.
 *
 * `count` is how many elements the field has, 1 when it is no array. A field of 64 bits is asked for as two numbers of 4 bytes for
 * each element, the low one first.
 *
 * A number is read with the width its layout gives the field, whatever lies in the bits above, and with the sign that is asked for,
 * whatever the definitions say of it. One that has no room in `size` bytes becomes the nearest that has.
 *
 * A field that is not there, that has another count, or that is of another kind, text, float or whole number, is a reason to
 * refuse the table. Never a 0 in its place.
 */
typedef struct ext_table_field {
    const char* name;
    uint32_t place; /* of its first element, in bytes from the start of the row. The others follow, `size` bytes apart */
    uint32_t count;
    uint32_t kind; /* EXT_FIELD_ */
    uint32_t size; /* of one element, in bytes: 1, 2 or 4 for a whole number */
} ext_table_field;

/* A table the client can use. It stays where it is until the client closes, and so does all it points to. */
typedef struct ext_wanted_table {
    uint32_t struct_size;
    uint32_t row_size;      /* from one row to the next */
    const char* name;       /* of its file, without folder and ending: "SpellVisualEvent". Each once in the list */
    const char* stands_for; /* the 3.3.5 table (.dbc) whose rows these stand in the place of; null when that client has none */
    const char* needs;      /* another table of the list, asked for and filled before this one, which is not asked for when it has no row.
                             * Null for none */
    const ext_table_field* fields;
    uint32_t field_count;
    uint32_t place; /* in the list */
} ext_wanted_table;

/* What `open` and `fill` answer. */
#define EXT_TABLE_NONE 0    /* there is no such table: nothing is told */
#define EXT_TABLE_GIVEN 1
#define EXT_TABLE_REFUSED 2 /* it is there and cannot be given: `note` says why */

#define EXT_TABLE_NOTE_SIZE 256u /* the ending zero counted */

/*
 * What `open` says of a table. The client sets struct_size and the rest to 0 before the call, and gives `fill` what it said. A table
 * of more than 256 MB of rows, or of texts, is refused.
 */
typedef struct ext_table_answer {
    uint32_t struct_size;
    uint32_t rows;
    uint64_t text_size; /* the bytes of all the texts at most, their ending zeros counted; 0 without any */
    void* held;         /* yours: what `fill` needs to find the table again */
    /*
     * One line of UTF-8 for the console of the client and for Logs\Extensions.log, where the name of the table comes before it. Of a
     * table that is refused, why; of one that is given, what the player should know, as rows that are wrong and left out. Empty: nothing to say.
     * `fill` may change it, and nothing else.
     */
    char note[EXT_TABLE_NOTE_SIZE];
} ext_table_answer;

/* One of EXT_TABLE_. Several threads at once. It must not raise, nor call a function of a table but those any thread may call. */
typedef int (*ext_table_open)(void* user, const ext_wanted_table* wanted, ext_table_answer* answer);

/*
 * Called once after each `open` that answered EXT_TABLE_GIVEN, without rows too, on the same thread and right after it: let go
 * there of what `held` keeps.
 *
 * `rows` is answer->rows times row_size bytes, aligned as a pointer is. Every row holds its defaults already: write the fields that
 * are wanted and nothing else. `texts` is answer->text_size bytes of 0, and stays where it is until the client closes: a field of
 * text is the address of its first letter in there, and each text ends with a zero in there. An empty one may be left as it is. Texts
 * may share their bytes: whole blocks of a file may be copied, and what is left over stays 0.
 *
 * Null `rows`: there are none to write, or the client does not want them any more, for want of memory or because they are too many.
 * Only let go of what is held. The client counts on nothing of that call: a table with rows that gets null ones is refused, whatever
 * is answered.
 *
 * EXT_TABLE_GIVEN, or EXT_TABLE_REFUSED: then nothing of what was written counts. So it is for a text outside `texts`.
 */
typedef int (*ext_table_fill)(void* user, const ext_wanted_table* wanted, ext_table_answer* answer, void* rows, char* texts);

typedef struct ext_tables_api {
    uint32_t struct_size;
    uint32_t version;

    /*
     * The table at a place of the list, from 0; null past the last. The list is the same from ext_host_start on. One of a later client
     * may have more tables, and more fields in one. Any thread.
     */
    const ext_wanted_table* (*wanted)(uint32_t place);

    /*
     * Who gives the tables: one for all of them; null for both functions takes it back. From ext_host_start on, EXT_HOST_STAGE_ARCHIVES
     * and EXT_HOST_STAGE_ENGINE included. 1; 0 for one function without the other, and once the client has begun to read its tables.
     * Main thread. A table `use_newer` of "rows" said no to is not asked for.
     *
     * The client asks for all of them in one go, and never again. Its main thread does nothing else before every other thread has come
     * back from its last `open` or `fill`, whatever they answered: from the function of set_giver of "rows" on, and in all that is called
     * later on the main thread, none of them is in your functions. A client that ends on an error of its own promises nothing.
     */
    int (*set_giver)(ext_table_open open, ext_table_fill fill, void* user);

    /*
     * The rows the client holds of a table that was given, one after another, row_size bytes each, as the list describes them: no need
     * for a second copy. Read only, and there until the client closes. It may hold fewer than it was given, only those it uses: of the
     * points of curves those of the curves it plays, of the additions to the sounds those with a delay, and none of a table it has made
     * its own lists of, as the choices of the creatures.
     *
     * Null, and 0 in `count`, for a table without newer rows, for what is no table of the list, before the client has read all its
     * tables, and once it closes. `count` may be null. Any thread, without a lock.
     *
     * So it is null in `open` and in `fill` for every table, the one `needs` names among them, though that one is filled: keep yourself
     * what you need of its rows to give the next one.
     */
    const void* (*rows)(const ext_wanted_table* table, uint32_t* count);

    /* The row of a number among these; null when none has it, and whenever `rows` is. Any thread, without a lock. */
    const void* (*row)(const ext_wanted_table* table, int32_t id);
} ext_tables_api;

/* ---- Sizes, x64. A packing option of your compiler that changes one of them stops the build here. */

#define EXT_TABLE_SIZE_IS(type, size) typedef char type##_size_is_##size[sizeof(type) == (size) ? 1 : -1]
#define EXT_TABLE_PLACE_IS(type, member, place) typedef char type##_##member##_is_at_##place[offsetof(type, member) == (place) ? 1 : -1]

EXT_TABLE_SIZE_IS(ext_lua_api, 224);
EXT_TABLE_SIZE_IS(ext_interface_api, 88);
EXT_TABLE_PLACE_IS(ext_interface_api, load_files, 56);
EXT_TABLE_PLACE_IS(ext_interface_api, set_login_tooltip, 64);
EXT_TABLE_PLACE_IS(ext_interface_api, set_login_closing, 72);
EXT_TABLE_PLACE_IS(ext_interface_api, shares_addon_tables, 80);
EXT_TABLE_SIZE_IS(ext_net_api, 48);
EXT_TABLE_SIZE_IS(ext_files_api, 72);
EXT_TABLE_PLACE_IS(ext_files_api, list, 40);
EXT_TABLE_PLACE_IS(ext_files_api, number, 48);
EXT_TABLE_SIZE_IS(ext_model_outfit, 84);
EXT_TABLE_PLACE_IS(ext_model_outfit, items, 40);
EXT_TABLE_SIZE_IS(ext_widgets_api, 216);
EXT_TABLE_PLACE_IS(ext_widgets_api, mouse_focus, 104);
EXT_TABLE_PLACE_IS(ext_widgets_api, tooltip_line, 112);
EXT_TABLE_PLACE_IS(ext_widgets_api, set_tooltip_sized, 120);
EXT_TABLE_PLACE_IS(ext_widgets_api, set_ended, 128);
EXT_TABLE_PLACE_IS(ext_widgets_api, set_model_display, 136);
EXT_TABLE_PLACE_IS(ext_widgets_api, set_model_outfit, 144);
EXT_TABLE_PLACE_IS(ext_widgets_api, set_model_animation, 152);
EXT_TABLE_PLACE_IS(ext_widgets_api, set_model_ready, 160);
EXT_TABLE_PLACE_IS(ext_widgets_api, keep_model, 168);
EXT_TABLE_PLACE_IS(ext_widgets_api, set_mouse_button, 176);
EXT_TABLE_PLACE_IS(ext_widgets_api, thumb_held, 184);
EXT_TABLE_PLACE_IS(ext_widgets_api, declare_script, 192);
EXT_TABLE_PLACE_IS(ext_widgets_api, run_script, 200);
EXT_TABLE_PLACE_IS(ext_widgets_api, set_mouse, 208);
EXT_TABLE_SIZE_IS(ext_method, 24);
EXT_TABLE_SIZE_IS(ext_objects_api, 64);
EXT_TABLE_SIZE_IS(ext_xml_api, 184);
EXT_TABLE_PLACE_IS(ext_xml_api, load_template, 144);
EXT_TABLE_PLACE_IS(ext_xml_api, level_taint, 152);
EXT_TABLE_PLACE_IS(ext_xml_api, run_with, 160);
EXT_TABLE_PLACE_IS(ext_xml_api, set_done, 168);
EXT_TABLE_PLACE_IS(ext_xml_api, moments, 176);
EXT_TABLE_SIZE_IS(ext_progress_desc, 40);
EXT_TABLE_SIZE_IS(ext_progress_api, 40);
EXT_TABLE_SIZE_IS(ext_shaders_info, 32);
EXT_TABLE_SIZE_IS(ext_shaders_api, 40);
EXT_TABLE_SIZE_IS(ext_look_choice, 8);
EXT_TABLE_SIZE_IS(ext_look_state, 40);
EXT_TABLE_PLACE_IS(ext_look_state, class_id, 28);
EXT_TABLE_SIZE_IS(ext_looks_api, 64);
EXT_TABLE_PLACE_IS(ext_looks_api, set_shown, 48);
EXT_TABLE_PLACE_IS(ext_looks_api, hide_worn, 56);
EXT_TABLE_SIZE_IS(ext_rows_table, 24);
EXT_TABLE_PLACE_IS(ext_rows_table, newer, 20);
EXT_TABLE_SIZE_IS(ext_spell_effect, 112);
EXT_TABLE_PLACE_IS(ext_spell_effect, target_a, 40);
EXT_TABLE_PLACE_IS(ext_spell_effect, class_mask, 96);
EXT_TABLE_SIZE_IS(ext_spell_cost, 40);
EXT_TABLE_PLACE_IS(ext_spell_cost, required_aura, 28);
EXT_TABLE_SIZE_IS(ext_spell_visual, 32);
EXT_TABLE_PLACE_IS(ext_spell_visual, caster_player_condition, 16);
EXT_TABLE_SIZE_IS(ext_spell, 536);
EXT_TABLE_PLACE_IS(ext_spell, effects, 40);
EXT_TABLE_PLACE_IS(ext_spell, power_cost_percent, 216);
EXT_TABLE_PLACE_IS(ext_spell, description_variables, 492);
EXT_TABLE_PLACE_IS(ext_spell, costs, 496);
EXT_TABLE_PLACE_IS(ext_spell, visuals, 512);
EXT_TABLE_PLACE_IS(ext_spell, variables_text, 528);
EXT_TABLE_SIZE_IS(ext_rows_api, 104);
EXT_TABLE_PLACE_IS(ext_rows_api, text, 40);
EXT_TABLE_PLACE_IS(ext_rows_api, give_spells, 64);
EXT_TABLE_PLACE_IS(ext_rows_api, set_spell_giver, 72);
EXT_TABLE_PLACE_IS(ext_rows_api, give_spell, 80);
EXT_TABLE_PLACE_IS(ext_rows_api, spell, 88);
EXT_TABLE_PLACE_IS(ext_rows_api, spell_exists, 96);
EXT_TABLE_SIZE_IS(ext_drawing_picture, 48);
EXT_TABLE_PLACE_IS(ext_drawing_picture, left, 8);
EXT_TABLE_PLACE_IS(ext_drawing_picture, margin_left, 24);
EXT_TABLE_PLACE_IS(ext_drawing_picture, scale, 40);
EXT_TABLE_SIZE_IS(ext_drawing_mask, 16);
EXT_TABLE_PLACE_IS(ext_drawing_mask, outside_x, 8);
EXT_TABLE_SIZE_IS(ext_drawing_effect, 48);
EXT_TABLE_PLACE_IS(ext_drawing_effect, grey, 8);
EXT_TABLE_PLACE_IS(ext_drawing_effect, angle_from, 16);
EXT_TABLE_PLACE_IS(ext_drawing_effect, angle_soft, 24);
EXT_TABLE_PLACE_IS(ext_drawing_effect, soft_left, 32);
EXT_TABLE_SIZE_IS(ext_drawing_animation, 72);
EXT_TABLE_PLACE_IS(ext_drawing_animation, target, 8);
EXT_TABLE_PLACE_IS(ext_drawing_animation, from, 16);
EXT_TABLE_PLACE_IS(ext_drawing_animation, to, 32);
EXT_TABLE_PLACE_IS(ext_drawing_animation, origin_x, 48);
EXT_TABLE_PLACE_IS(ext_drawing_animation, flags, 56);
EXT_TABLE_PLACE_IS(ext_drawing_animation, columns, 60);
EXT_TABLE_SIZE_IS(ext_drawing_text, 24);
EXT_TABLE_PLACE_IS(ext_drawing_text, max_lines, 4);
EXT_TABLE_PLACE_IS(ext_drawing_text, scale, 8);
EXT_TABLE_PLACE_IS(ext_drawing_text, fade_start, 12);
EXT_TABLE_PLACE_IS(ext_drawing_text, fade_length, 16);
EXT_TABLE_PLACE_IS(ext_drawing_text, flags, 20);
EXT_TABLE_SIZE_IS(ext_drawing_api, 136);
EXT_TABLE_PLACE_IS(ext_drawing_api, can, 8);
EXT_TABLE_PLACE_IS(ext_drawing_api, set_clip, 16);
EXT_TABLE_PLACE_IS(ext_drawing_api, set_level, 24);
EXT_TABLE_PLACE_IS(ext_drawing_api, set_sub_level, 32);
EXT_TABLE_PLACE_IS(ext_drawing_api, set_picture, 40);
EXT_TABLE_PLACE_IS(ext_drawing_api, set_turn, 48);
EXT_TABLE_PLACE_IS(ext_drawing_api, set_masks, 56);
EXT_TABLE_PLACE_IS(ext_drawing_api, set_effect, 64);
EXT_TABLE_PLACE_IS(ext_drawing_api, set_own_drawing, 72);
EXT_TABLE_PLACE_IS(ext_drawing_api, set_animation, 80);
EXT_TABLE_PLACE_IS(ext_drawing_api, set_group_end, 88);
EXT_TABLE_PLACE_IS(ext_drawing_api, set_text, 96);
EXT_TABLE_PLACE_IS(ext_drawing_api, set_look, 104);
EXT_TABLE_PLACE_IS(ext_drawing_api, set_scale, 112);
EXT_TABLE_PLACE_IS(ext_drawing_api, play_from, 120);
EXT_TABLE_PLACE_IS(ext_drawing_api, set_corners, 128);
EXT_TABLE_SIZE_IS(ext_character, 56);
EXT_TABLE_PLACE_IS(ext_character, guid, 8);
EXT_TABLE_PLACE_IS(ext_character, name, 16);
EXT_TABLE_PLACE_IS(ext_character, zone, 24);
EXT_TABLE_PLACE_IS(ext_character, flags, 32);
EXT_TABLE_PLACE_IS(ext_character, race, 40);
EXT_TABLE_PLACE_IS(ext_character, first_login, 44);
EXT_TABLE_PLACE_IS(ext_character, look, 45);
EXT_TABLE_PLACE_IS(ext_character, reserved, 50);
EXT_TABLE_SIZE_IS(ext_character_list, 48);
EXT_TABLE_PLACE_IS(ext_character_list, characters, 8);
EXT_TABLE_PLACE_IS(ext_character_list, count, 16);
EXT_TABLE_PLACE_IS(ext_character_list, code, 24);
EXT_TABLE_PLACE_IS(ext_character_list, region, 28);
EXT_TABLE_PLACE_IS(ext_character_list, account, 40);
EXT_TABLE_SIZE_IS(ext_character_answer, 32);
EXT_TABLE_PLACE_IS(ext_character_answer, guid, 8);
EXT_TABLE_PLACE_IS(ext_character_answer, token, 16);
EXT_TABLE_PLACE_IS(ext_character_answer, code, 24);
EXT_TABLE_PLACE_IS(ext_character_answer, result, 28);
EXT_TABLE_SIZE_IS(ext_characters_api, 64);
EXT_TABLE_PLACE_IS(ext_characters_api, set_list, 8);
EXT_TABLE_PLACE_IS(ext_characters_api, set_order, 16);
EXT_TABLE_PLACE_IS(ext_characters_api, set_limit, 24);
EXT_TABLE_PLACE_IS(ext_characters_api, set_answer, 32);
EXT_TABLE_PLACE_IS(ext_characters_api, set_creation_look, 40);
EXT_TABLE_PLACE_IS(ext_characters_api, check_name, 48);
EXT_TABLE_PLACE_IS(ext_characters_api, end_connection, 56);
EXT_TABLE_SIZE_IS(ext_variables_api, 48);
EXT_TABLE_PLACE_IS(ext_variables_api, declare, 8);
EXT_TABLE_PLACE_IS(ext_variables_api, get, 16);
EXT_TABLE_PLACE_IS(ext_variables_api, set, 24);
EXT_TABLE_PLACE_IS(ext_variables_api, set_changed, 32);
EXT_TABLE_PLACE_IS(ext_variables_api, set_any_changed, 40);
EXT_TABLE_SIZE_IS(ext_spell_charges, 40);
EXT_TABLE_PLACE_IS(ext_spell_charges, left, 8);
EXT_TABLE_PLACE_IS(ext_spell_charges, start, 16);
EXT_TABLE_PLACE_IS(ext_spell_charges, spells, 24);
EXT_TABLE_PLACE_IS(ext_spell_charges, spell_count, 32);
EXT_TABLE_SIZE_IS(ext_spells_api, 80);
EXT_TABLE_PLACE_IS(ext_spells_api, description, 8);
EXT_TABLE_PLACE_IS(ext_spells_api, set_held_tools, 16);
EXT_TABLE_PLACE_IS(ext_spells_api, set_replacements, 24);
EXT_TABLE_PLACE_IS(ext_spells_api, replacement, 32);
EXT_TABLE_PLACE_IS(ext_spells_api, set_replacements_changed, 40);
EXT_TABLE_PLACE_IS(ext_spells_api, set_attack_policy, 48);
EXT_TABLE_PLACE_IS(ext_spells_api, set_charges, 56);
EXT_TABLE_PLACE_IS(ext_spells_api, charges, 64);
EXT_TABLE_PLACE_IS(ext_spells_api, set_visual_condition, 72);
EXT_TABLE_SIZE_IS(ext_amount_factors, 40);
EXT_TABLE_PLACE_IS(ext_amount_factors, factors, 8);
EXT_TABLE_PLACE_IS(ext_amount_factors, count, 16);
EXT_TABLE_PLACE_IS(ext_amount_factors, thousands, 24);
EXT_TABLE_PLACE_IS(ext_amount_factors, decimal, 32);
EXT_TABLE_SIZE_IS(ext_effect_points, 48);
EXT_TABLE_PLACE_IS(ext_effect_points, slot, 28);
EXT_TABLE_PLACE_IS(ext_effect_points, unit, 32);
EXT_TABLE_PLACE_IS(ext_effect_points, lowest, 40);
EXT_TABLE_SIZE_IS(ext_amounts_api, 40);
EXT_TABLE_PLACE_IS(ext_amounts_api, set_factors, 8);
EXT_TABLE_PLACE_IS(ext_amounts_api, set_enchantment_text, 16);
EXT_TABLE_PLACE_IS(ext_amounts_api, set_effect_points, 24);
EXT_TABLE_PLACE_IS(ext_amounts_api, aura_effects, 32);
EXT_TABLE_SIZE_IS(ext_items_api, 32);
EXT_TABLE_PLACE_IS(ext_items_api, set_answer, 8);
EXT_TABLE_PLACE_IS(ext_items_api, set_volatile, 16);
EXT_TABLE_PLACE_IS(ext_items_api, set_name_line, 24);
EXT_TABLE_SIZE_IS(ext_sound, 32);
EXT_TABLE_PLACE_IS(ext_sound, file, 8);
EXT_TABLE_PLACE_IS(ext_sound, channel, 16);
EXT_TABLE_PLACE_IS(ext_sound, volume, 24);
EXT_TABLE_SIZE_IS(ext_sound_api, 48);
EXT_TABLE_PLACE_IS(ext_sound_api, play, 8);
EXT_TABLE_PLACE_IS(ext_sound_api, stop, 16);
EXT_TABLE_PLACE_IS(ext_sound_api, playing, 24);
EXT_TABLE_PLACE_IS(ext_sound_api, set_volume, 32);
EXT_TABLE_PLACE_IS(ext_sound_api, set_ended, 40);
EXT_TABLE_SIZE_IS(ext_stage_camera, 44);
EXT_TABLE_PLACE_IS(ext_stage_camera, target_x, 16);
EXT_TABLE_PLACE_IS(ext_stage_camera, roll, 28);
EXT_TABLE_SIZE_IS(ext_stage_model, 32);
EXT_TABLE_PLACE_IS(ext_stage_model, file, 8);
EXT_TABLE_PLACE_IS(ext_stage_model, outfit, 16);
EXT_TABLE_PLACE_IS(ext_stage_model, display, 24);
EXT_TABLE_SIZE_IS(ext_stage_place, 56);
EXT_TABLE_PLACE_IS(ext_stage_place, parent, 8);
EXT_TABLE_PLACE_IS(ext_stage_place, point, 16);
EXT_TABLE_PLACE_IS(ext_stage_place, yaw, 32);
EXT_TABLE_PLACE_IS(ext_stage_place, scale, 44);
EXT_TABLE_PLACE_IS(ext_stage_place, alpha, 48);
EXT_TABLE_SIZE_IS(ext_stage_animation, 28);
EXT_TABLE_PLACE_IS(ext_stage_animation, start, 16);
EXT_TABLE_PLACE_IS(ext_stage_animation, flags, 24);
EXT_TABLE_SIZE_IS(ext_stage_point, 44);
EXT_TABLE_PLACE_IS(ext_stage_point, forward_x, 16);
EXT_TABLE_PLACE_IS(ext_stage_point, up_x, 28);
EXT_TABLE_PLACE_IS(ext_stage_point, scale, 40);
EXT_TABLE_SIZE_IS(ext_stage_weapon, 8);
EXT_TABLE_PLACE_IS(ext_stage_weapon, inventory_type, 4);
EXT_TABLE_SIZE_IS(ext_stage_clothes, 72);
EXT_TABLE_PLACE_IS(ext_stage_clothes, items, 4);
EXT_TABLE_PLACE_IS(ext_stage_clothes, weapons, 48);
EXT_TABLE_SIZE_IS(ext_stages_api, 128);
EXT_TABLE_PLACE_IS(ext_stages_api, open, 8);
EXT_TABLE_PLACE_IS(ext_stages_api, close, 16);
EXT_TABLE_PLACE_IS(ext_stages_api, set_camera, 24);
EXT_TABLE_PLACE_IS(ext_stages_api, add, 32);
EXT_TABLE_PLACE_IS(ext_stages_api, place, 40);
EXT_TABLE_PLACE_IS(ext_stages_api, animate, 48);
EXT_TABLE_PLACE_IS(ext_stages_api, remove, 56);
EXT_TABLE_PLACE_IS(ext_stages_api, set_told, 64);
EXT_TABLE_PLACE_IS(ext_stages_api, camera, 72);
EXT_TABLE_PLACE_IS(ext_stages_api, point, 80);
EXT_TABLE_PLACE_IS(ext_stages_api, sequence, 88);
EXT_TABLE_PLACE_IS(ext_stages_api, has_bone, 96);
EXT_TABLE_PLACE_IS(ext_stages_api, client_model, 104);
EXT_TABLE_PLACE_IS(ext_stages_api, wear, 112);
EXT_TABLE_PLACE_IS(ext_stages_api, set_blur, 120);
EXT_TABLE_SIZE_IS(ext_addon_source, 48);
EXT_TABLE_PLACE_IS(ext_addon_source, owns, 8);
EXT_TABLE_PLACE_IS(ext_addon_source, state, 16);
EXT_TABLE_PLACE_IS(ext_addon_source, loadable, 24);
EXT_TABLE_PLACE_IS(ext_addon_source, load, 32);
EXT_TABLE_PLACE_IS(ext_addon_source, metadata, 40);
EXT_TABLE_SIZE_IS(ext_addons_api, 16);
EXT_TABLE_PLACE_IS(ext_addons_api, set_source, 8);
EXT_TABLE_SIZE_IS(ext_hook_function, 64);
EXT_TABLE_PLACE_IS(ext_hook_function, name, 16);
EXT_TABLE_PLACE_IS(ext_hook_function, line, 40);
EXT_TABLE_PLACE_IS(ext_hook_function, code, 56);
EXT_TABLE_SIZE_IS(ext_hooks_api, 40);
EXT_TABLE_PLACE_IS(ext_hooks_api, attach, 24);
EXT_TABLE_PLACE_IS(ext_hooks_api, detach, 32);
EXT_TABLE_SIZE_IS(ext_speaker_api, 64);
EXT_TABLE_PLACE_IS(ext_speaker_api, bubble, 8);
EXT_TABLE_PLACE_IS(ext_speaker_api, gesture, 16);
EXT_TABLE_PLACE_IS(ext_speaker_api, emote, 24);
EXT_TABLE_PLACE_IS(ext_speaker_api, play, 32);
EXT_TABLE_PLACE_IS(ext_speaker_api, give_back, 40);
EXT_TABLE_PLACE_IS(ext_speaker_api, playing, 48);
EXT_TABLE_PLACE_IS(ext_speaker_api, kit, 56);
EXT_TABLE_SIZE_IS(ext_model_place, 32);
EXT_TABLE_PLACE_IS(ext_model_place, yaw, 16);
EXT_TABLE_SIZE_IS(ext_model_animation, 24);
EXT_TABLE_PLACE_IS(ext_model_animation, speed, 12);
EXT_TABLE_SIZE_IS(ext_model_state, 16);
EXT_TABLE_PLACE_IS(ext_model_state, animation, 12);
EXT_TABLE_SIZE_IS(ext_model_unit, 32);
EXT_TABLE_PLACE_IS(ext_model_unit, opacity, 28);
EXT_TABLE_SIZE_IS(ext_models_api, 96);
EXT_TABLE_PLACE_IS(ext_models_api, add, 8);
EXT_TABLE_PLACE_IS(ext_models_api, remove, 16);
EXT_TABLE_PLACE_IS(ext_models_api, seat, 24);
EXT_TABLE_PLACE_IS(ext_models_api, place, 32);
EXT_TABLE_PLACE_IS(ext_models_api, set_opacity, 40);
EXT_TABLE_PLACE_IS(ext_models_api, animate, 48);
EXT_TABLE_PLACE_IS(ext_models_api, length, 56);
EXT_TABLE_PLACE_IS(ext_models_api, state, 64);
EXT_TABLE_PLACE_IS(ext_models_api, point, 72);
EXT_TABLE_PLACE_IS(ext_models_api, unit, 80);
EXT_TABLE_PLACE_IS(ext_models_api, set_frame, 88);
EXT_TABLE_SIZE_IS(ext_table_field, 24);
EXT_TABLE_PLACE_IS(ext_table_field, kind, 16);
EXT_TABLE_SIZE_IS(ext_wanted_table, 48);
EXT_TABLE_PLACE_IS(ext_wanted_table, needs, 24);
EXT_TABLE_PLACE_IS(ext_wanted_table, field_count, 40);
EXT_TABLE_SIZE_IS(ext_table_answer, 280);
EXT_TABLE_PLACE_IS(ext_table_answer, held, 16);
EXT_TABLE_PLACE_IS(ext_table_answer, note, 24);
EXT_TABLE_SIZE_IS(ext_tables_api, 40);
EXT_TABLE_PLACE_IS(ext_tables_api, set_giver, 16);
EXT_TABLE_PLACE_IS(ext_tables_api, row, 32);

/* The size of a table whose last used function is `member`: test it against struct_size. */
#define EXT_TABLE_NEEDS(type, member) ((uint32_t)(offsetof(type, member) + sizeof(((type*)0)->member)))

#ifdef __cplusplus
}
#endif

#endif
