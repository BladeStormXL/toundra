#include "game/extensions/Common.h"
#include <algorithm>
#include <cstring>
#include "engine/console/ChangedVars.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/DeclaredVars.h"
#include "engine/ui/script/FrameScript.h"
#include "game/ecs/Ecs.h"

// The table "variables": settings of the DLL, which DeclaredVars keeps among those of the client, and the changes of all settings.

namespace ExtensionTables {
    using DeclaredVars::Why;

    static_assert(EXT_VARIABLES_MOST == DeclaredVars::MOST && EXT_VARIABLE_NAME_MOST == DeclaredVars::LONGEST_NAME);
    static_assert(EXT_VARIABLE_NAME_AND_VALUE_MOST == DeclaredVars::LONGEST_TOGETHER && EXT_VARIABLES_SAVED_MOST == DeclaredVars::MOST_SAVED);
    static_assert(EXT_VARIABLE_SET == static_cast<uint32_t>(Why::Set) && EXT_VARIABLE_READ == static_cast<uint32_t>(Why::Read) && EXT_VARIABLE_ENDED == static_cast<uint32_t>(Why::Ended));

    static void (*s_told)(const char* name, const char* value, uint32_t why);
    static void (*s_anyTold)(const char* name, const char* value);

    struct Change {
        const char* name;
        const char* value;
        /// None for the function of all settings.
        Why why;
        bool isDone;
        std::string error;
    };

    static void ChangeBody(void* user) {
        const Change* const change = static_cast<const Change*>(user);

        if (change->why == Why::None) {
            s_anyTold(change->name, change->value);
        } else {
            s_told(change->name, change->value, static_cast<uint32_t>(change->why));
        }
    }

    static void ChangeAside(void* user) {
        Change* const change = static_cast<Change*>(user);
        change->isDone = CatchEverywhere(ChangeBody, change, change->error);
    }

    // A value changes inside SetCVar of a script, and as the interface closes: no script error passes, and nothing stays on the stack.
    static void Told(const char* name, const char* value, Why why) {
        lua_State* const L = FrameScript_GetContext();
        const int top = L ? lua_gettop(L) : 0;
        Change change = { name, value, why, false, {} };
        RunAside(ChangeAside, &change);

        if (L && L == FrameScript_GetContext()) {
            lua_settop(L, top);
        }

        if (!change.isDone) {
            const char* const member = why == Why::None ? "set_any_changed" : "set_changed";
            Ecs::ExtensionHostLog(EXT_LOG_ERROR, (std::string("variables: a script error left the function of ") + member + ": " + change.error).c_str());
        }
    }

    static void AnyTold(const char* name, const char* value) {
        Told(name, value, Why::None);
    }

    static void Note(const char* text) {
        Ecs::ExtensionHostLog(EXT_LOG_WARNING, text);
    }

    static int ApiDeclare(const char* name, const char* value, uint32_t scope) {
        constexpr uint32_t SCOPES[] = { CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CONFIG, CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT, CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CHARACTER };
        return OnMainThread() && scope >= EXT_VARIABLE_MACHINE && scope <= EXT_VARIABLE_CHARACTER && DeclaredVars::Declare(name, value, SCOPES[scope - 1]);
    }

    static uint32_t ApiGet(const char* name, char* out, uint32_t size) {
        const char* value = nullptr;

        if (OnMainThread()) {
            const CVar* const var = CVar::LookupRegistered(name);
            value = var && !(var->m_flags & CVAR_FLAGS::CVAR_HIDDEN) ? var->m_stringValue.m_str : DeclaredVars::Waiting(name);
        }

        const size_t length = value ? strlen(value) : 0;

        if (out && size) {
            const size_t copied = std::min<size_t>(length, size - 1);
            std::copy_n(value, copied, out);
            out[copied] = '\0';
        }

        return static_cast<uint32_t>(length);
    }

    static int ApiSet(const char* name, const char* value) {
        return OnMainThread() && DeclaredVars::Set(name, value);
    }

    static int ApiSetChanged(void (*fn)(const char* name, const char* value, uint32_t why)) {
        if (!OnMainThread()) {
            return 0;
        }

        s_told = fn;
        DeclaredVars::SetChanged(fn ? Told : nullptr);
        return 1;
    }

    static int ApiSetAnyChanged(void (*fn)(const char* name, const char* value)) {
        if (!OnMainThread()) {
            return 0;
        }

        s_anyTold = fn;
        ChangedVars::SetChanged(fn ? AnyTold : nullptr);
        return 1;
    }

    void VariablesPublish() {
        DeclaredVars::SetNote(Note);
    }

    // The declarations stay: the client saves the account and the character after the DLL was told that it closes.
    void VariablesForget() {
        StopServing();
        DeclaredVars::SetChanged(nullptr);
        ChangedVars::SetChanged(nullptr);
        s_told = nullptr;
        s_anyTold = nullptr;
    }

    const ext_variables_api g_variables = {
        sizeof(ext_variables_api),
        EXT_VARIABLES_VERSION,
        ApiDeclare,
        ApiGet,
        ApiSet,
        ApiSetChanged,
        ApiSetAnyChanged,
    };
}
