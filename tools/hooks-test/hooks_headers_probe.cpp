// The extension host DLL that proves the C++ headers of the hooks (third-party/hook-list/Headers.h) in the real client: two hooks written with them
// alone, one that answers instead of the client and one on a member function that gives a structure back. It says what it saw in the log of
// a table of its own, "ok ..." or "FAIL ...", and "END". Renamed WarcraftXL64.dll beside the program; hooks-check.sh runs it. Never shipped.
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "ext_host_api.h"
#include "ext_tables.h"
#include "wxl/hooks/AddOns.hpp"
#include "wxl/hooks/Object_C.hpp"

namespace {
    using namespace wxl;

    const ext_api* s_table;
    const ext_lua_api* s_lua;
    const ext_interface_api* s_interface;
    const ext_hooks_api* s_hooks;
    bool s_isInGame, s_isDone;
    int s_frames;
    double s_answer;

    void Check(bool isRight, const char* what) {
        char line[240];
        snprintf(line, sizeof(line), "%s %s", isRight ? "ok" : "FAIL", what);
        s_table->log(s_table, EXT_LOG_INFO, line);
    }

    // What an SDK makes of a header: the type of the function, checked by the compiler, its name and its numbers.
    template <class T> struct Hook {
        void (*next)() = nullptr; // the client writes it, again whenever another hook comes or goes
        uint32_t number = 0;

        template <class... Arguments> auto Next(Arguments... arguments) const {
            return std::bit_cast<typename T::Function*>(this->next)(arguments...);
        }

        void Attach(typename T::Function* mine) {
            ext_hook_function found{};
            s_hooks->describe(T::Name, 0, &found);
            Check(found.layout == T::Layout, T::Name);
            const uint32_t answer = s_hooks->attach("headers-probe", T::Name, T::Signature, 0, std::bit_cast<void (*)()>(mine), &this->next, &number);
            Check(answer == EXT_HOOK_CAN, "attached");
        }
    };

    Hook<hooks::IsAddOnLoaded> s_loaded;
    Hook<hooks::CGObject_C_GetPosition> s_position;
    unsigned s_positions;
    bool s_isPlace = true;

    int Tell(void* state, void*) {
        s_answer = s_lua->to_number(state, 1);
        return 0;
    }

    void Frame() {
        if (!s_isInGame || s_isDone) {
            return;
        }

        if (++s_frames < 120 || !s_positions) {
            if (s_frames > 20000) {
                s_isDone = true;
                Check(false, "nobody asked for a position");
            }

            return;
        }

        s_isDone = true;
        s_interface->execute("HeadersProbeTell((select(2, IsAddOnLoaded('HeadersProbeGhost')) or 0) + 10 * (select(2, IsAddOnLoaded('HeadersProbeOther')) or 0))", "headers-probe");
        char line[120];
        snprintf(line, sizeof(line), "an addon that is not there is loaded, another is not: %.0f", s_answer);
        Check(s_answer == 1.0, line);
        snprintf(line, sizeof(line), "%u positions given back by value, each a place", s_positions);
        Check(s_isPlace, line);
        s_table->log(s_table, EXT_LOG_INFO, "END");
    }

    void Load(uint32_t where, int after, const char*, const char*) {
        s_isInGame |= where == EXT_INTERFACE_GAME && after;
    }
}

int32_t ext_host_start(const ext_host_api* api) {
    if (api->abi != EXT_HOST_ABI || api->struct_size < EXT_HOST_NEEDS(get) || !(s_table = api->open("headers-probe"))) {
        return 0;
    }

    s_lua = static_cast<const ext_lua_api*>(api->get("lua", EXT_LUA_VERSION));
    s_interface = static_cast<const ext_interface_api*>(api->get("interface", EXT_INTERFACE_VERSION));
    s_hooks = static_cast<const ext_hooks_api*>(api->get("hooks", EXT_HOOKS_VERSION));

    if (!s_lua || !s_interface || !s_hooks) {
        Check(false, "a table is missing");
        api->close(s_table);
        return 0;
    }

    s_interface->register_function("HeadersProbeTell", Tell, nullptr);
    s_interface->set_load(Load);
    api->set_frame(Frame);
    s_loaded.Attach([](const char* name) -> bool { return (name && !strcmp(name, "HeadersProbeGhost")) || s_loaded.Next(name); });
    s_position.Attach([](const hooks::types::CGObject_C* self) {
        const hooks::types::C3Vector place = s_position.Next(self);
        s_positions++;
        s_isPlace &= std::isfinite(place.x) && std::isfinite(place.y) && std::isfinite(place.z);
        return place;
    });
    return 1;
}

void ext_host_stop() {
}
