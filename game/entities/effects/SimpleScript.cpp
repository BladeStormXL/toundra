#include "game/entities/effects/SimpleScript.h"
#include "engine/base/DynamicString.h"
#include "engine/console/IConsole.h"
#include "engine/storm/storm.h"
#include "engine/ui/script/FrameScript.h"
#include "third-party/lua-5.1/src/lauxlib.h"
#include "third-party/lua-5.1/src/lua.h"

/// The function of a script that cannot be compiled or that stopped: it is not called again.
static const int32_t BROKEN = -2;

/// How many instructions of a script one call may take. The longest of the scripts at hand takes about a thousand.
static const int32_t MOST_INSTRUCTIONS = 100000;

void (*CSimpleScriptManager::s_callbacks[16])(uint32_t);

uint32_t CSimpleScriptManager::s_callbackCount;

CSimpleScriptManager* CSimpleScriptManager::s_instance;

inline CSimpleScriptManager::CSimpleScriptManager() : m_hashMask(-1) {
}

void CSimpleScriptManager::Create() {
    STORM_ASSERT(!s_instance);

    CSimpleScriptManager* manager = new (__FILE__, __LINE__) CSimpleScriptManager();

    if (manager) {
        manager->Init(8);
        manager->CopyTable("math");
        manager->Execute(
            "local math = math\n"
            "abs = math.abs\n"
            "acos = function (x) return math.deg(math.acos(x)) end\n"
            "asin = function (x) return math.deg(math.asin(x)) end\n"
            "atan = function (x) return math.deg(math.atan(x)) end\n"
            "atan2 = function (x,y) return math.deg(math.atan2(x,y)) end\n"
            "ceil = math.ceil\n"
            "cos = function (x) return math.cos(math.rad(x)) end\n"
            "deg = math.deg\n"
            "exp = math.exp\n"
            "floor = math.floor\n"
            "frexp = math.frexp\n"
            "ldexp = math.ldexp\n"
            "log = math.log\n"
            "log10 = math.log10\n"
            "max = math.max\n"
            "min = math.min\n"
            "mod = math.fmod\n"
            "PI = math.pi\n"
            "rad = math.rad\n"
            "random = math.random\n"
            "randomseed = math.randomseed\n"
            "sin = function (x) return math.sin(math.rad(x)) end\n"
            "sqrt = math.sqrt\n"
            "tan = function (x) return math.tan(math.rad(x)) end\n"
            // Newer scripts call these three. `math` is that of the scripts: the interface does not see them.
            "local min, max = math.min, math.max\n"
            "math.clamp = function (x, low, high) return max(low, min(high, x)) end\n"
            "math.remap = function (x, low, high, newLow, newHigh, clamped)\n"
            "    local part = (x - low) / (high - low)\n"
            "    if clamped then part = max(0, min(1, part)) end\n"
            "    return newLow + part * (newHigh - newLow)\n"
            "end\n"
            "print = function () end\n",
            "MathAliases");
    }

    s_instance = manager;

    for (uint32_t i = 0; i < s_callbackCount; i++) {
        s_callbacks[i](0);
    }
}

void CSimpleScriptManager::Destroy() {
    STORM_ASSERT(s_instance);

    for (uint32_t i = 0; i < s_callbackCount; i++) {
        s_callbacks[i](1);
    }

    CSimpleScriptManager* manager = s_instance;

    if (manager) {
        manager->Uninit();
        delete manager;
    }

    s_instance = nullptr;
}

int32_t CSimpleScriptManager::RegisterCallback(void (*callback)(uint32_t)) {
    uint32_t count = s_callbackCount;

    if (count == 16) {
        return 0;
    }

    s_callbacks[count] = callback;
    s_callbackCount = count + 1;
    return 1;
}

void CSimpleScriptManager::UnregisterCallback(void (*pCallback)(uint32_t)) {
    for (uint32_t i = 0; i < s_callbackCount; i++) {
        if (s_callbacks[i] == pCallback) {
            uint32_t last = s_callbackCount - 1;

            for (; i < last; i++) {
                STORM_ASSERT(s_callbacks[i + 1] != pCallback);
                s_callbacks[i] = s_callbacks[i + 1];
            }

            s_callbackCount = last;
            return;
        }
    }

    STORM_ASSERT(0);
}

static void StopsScript(lua_State* L, lua_Debug*) {
    luaL_error(L, "it runs without end");
}

/// Says in the console why a script no longer runs, with the message on the stack, which it takes.
static void TellBroken(lua_State* L, int32_t id) {
    const char* message = lua_tolstring(L, -1, nullptr);
    ConsoleWriteA("Script %d no longer runs: %s", WARNING_COLOR, id, message ? message : "no reason given");
    lua_settop(L, -2);
}

int32_t CSimpleScriptManager::CallFunction(uint32_t handle, const SimpleScriptIO& input, SimpleScriptIO& output) {
    SimpleScriptFunction* function = this->GetFunction(handle);

    if (!function) {
        return 0;
    }

    STORM_ASSERT(IsInited());
    STORM_ASSERT(function->inputNumberCount <= input.numberCount);
    STORM_ASSERT(function->inputStringCount <= input.stringCount);
    STORM_ASSERT(function->outputNumberCount <= output.numberMaxCount);
    STORM_ASSERT(function->outputStringCount <= output.stringMaxCount);

    if (function->luaRef == BROKEN) {
        return 0;
    }

    lua_State* L = FrameScript_GetContext();
    lua_rawgeti(L, LUA_REGISTRYINDEX, function->luaRef);

    for (int32_t i = 0; i < function->inputNumberCount; i++) {
        lua_pushnumber(L, input.numbers[i]);
    }

    for (int32_t i = 0; i < function->inputStringCount; i++) {
        lua_pushstring(L, &input.strings[i * input.stringSize]);
    }

    const lua_Hook hook = lua_gethook(L);
    const int32_t hookMask = lua_gethookmask(L);
    const int32_t hookCount = lua_gethookcount(L);
    lua_sethook(L, &StopsScript, LUA_MASKCOUNT, MOST_INSTRUCTIONS);
    const int32_t failed = lua_pcall(L, function->inputStringCount + function->inputNumberCount, function->outputStringCount + function->outputNumberCount, 0);
    lua_sethook(L, hook, hookMask, hookCount);

    if (failed) {
        TellBroken(L, function->id);
        luaL_unref(L, LUA_REGISTRYINDEX, function->luaRef);
        function->luaRef = BROKEN;
        return 0;
    }

    output.numberCount = function->outputNumberCount;
    output.stringCount = function->outputStringCount;

    for (int32_t i = function->outputStringCount - 1; i >= 0; i--) {
        const char* string = lua_tolstring(L, -1, nullptr);

        if (string) {
            SStrCopy(&output.strings[i * output.stringSize], string, output.stringSize);
        } else {
            output.strings[i * output.stringSize] = '\0';
        }

        lua_settop(L, -2);
    }

    for (int32_t i = function->outputNumberCount - 1; i >= 0; i--) {
        output.numbers[i] = lua_tonumber(L, -1);
        lua_settop(L, -2);
    }

    return 1;
}

bool CSimpleScriptManager::IsBroken(uint32_t handle) const {
    const SimpleScriptFunction* function = this->GetFunction(handle);
    return !function || function->luaRef == BROKEN;
}

double CSimpleScriptManager::StartOf(uint32_t handle, uint32_t number) const {
    const SimpleScriptFunction* function = this->GetFunction(handle);
    return function && (function->returnsFromOne >> number & 1) ? 1.0 : 0.0;
}

void CSimpleScriptManager::TellOnce(uint32_t handle, const char* what) {
    SimpleScriptFunction* function = this->GetFunction(handle);

    if (function && !function->told) {
        function->told = true;
        ConsoleWriteA("Script %d: %s", WARNING_COLOR, function->id, what);
    }
}

bool CSimpleScriptManager::HasTold(uint32_t handle) const {
    const SimpleScriptFunction* function = this->GetFunction(handle);
    return function && function->told;
}

void CSimpleScriptManager::CopyTable(const char* name) {
    STORM_ASSERT(IsInited());

    lua_State* L = FrameScript_GetContext();
    lua_rawgeti(L, LUA_REGISTRYINDEX, this->m_envRef);
    lua_pushstring(L, name);
    lua_createtable(L, 0, 0);
    lua_pushstring(L, name);
    lua_rawget(L, LUA_GLOBALSINDEX);

    if (lua_type(L, -1) == LUA_TTABLE) {
        lua_pushnil(L);

        while (lua_next(L, -2)) {
            lua_pushvalue(L, -2);
            lua_insert(L, -2);
            lua_rawset(L, -5);
        }
    }

    lua_settop(L, -2);
    lua_settable(L, -3);
    lua_settop(L, -2);
}

int32_t CSimpleScriptManager::Execute(const char* script, const char* name) {
    STORM_ASSERT(IsInited());
    STORM_ASSERT(script);
    STORM_ASSERT(lua_gettop(FrameScript_GetContext()) == 0);

    lua_State* L = FrameScript_GetContext();
    lua_rawgeti(L, LUA_REGISTRYINDEX, FrameScript_GetErrorHandlerReference());

    if (luaL_loadbuffer(L, script, SStrLen(script), name)) {
        if (lua_pcall(L, 1, 0, 0)) {
            lua_settop(L, -2);
        }

        return 0;
    }

    lua_rawgeti(L, LUA_REGISTRYINDEX, this->m_envRef);
    lua_setfenv(L, -2);

    if (lua_pcall(L, 0, 0, 1)) {
        lua_settop(L, -3);
        return 0;
    }

    lua_settop(L, -2);
    return 1;
}

static inline uint32_t MakeFunctionHandle(uint32_t bucket, uint32_t record) { // (inferred)
    STORM_ASSERT(bucket <= 0xFFFF);
    STORM_ASSERT(record < 0xFFFF);
    return (bucket << 16) | record;
}

uint32_t CSimpleScriptManager::FindFunction(int32_t id) const {
    uint32_t bucketIndex = id & this->m_hashMask;
    TSGrowableArray<SimpleScriptFunction>& bucket = this->m_buckets[bucketIndex];

    for (uint32_t i = 0; i < bucket.m_count; i++) {
        if (bucket.m_data[i].id == id) {
            return MakeFunctionHandle(bucketIndex, i);
        }
    }

    return 0xFFFFFFFF;
}

int32_t CSimpleScriptManager::Init(uint32_t hashMaskBitCount) {
    this->Uninit();

    STORM_ASSERT(hashMaskBitCount <= 16);

    if (hashMaskBitCount > 16) {
        return 0;
    }

    lua_State* L = FrameScript_GetContext();
    lua_createtable(L, 0, 0);
    this->m_envRef = luaL_ref(L, LUA_REGISTRYINDEX);

    uint32_t count = 1 << hashMaskBitCount;
    this->m_hashMask = count - 1;
    this->m_buckets = new (__FILE__, __LINE__) TSGrowableArray<SimpleScriptFunction>[count];

    return 1;
}

void CSimpleScriptManager::Uninit() {
    if (this->m_hashMask == -1) {
        return;
    }

    lua_State* L = FrameScript_GetContext();

    for (int32_t i = 0; i < this->m_hashMask + 1; i++) {
        TSGrowableArray<SimpleScriptFunction>& bucket = this->m_buckets[i];

        for (int32_t j = 0; j < (int32_t)bucket.m_count; j++) {
            luaL_unref(L, LUA_REGISTRYINDEX, bucket.m_data[j].luaRef);
        }
    }

    delete[] this->m_buckets;

    luaL_unref(L, LUA_REGISTRYINDEX, this->m_envRef);
    this->m_hashMask = -1;
}

SimpleScriptFunction* CSimpleScriptManager::GetFunction(uint32_t handle) const {
    if (handle == 0xFFFFFFFF) {
        return nullptr;
    }

    TSGrowableArray<SimpleScriptFunction>& bucket = this->m_buckets[handle >> 16];
    const uint32_t index = handle & 0xFFFF;
    return index < bucket.m_count ? &bucket.m_data[index] : nullptr;
}

/// Puts an empty table that reads from the one on the stack in its place: what is written stays out of the other.
static void PushOwn(lua_State* L) {
    lua_createtable(L, 0, 0);
    lua_createtable(L, 0, 0);
    lua_pushstring(L, "__index");
    lua_pushvalue(L, -4);
    lua_rawset(L, -3);
    lua_setmetatable(L, -2);
    lua_insert(L, -2);
    lua_settop(L, -2);
}

uint32_t CSimpleScriptManager::CreateFunction(int32_t id, const SimpleScriptFunctionDesc& desc) {
    CDynamicString script;
    script.SetCapacity(512);
    script += "return function(";
    int32_t separator = 0;
    int32_t numArgs = 0;
    int32_t numStringArgs = 0;

    if (desc.m_args && *desc.m_args) {
        do {
            if (separator) {
                script += ", ";
            }

            script += desc.m_args[numArgs];
            separator = 1;
            numArgs++;
        } while (desc.m_args[numArgs]);
    }

    if (desc.m_stringArgs && *desc.m_stringArgs) {
        do {
            if (separator) {
                script += ", ";
            }

            script += desc.m_stringArgs[numStringArgs];
            separator = 1;
            numStringArgs++;
        } while (desc.m_stringArgs[numStringArgs]);
    }

    script += ")\n";
    int32_t numReturns = 0;
    int32_t numStringReturns = 0;

    if (desc.m_returns && *desc.m_returns) {
        do {
            script += "local ";
            script += desc.m_returns[numReturns];
            script += desc.m_returnsFromOne >> numReturns & 1 ? " = 1.0\n" : " = 0.0\n";
            numReturns++;
        } while (desc.m_returns[numReturns]);
    }

    if (desc.m_stringReturns && *desc.m_stringReturns) {
        do {
            script += "local ";
            script += desc.m_stringReturns[numStringReturns];
            script += " = \"\"\n";
            numStringReturns++;
        } while (desc.m_stringReturns[numStringReturns]);
    }

    script += desc.m_body;
    script += "\nreturn ";
    separator = 0;

    if (desc.m_returns) {
        for (int32_t i = 0; desc.m_returns[i]; i++) {
            if (separator) {
                script += ", ";
            }

            script += desc.m_returns[i];
            separator = 1;
        }
    }

    if (desc.m_stringReturns) {
        for (int32_t i = 0; desc.m_stringReturns[i]; i++) {
            if (separator) {
                script += ", ";
            }

            script += desc.m_stringReturns[i];
            separator = 1;
        }
    }

    script += "\nend\n";
    lua_State* L = FrameScript_GetContext();
    int32_t luaRef = BROKEN;

    if (luaL_loadbuffer(L, script.m_buffer, script.m_length, desc.m_name) || lua_pcall(L, 0, 1, 0)) {
        TellBroken(L, id);
    } else {
        // What a script sets without declaring it stays its own, in `math` too: another that reads the name finds
        // nothing.
        lua_rawgeti(L, LUA_REGISTRYINDEX, this->m_envRef);
        PushOwn(L);
        lua_pushstring(L, "math");
        lua_pushvalue(L, -1);
        lua_gettable(L, -3);
        PushOwn(L);
        lua_rawset(L, -3);
        lua_setfenv(L, -2);
        luaRef = luaL_ref(L, LUA_REGISTRYINDEX);
    }

    uint32_t handle = this->FindFunction(id);
    SimpleScriptFunction local;
    SimpleScriptFunction* function;

    if (handle == 0xFFFFFFFF) {
        function = &local;
    } else {
        function = this->GetFunction(handle);
        luaL_unref(L, LUA_REGISTRYINDEX, function->luaRef);
    }

    function->id = id;
    function->luaRef = luaRef;
    function->told = false;
    function->returnsFromOne = desc.m_returnsFromOne;
    function->inputNumberCount = numArgs;
    function->inputStringCount = numStringArgs;
    function->outputNumberCount = numReturns;
    function->outputStringCount = numStringReturns;

    if (handle != 0xFFFFFFFF) {
        return handle;
    }

    uint32_t bucket = id & this->m_hashMask;
    TSGrowableArray<SimpleScriptFunction>* list = &this->m_buckets[bucket];
    list->Add(1, function);
    return MakeFunctionHandle(bucket, list->Count() - 1);
}
