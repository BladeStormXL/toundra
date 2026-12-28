#pragma once

#include <cstddef>
#include <cstdint>
#include "engine/storm/stpl.h"

struct SimpleScriptFunction {
    int32_t id;
    int32_t luaRef;
    int32_t inputNumberCount;
    int32_t inputStringCount;
    int32_t outputNumberCount;
    int32_t outputStringCount;
    bool told; ///< TellOnce said something of it
    uint32_t returnsFromOne; ///< of SimpleScriptFunctionDesc
};

struct SimpleScriptFunctionDesc {
    const char* m_name;
    const char** m_args;
    const char** m_stringArgs;
    const char* m_body;
    const char** m_returns;
    const char** m_stringReturns;
    uint32_t m_returnsFromOne = 0; ///< a bit for each of the numbers it returns that is 1 until the script sets it: the others are 0
};

struct SimpleScriptIO {
    int32_t numberMaxCount;
    int32_t numberCount;
    double* numbers; // (inferred)
    int32_t stringMaxCount;
    uint32_t stringSize;
    int32_t stringCount;
    char* strings;
};

class CSimpleScriptManager {
    private:
    static void (*s_callbacks[16])(uint32_t);
    static uint32_t s_callbackCount;
    static CSimpleScriptManager* s_instance;

    int32_t m_hashMask;
    TSGrowableArray<SimpleScriptFunction>* m_buckets;
    int32_t m_envRef;

    CSimpleScriptManager();
    /// Gives the scripts a table of their own with what the global table of this name holds.
    void CopyTable(const char* name);
    int32_t Execute(const char* script, const char* name);
    SimpleScriptFunction* GetFunction(uint32_t handle) const;
    int32_t Init(uint32_t hashMaskBitCount);
    void Uninit();

    public:
    static CSimpleScriptManager* GetInstance() { return s_instance; } // (inferred)
    static void Create();
    static void Destroy();
    static int32_t RegisterCallback(void (*callback)(uint32_t));
    static void UnregisterCallback(void (*callback)(uint32_t));

    int32_t IsInited() const {
        return this->m_hashMask != -1;
    }

    /**
     * Runs a script. One that raises an error, or takes too many instructions as one without end would, is said once in
     * the console and is not run again.
     *
     * @return 0 when it gave nothing
     */
    int32_t CallFunction(uint32_t handle, const SimpleScriptIO& input, SimpleScriptIO& output);
    uint32_t FindFunction(int32_t id) const;
    /** Compiles a script. One that cannot be compiled is said once in the console, and has a function that is broken. */
    uint32_t CreateFunction(int32_t id, const SimpleScriptFunctionDesc& desc);
    /** Whether the function never gives anything: its script does not compile, or stopped. */
    bool IsBroken(uint32_t handle) const;
    /** What a number the function returns is until its script sets it: 0 or 1. */
    double StartOf(uint32_t handle, uint32_t number) const;
    /** Says something of a script in the console, the first time only. */
    void TellOnce(uint32_t handle, const char* what);
    bool HasTold(uint32_t handle) const;
};
