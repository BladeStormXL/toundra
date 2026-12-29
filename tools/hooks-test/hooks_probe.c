/*
 * The extension host DLL of the test of the table "hooks": hooks of every kind on the real client, each with its check, written with the
 * header HookList makes (client_hooks.h). It says what it saw in the log of a table of its own, "ok ..." or "FAIL ...", and "END" when
 * all is done. Renamed WarcraftXL64.dll beside the program; hooks-check.sh runs it. Never shipped. C99.
 *
 * HOOKS_PROBE in the environment: "times" puts no hook at all and gives the times of the frames; "hot" gives them with a hook that only
 * passes on on the hot functions; "crash" ends the client inside a hook, to read the report; "crash-early" does so at the first frame of
 * the login, which any program of the client reaches.
 */
#include "client_hooks.h"
#include "ext_host_api.h"
#include "ext_tables.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static const ext_api* s_table;
static const ext_lua_api* s_lua;
static const ext_interface_api* s_interface;
static const ext_hooks_api* s_hooks;
static char s_mode[16];
static int s_inGame;
static int s_ready;
static int s_done;
static unsigned s_frames;

static void Say(const char* text) {
    s_table->log(s_table, EXT_LOG_INFO, text);
}

static void Check(int ok, const char* what) {
    char line[240];
    snprintf(line, sizeof(line), "%s %s", ok ? "ok" : "FAIL", what);
    Say(line);
}

/* A hook of the function of client_hooks.h called `word`: its variable `word_next`, its number `word_hook`. */
#define HOOK(word)                                                                                                                         \
    static word##_fn word##_next;                                                                                                          \
    static uint32_t word##_hook
#define ATTACH(word, order, mine) AttachAs("hooks-probe", word##_NAME, word##_SIGNATURE, order, (void (*)(void))(mine), (void (**)(void))(void*)&word##_next, &word##_hook)

static uint32_t AttachAs(const char* who, const char* name, uint64_t signature, int32_t order, void (*mine)(void), void (**next)(void), uint32_t* hook) {
    const uint32_t answer = s_hooks->attach(who, name, signature, order, mine, next, hook);
    char what[200];
    snprintf(what, sizeof(what), "attach %s: %u", name, answer);
    Check(answer == EXT_HOOK_CAN, what);
    return answer;
}

/* ---- 1. Only looks: which tiles of the ground are read. A marked point. */

HOOK(TileLoad);
static unsigned s_tiles;
static char s_firstTile[260];

static void TileLoad(CMapArea* self, const char* fileName) {
    if (!s_tiles++) {
        snprintf(s_firstTile, sizeof(s_firstTile), "%s", fileName);
    }

    TileLoad_next(self, fileName);
}

/* ---- 2. Changes an argument: another picture for a file name. One of three functions of this name. */

HOOK(SetTextureFile);

static int32_t SetTextureFile(CSimpleTexture* self, const char* fileName, int32_t wrapU, int32_t wrapV, uint32_t filter, int32_t mode) {
    if (fileName && !_stricmp(fileName, "Interface\\HooksProbe\\Asked")) {
        fileName = "Interface\\Icons\\INV_Misc_QuestionMark";
    }

    return SetTextureFile_next(self, fileName, wrapU, wrapV, filter, mode);
}

/* ---- 3. Changes a result: the range of a spell, given back through pointers, and a value returned. */

HOOK(SpellRange);

static void SpellRange(Unit caster, const SpellRec* spell, float* minRange, float* maxRange, CGObject_C* target) {
    SpellRange_next(caster, spell, minRange, maxRange, target);

    if (*maxRange > 0.0f) {
        *maxRange += 1000.0f;
    }
}

HOOK(ShownDisplay);
static unsigned s_displays;
static int32_t s_shownItem;

static uint32_t ShownDisplay(VisibleItem_C* self) {
    const uint32_t display = ShownDisplay_next(self);

    if (display) {
        s_displays++;
        s_shownItem = self->m_itemId; /* a field of a structure of the client, at the place the header gives */
    }

    return display;
}

/* ---- 4. Replaces: an addon that is not there is said to be loaded. */

HOOK(IsAddOnLoaded);

static uint8_t IsAddOnLoaded(const char* name) {
    return name && !strcmp(name, "HooksProbeGhost") ? 1 : IsAddOnLoaded_next(name);
}

/* ---- 5. A member function: which frames are to be measured again. */

HOOK(ToResize);
static unsigned s_resizes;
static volatile LONG s_resizing;

static void ToResize(CLayoutFrame* self) {
    s_resizes++;
    InterlockedIncrement(&s_resizing);
    ToResize_next(self);
    InterlockedDecrement(&s_resizing);
}

/* ---- 6. A virtual function with a float: the time given to each frame of the interface, twice as fast for all. */

HOOK(FrameUpdate);
static unsigned s_updates;
static float s_elapsed;
static float s_speed = 1.0f;

static void FrameUpdate(CSimpleFrame* self, float elapsed) {
    s_updates++;
    s_elapsed = elapsed;
    FrameUpdate_next(self, elapsed * s_speed);
}

/* ---- 7. A structure given back by value: the player is a thousand yards away, every other time it is asked. */

HOOK(ObjectPosition);
static int s_away;
static unsigned s_positions;

static C3Vector ObjectPosition(const CGObject_C* self) {
    C3Vector position = ObjectPosition_next(self);

    if (s_away && s_positions++ % 2) {
        position.x += 1000.0f;
    }

    return position;
}

/* ---- 8. The middle of a function: the name of the file of a group of a building, made in the middle of its reading, is a function. */

HOOK(GroupFileName);
static unsigned s_groups;
static char s_firstGroup[260];

static void GroupFileName(const char* rootName, uint32_t group, uint32_t level, char* out, uint64_t outSize) {
    GroupFileName_next(rootName, group, level, out, outSize);

    if (!s_groups++) {
        snprintf(s_firstGroup, sizeof(s_firstGroup), "%s", out);
    }

    if (!strcmp(rootName, "hooks-probe.wmo")) {
        snprintf(out, outSize, "replaced_%03u.wmo", group);
    }
}

/* ---- 9. A static function of one file, the one behind a method of the scripts. */

HOOK(ScriptGetWidth);

static int32_t ScriptGetWidth(lua_State* state) {
    const int32_t results = ScriptGetWidth_next(state);
    s_lua->push_number(state, 4242.0);
    return results + 1;
}

/* ---- 10. Called many times in a frame. */

HOOK(TextureDraw);
static unsigned long long s_draws;

static void TextureDraw(CSimpleTexture* self, CRenderBatch* batch) {
    s_draws++;
    TextureDraw_next(self, batch);
}

/* ---- 11. One more file in the middle of FrameXML.toc, read as those of an addon are: with its name and its own table. */

HOOK(ProcessFile);
static unsigned s_files;
static unsigned s_filesBefore;
static double s_ownValue;
static int s_sameTop;

static void WriteExtra(void) {
    char path[MAX_PATH + 40];
    char* slash;
    FILE* file;

    GetModuleFileNameA(NULL, path, MAX_PATH);
    slash = strrchr(path, '\\');

    if (!slash) {
        return;
    }

    strcpy(slash, "\\Interface");
    CreateDirectoryA(path, NULL);
    strcat(path, "\\HooksProbe");
    CreateDirectoryA(path, NULL);
    strcat(path, "\\Extra.lua");
    file = fopen(path, "wb");

    if (file) {
        fputs("local name, own = ... own[1] = 42 HooksProbeExtra = tostring(name) .. ' ' .. type(own) .. ' ' .. (issecure() and 'secure' or 'tainted') .. ' ' .. select('#', ...)\n", file);
        fclose(file);
    }
}

static int32_t ProcessFile(const char* fileName, const char* wrapper, MD5_CTX* md5, CStatus* status) {
    const int32_t result = ProcessFile_next(fileName, wrapper, md5, status);
    const size_t length = strlen(fileName);

    if (_strnicmp(fileName, "Interface\\FrameXML\\", 19)) {
        return result;
    }

    s_files++;

    if (!s_filesBefore && length > 12 && !_stricmp(fileName + length - 12, "UIParent.xml")) {
        void* const state = s_lua->state();
        const int top = s_lua->top(state);
        s_filesBefore = s_files;
        s_lua->create_table(state, 0, 0);
        ProcessFile_next("Interface\\HooksProbe\\Extra.lua", "HooksProbe", NULL, status);
        s_sameTop = s_lua->top(state) == top + 1;
        s_lua->raw_geti(state, -1, 1);
        s_ownValue = s_lua->to_number(state, -1);
        s_lua->set_top(state, top);
    }

    return result;
}

/* ---- Three on one function, in the order of their numbers; the one in the middle goes. */

static IsAddOnLoaded_fn s_orderNext[3];
static uint32_t s_orderHook[3];
static char s_order[16];

static uint8_t Order(int which, const char* name) {
    const size_t length = strlen(s_order);

    if (name && !strcmp(name, "HooksProbeOrder") && length + 1 < sizeof(s_order)) {
        s_order[length] = (char)('a' + which);
        s_order[length + 1] = 0;
    }

    return s_orderNext[which](name);
}

static uint8_t OrderA(const char* name) { return Order(0, name); }
static uint8_t OrderB(const char* name) { return Order(1, name); }
static uint8_t OrderC(const char* name) { return Order(2, name); }

/* ---- What the scripts say. */

static double s_numbers[16];
static char s_text[260];

static int Tell(void* state, void* user) {
    const unsigned which = (unsigned)s_lua->to_number(state, 1);
    (void)user;

    if (which < 16) {
        s_numbers[which] = s_lua->to_number(state, 2);
    } else {
        const char* const text = s_lua->to_lstring(state, 2, NULL);
        snprintf(s_text, sizeof(s_text), "%s", text ? text : "");
    }

    return 0;
}

static void Run(const char* source) {
    memset(s_numbers, 0, sizeof(s_numbers));
    s_text[0] = 0;
    s_interface->execute(source, "hooks-probe");
}

static uint32_t Try(const char* name, uint64_t signature) {
    static void (*next)(void);
    uint32_t hook = 0;
    return s_hooks->attach("hooks-probe", name, signature, 0, (void (*)(void))OrderA, &next, &hook);
}

static void SayFrom(const char* name) {
    ext_hook_function found;
    char line[400];

    for (uint32_t i = 0; s_hooks->describe(name, i, &found); i++) {
        snprintf(line, sizeof(line), "fact %s %s, %s:%u, state %u, %u hooks%s", found.name, found.text, found.file, found.line, found.state, found.hooks, found.flags & EXT_HOOK_POINT ? ", a point" : "");
        Say(line);
    }
}

/* ---- Other threads call a function while its hooks come and go. */

static volatile LONG s_stop;
static volatile LONG s_calls;
static volatile LONG s_wrong;
static GroupFileName_fn s_client;
static GroupFileName_fn s_threadNext;

static void ThreadHook(const char* rootName, uint32_t group, uint32_t level, char* out, uint64_t outSize) {
    s_threadNext(rootName, group, level, out, outSize);
}

static DWORD WINAPI Caller(void* data) {
    (void)data;

    while (!s_stop) {
        char out[64];
        s_client("thread.wmo", 7, 0, out, sizeof(out));
        InterlockedIncrement(&s_calls);

        if (strcmp(out, "thread_007.wmo")) {
            InterlockedIncrement(&s_wrong);
        }
    }

    return 0;
}

static void Threads(void) {
    HANDLE threads[4];
    unsigned failed = 0;
    char line[160];
    LARGE_INTEGER start, end, frequency;

    s_stop = 0;

    for (int i = 0; i < 4; i++) {
        threads[i] = CreateThread(NULL, 0, Caller, NULL, 0, NULL);
    }

    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&start);

    /* GroupFileName stays on: the second one comes and goes in front of it, and behind it. */
    for (int i = 0; i < 200; i++) {
        uint32_t hook = 0;
        failed += s_hooks->attach("hooks-probe", GroupFileName_NAME, GroupFileName_SIGNATURE, i & 1 ? -1 : 1, (void (*)(void))ThreadHook, (void (**)(void))(void*)&s_threadNext, &hook) != EXT_HOOK_CAN;
        failed += !s_hooks->detach(hook);
    }

    QueryPerformanceCounter(&end);
    s_stop = 1;
    WaitForMultipleObjects(4, threads, TRUE, 10000);

    for (int i = 0; i < 4; i++) {
        CloseHandle(threads[i]);
    }

    snprintf(line, sizeof(line), "four threads: %ld calls, %ld wrong, %u of 200 pairs failed, %.1f us a pair", s_calls, s_wrong, failed, (double)(end.QuadPart - start.QuadPart) * 1e6 / (double)frequency.QuadPart / 200);
    Check(!s_wrong && !failed && s_calls > 1000, line);
}

static uint32_t State(const char* name) {
    ext_hook_function found;
    return s_hooks->describe(name, 0, &found) ? found.state : EXT_HOOK_NO_NAME;
}

static DWORD WINAPI FromAnotherThread(void* data) {
    *(uint32_t*)data = s_hooks->find("IsAddOnLoaded", 0);
    return 0;
}

/* Another library has put its own jump of five bytes at the entry. */
static void Altered(void) {
    ext_hook_function found;
    uint8_t* entry;
    uint8_t was[5];
    DWORD before;
    static void (*next)(void);
    uint32_t answer;
    uint32_t hook = 0;

    if (!s_hooks->describe("DestroyBannedAddOns", 0, &found) || !found.code) {
        Check(0, "refused: another program has hooked it");
        return;
    }

    memcpy(&entry, &found.code, sizeof(entry));
    memcpy(was, entry, sizeof(was));
    VirtualProtect(entry, sizeof(was), PAGE_EXECUTE_READWRITE, &before);
    memcpy(entry, "\xE9\0\0\0\0", sizeof(was));
    answer = Try(found.name, found.signature);
    Check(answer == EXT_HOOK_ALTERED && entry[0] == 0xE9, "refused: another program has hooked it");
    memcpy(entry, was, sizeof(was));
    VirtualProtect(entry, sizeof(was), before, &before);
    answer = s_hooks->attach("hooks-probe", found.name, found.signature, 0, (void (*)(void))OrderA, &next, &hook);
    Check(answer == EXT_HOOK_CAN && s_hooks->detach(hook) && !memcmp(entry, was, 2), "and taken once it is gone");
}

static void Refusals(void) {
    uint32_t other = 0;
    HANDLE thread;
    char line[200];

    Check(Try("CSimpleFrame::NoSuchFunction", 1) == EXT_HOOK_NO_NAME, "refused: no function of this name");
    Check(Try(IsAddOnLoaded_NAME, IsAddOnLoaded_SIGNATURE + 1) == EXT_HOOK_CHANGED, "refused: another signature");
    Check(State("CGGameUI::CanPerformAction") == EXT_HOOK_KEPT && State("Script_securecall") == EXT_HOOK_KEPT && State("FrameXML_AcquireHashNode") == EXT_HOOK_KEPT, "refused: it decides what a script may do");
    Check(State("CWorld::Render") == EXT_HOOK_KEPT && State("Rain::Render") == EXT_HOOK_KEPT, "refused: it draws the world");
    Check(State("SMemAlloc") == EXT_HOOK_NO_PLACE, "refused: the memory");
    snprintf(line, sizeof(line), "fact state: SMemAlloc %u, CM2Model::AnimateMT %u, FrameScript_SignalEvent %u, Script_GetName %u", State("SMemAlloc"), State("CM2Model::AnimateMT"), State("FrameScript_SignalEvent"), State("Script_GetName"));
    Say(line);
    Check(s_hooks->attach("hooks-probe", IsAddOnLoaded_NAME, IsAddOnLoaded_SIGNATURE, 0, NULL, NULL, NULL) == EXT_HOOK_ARGUMENT, "refused: no function given");
    thread = CreateThread(NULL, 0, FromAnotherThread, &other, 0, NULL);
    WaitForSingleObject(thread, 10000);
    CloseHandle(thread);
    Check(other == EXT_HOOK_NOT_NOW, "refused: another thread");
    Altered();
}

/* What a host that loads its own addons and scripts takes hold of. */
static void Loaders(void) {
    static const char* const names[] = {
        "FrameXML_CreateFrames", "FrameXML_ProcessFile", "FrameXML_LoadXML", "FrameXML_HoldHashNode", "FrameScript_ExecuteFile", "FrameScript_ExecuteBuffer",
        "FrameScript_Object::RegisterScriptEvent", "LoadAddOn", "LoadAddOns", "LoadAddOnInfo", "LoadAddOnMetadata", "IsAddOnLoaded", "IsAddOnLoading",
        "IsAddOnLoadable", "InitializeAddOns", "EnumAddOnsArchive", "EnumAddOnsDisk", "Script_LoadAddOn" };
    char line[300] = "the loader of the interface and its addons has a place everywhere";
    unsigned missing = 0;

    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (State(names[i]) != EXT_HOOK_CAN) {
            snprintf(line, sizeof(line), "%s has no place: %u", names[i], State(names[i]));
            missing++;
        }
    }

    Check(!missing, line);
}

/* ---- The run */

static void AttachAll(void) {
    ATTACH(TileLoad, 0, TileLoad);
    ATTACH(SetTextureFile, 0, SetTextureFile);
    ATTACH(SpellRange, 0, SpellRange);
    ATTACH(ShownDisplay, 0, ShownDisplay);
    ATTACH(IsAddOnLoaded, 0, IsAddOnLoaded);
    ATTACH(ToResize, 0, ToResize);
    ATTACH(FrameUpdate, 0, FrameUpdate);
    ATTACH(ObjectPosition, 0, ObjectPosition);
    ATTACH(GroupFileName, 0, GroupFileName);
    ATTACH(ScriptGetWidth, 0, ScriptGetWidth);
    ATTACH(TextureDraw, 0, TextureDraw);
    ATTACH(ProcessFile, 0, ProcessFile);
}

static void DetachAll(void) {
    const uint32_t all[] = { TileLoad_hook, SetTextureFile_hook, SpellRange_hook, ShownDisplay_hook, IsAddOnLoaded_hook, ToResize_hook, FrameUpdate_hook, ObjectPosition_hook, GroupFileName_hook, ScriptGetWidth_hook, ProcessFile_hook };
    int gone = 1;

    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        gone &= s_hooks->detach(all[i]);
    }

    Check(gone && !s_hooks->detach(all[0]), "eleven hooks taken away, none twice");
}

static const char s_look[] =
    "local f = HooksProbeFrame or CreateFrame('Frame', 'HooksProbeFrame', UIParent) f:SetWidth(120) f:SetHeight(30) f:SetPoint('CENTER') "
    "local t = f:CreateTexture() t:SetTexture('Interface\\\\HooksProbe\\\\Asked') HooksProbeTell(16, t:GetTexture()) "
    "HooksProbeTell(0, select(9, GetSpellInfo(133))) HooksProbeTell(1, select(2, IsAddOnLoaded('HooksProbeGhost')) or 0) "
    "local w, extra = f:GetWidth() HooksProbeTell(2, w) HooksProbeTell(3, extra or 0) "
    "HooksProbeTell(4, CheckInteractDistance('player', 1) and 1 or 0) IsAddOnLoaded('HooksProbeOrder')";

static void TestAll(void) {
    char line[400];
    ext_hook_function found;
    unsigned before;
    char name[64];

    s_away = 1;
    Run(s_look);
    s_away = 0;
    snprintf(line, sizeof(line), "1 only looks: %u tiles read, the first %s", s_tiles, s_firstTile);
    Check(s_tiles > 0 && strstr(s_firstTile, ".adt"), line);
    snprintf(line, sizeof(line), "2 an argument: the texture is %s", s_text);
    Check(strstr(s_text, "QuestionMark") != NULL, line);
    snprintf(line, sizeof(line), "3 a result: a range of %.0f; %u displays asked, the last for the item %d", s_numbers[0], s_displays, s_shownItem);
    Check(s_numbers[0] > 1000.0 && s_displays > 0 && s_shownItem, line);
    Check(s_numbers[1] == 1.0, "4 instead: an addon that is not there is loaded");
    snprintf(line, sizeof(line), "5 a member: %u frames to measure again", s_resizes);
    Check(s_resizes > 0 && !s_resizing, line);
    snprintf(line, sizeof(line), "6 a virtual one: %u updates, the last of %.4f s", s_updates, (double)s_elapsed);
    Check(s_updates > 100 && s_elapsed > 0.0f && s_elapsed < 1.0f, line);
    snprintf(line, sizeof(line), "7 by value: asked %u times, near itself: %.0f", s_positions, s_numbers[4]);
    Check(s_positions >= 2 && s_numbers[4] == 0.0, line);
    memset(&found, 0, sizeof(found));
    s_hooks->describe(GroupFileName_NAME, 0, &found);
    s_client = (GroupFileName_fn)found.code;
    before = s_groups;
    s_client("hooks-probe.wmo", 12, 0, name, sizeof(name));
    snprintf(line, sizeof(line), "8 the middle of a function: %u names of groups, the first %s, ours %s", before, s_firstGroup, name);
    Check(s_groups == before + 1 && !strcmp(name, "replaced_012.wmo"), line);
    snprintf(line, sizeof(line), "9 a static one: a second width of %.0f after %.0f", s_numbers[3], s_numbers[2]);
    Check(s_numbers[3] == 4242.0 && s_numbers[2] > 119.0 && s_numbers[2] < 121.0, line);
    snprintf(line, sizeof(line), "10 a hot one: %llu draws of textures in %u frames", s_draws, s_frames);
    Check(s_draws > s_frames, line);
    Run("HooksProbeTell(16, HooksProbeExtra) HooksProbeTell(5, issecurevariable('HooksProbeExtra') and 1 or 0)");
    snprintf(line, sizeof(line), "11 one more file after %u of %u: %s, its table holds %.0f", s_filesBefore, s_files, s_text, s_ownValue);
    Check(s_filesBefore > 0 && s_files > s_filesBefore && s_sameTop && !strcmp(s_text, "HooksProbe table secure 2") && s_numbers[5] == 1.0 && s_ownValue == 42.0, line);
    SayFrom(IsAddOnLoaded_NAME);
    SayFrom("CSimpleTexture::SetTexture");
    SayFrom("item.shown-display");

    AttachAs("probe-b", IsAddOnLoaded_NAME, IsAddOnLoaded_SIGNATURE, 5, (void (*)(void))OrderB, (void (**)(void))(void*)&s_orderNext[1], &s_orderHook[1]);
    AttachAs("probe-c", IsAddOnLoaded_NAME, IsAddOnLoaded_SIGNATURE, 9, (void (*)(void))OrderC, (void (**)(void))(void*)&s_orderNext[2], &s_orderHook[2]);
    AttachAs("probe-a", IsAddOnLoaded_NAME, IsAddOnLoaded_SIGNATURE, -5, (void (*)(void))OrderA, (void (**)(void))(void*)&s_orderNext[0], &s_orderHook[0]);
    s_order[0] = 0;
    Run(s_look);
    snprintf(line, sizeof(line), "three on one function, called in the order %s", s_order);
    Check(!strcmp(s_order, "abc") && s_numbers[1] == 1.0, line);
    s_hooks->detach(s_orderHook[1]);
    s_order[0] = 0;
    Run(s_look);
    snprintf(line, sizeof(line), "without the one in the middle: %s", s_order);
    Check(!strcmp(s_order, "ac"), line);
    s_hooks->detach(s_orderHook[0]);
    s_hooks->detach(s_orderHook[2]);

    Threads();
    Refusals();
    Loaders();
    DetachAll();
    s_order[0] = 0;
    before = s_updates;
    Run(s_look);
    Check(!strstr(s_text, "QuestionMark") && s_numbers[0] > 0.0 && s_numbers[0] < 1000.0 && s_numbers[1] == 0.0 && s_numbers[3] == 0.0 && s_numbers[4] == 1.0 && !s_order[0], "all taken away: the client is as before");
}

/* ---- The times of the frames */

static double s_times[4000];
static unsigned s_timed;
static LARGE_INTEGER s_last;

static int Less(const void* a, const void* b) {
    const double x = *(const double*)a, y = *(const double*)b;
    return x < y ? -1 : x > y;
}

static void Time(void) {
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);

    if (s_frames > 300 && s_timed < 4000) {
        s_times[s_timed++] = (double)(now.QuadPart - s_last.QuadPart) * 1000.0 / (double)frequency.QuadPart;

        if (s_timed == 4000) {
            char line[200];
            double sum = 0.0;

            for (unsigned i = 0; i < 4000; i++) {
                sum += s_times[i];
            }

            qsort(s_times, 4000, sizeof(double), Less);
            snprintf(line, sizeof(line), "TIMES median %.4f ms, average %.4f, 90%% under %.4f; %llu draws of textures and %u updates hooked", s_times[2000], sum / 4000.0, s_times[3600], s_draws, s_updates);
            Say(line);
            Say("END");
        }
    }

    s_last = now;
}

static void Fall(CSimpleFrame* self, float elapsed) {
    volatile int* const nowhere = NULL;
    (void)self;
    (void)elapsed;
    *nowhere = 1;
}

static void AttachFall(void) {
    uint32_t hook;
    static FrameUpdate_fn next;
    s_hooks->attach("probe-that-falls", FrameUpdate_NAME, FrameUpdate_SIGNATURE, 0, (void (*)(void))Fall, (void (**)(void))(void*)&next, &hook);
}

static void Frame(void) {
    if (!s_inGame) {
        return;
    }

    if (!s_ready) {
        Run("if UnitExists('player') and GetSpellInfo(133) then HooksProbeTell(0, 1) end");
        s_ready = s_numbers[0] == 1.0;
        return;
    }

    s_frames++;

    if (!strcmp(s_mode, "times") || !strcmp(s_mode, "hot")) {
        Time();
    } else if (s_frames == 120 && !s_done) {
        s_done = 1;

        if (!strcmp(s_mode, "crash")) {
            Say("END");
            AttachFall();
        } else {
            TestAll();
            Say("END");
        }
    }
}

static void Load(uint32_t where, int after, const char* toc, const char* addon) {
    (void)toc;
    (void)addon;

    if (where == EXT_INTERFACE_GAME && after) {
        s_inGame = 1;
    }
}

int32_t ext_host_start(const ext_host_api* api) {
    if (api->abi != EXT_HOST_ABI || api->struct_size < EXT_HOST_NEEDS(get) || !(s_table = api->open("hooks-probe"))) {
        return 0;
    }

    GetEnvironmentVariableA("HOOKS_PROBE", s_mode, sizeof(s_mode));
    s_lua = (const ext_lua_api*)api->get("lua", EXT_LUA_VERSION);
    s_interface = (const ext_interface_api*)api->get("interface", EXT_INTERFACE_VERSION);
    s_hooks = (const ext_hooks_api*)api->get("hooks", EXT_HOOKS_VERSION);

    if (!s_lua || !s_interface || (!s_hooks && strcmp(s_mode, "times"))) {
        Say("FAIL a table is missing");
        api->close(s_table);
        return 0;
    }

    s_interface->register_function("HooksProbeTell", Tell, NULL);
    s_interface->set_load(Load);
    api->set_frame(Frame);

    if (!strcmp(s_mode, "hot")) {
        ATTACH(FrameUpdate, 0, FrameUpdate);
        ATTACH(TextureDraw, 0, TextureDraw);
        ATTACH(ObjectPosition, 0, ObjectPosition);
    } else if (!strcmp(s_mode, "crash-early")) {
        AttachFall();
    } else if (strcmp(s_mode, "times") && strcmp(s_mode, "crash")) {
        LARGE_INTEGER start, end, frequency;
        char line[100];
        QueryPerformanceFrequency(&frequency);
        QueryPerformanceCounter(&start);
        const uint32_t answer = s_hooks->find("IsAddOnLoaded", 0);
        QueryPerformanceCounter(&end);
        snprintf(line, sizeof(line), "fact the list is open after %.3f ms", (double)(end.QuadPart - start.QuadPart) * 1000.0 / (double)frequency.QuadPart);
        Say(line);

        if (answer == EXT_HOOK_NO_LIST) {
            Say("fact no list of this client: no hook");
            Say("END");
            s_done = 1;
        } else {
            WriteExtra();
            AttachAll();
        }
    }

    return 1;
}

/* TextureDraw is left on: the client itself takes it away with the DLL. */
void ext_host_stop(void) {
}
