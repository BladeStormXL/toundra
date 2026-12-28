#include "game/extensions/Common.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

// The table "addons": addons that are not in the list of the client, and that an extension answers for.

namespace ExtensionTables {
    bool g_addonSource;

    static ext_addon_source s_source;
    // The names the source is loading for the client, the innermost last: they count as loading until it says they are loaded.
    static std::vector<std::string> s_loading;
    // The names `state` is being asked about, the innermost last.
    static std::vector<std::string> s_asking;
    // The last text the source gave. A script reads it only through PushAddonMetadataWork, which leaves no time for another.
    static std::string s_metadata;

    struct Question {
        const char* name;
        const char* key = nullptr;
        bool demandLoad = false;
        uint32_t reason = EXT_ADDON_LOADABLE;
        uint32_t dependencyReason = EXT_ADDON_LOADABLE;
        int answer = 0;
    };

    static void OwnsBody(void* user) {
        Question* question = static_cast<Question*>(user);
        question->answer = s_source.owns(question->name);
    }

    static void StateBody(void* user) {
        Question* question = static_cast<Question*>(user);
        question->answer = s_source.state(question->name);
    }

    static void LoadableBody(void* user) {
        Question* question = static_cast<Question*>(user);
        question->answer = s_source.loadable(question->name, question->demandLoad, &question->reason, &question->dependencyReason);
    }

    static void LoadBody(void* user) {
        Question* question = static_cast<Question*>(user);
        // For this call alone, whose end puts the mark back as every other: see Taint.
        Taint taint = TaintNow();
        taint.mayLoad = taint.isAside;
        TaintSet(taint);
        question->answer = s_source.load(question->name);
    }

    static void MetadataBody(void* user) {
        Question* question = static_cast<Question*>(user);

        if (const char* text = s_source.metadata(question->name, question->key)) {
            s_metadata = text;
            question->answer = 1;
        }
    }

    bool OwnsAddonWork(const char* name) {
        Question question = { name };

        if (s_source.owns && OnMainThread()) {
            RunFunction("addons", "owns", OwnsBody, &question);
        }

        return question.answer != 0;
    }

    static bool Holds(const std::vector<std::string>& names, const char* name) {
        return std::ranges::any_of(names, [name](const std::string& one) { return !_stricmp(one.c_str(), name); });
    }

    uint32_t AddonStateWork(const char* name) {
        if (!OnMainThread()) {
            return EXT_ADDON_UNKNOWN;
        }

        // Before the question, which may load others.
        const bool isLoading = Holds(s_loading, name);

        if (!s_source.state) {
            // What `loadable` says of a name is then all there is to know.
            return isLoading ? EXT_ADDON_LOADING : s_source.loadable ? EXT_ADDON_NOT_LOADED : EXT_ADDON_UNKNOWN;
        }

        if (Holds(s_asking, name)) {
            // It asks the client about the name it is asked about: asked again, it would never answer.
            return isLoading ? EXT_ADDON_LOADING : EXT_ADDON_NOT_LOADED;
        }

        Question question = { name };
        s_asking.push_back(name);
        RunFunction("addons", "state", StateBody, &question);
        s_asking.pop_back();

        if (isLoading) {
            // It may be loaded before `load` returns, as when it tells the scripts so. Until then it need not say that it loads.
            return question.answer == EXT_ADDON_LOADED ? EXT_ADDON_LOADED : EXT_ADDON_LOADING;
        }

        return question.answer >= EXT_ADDON_NOT_LOADED && question.answer <= EXT_ADDON_LOADED ? question.answer : EXT_ADDON_UNKNOWN;
    }

    static uint32_t KnownReason(uint32_t reason) {
        return reason <= EXT_ADDON_INCOMPATIBLE ? reason : EXT_ADDON_MISSING;
    }

    AddonAnswer AddonLoadableWork(const char* name, bool demandLoad) {
        if (AddonStateWork(name) == EXT_ADDON_UNKNOWN) {
            return {};
        }

        if (!s_source.loadable) {
            return { true, EXT_ADDON_LOADABLE, EXT_ADDON_LOADABLE };
        }

        Question question = { name };
        question.demandLoad = demandLoad;
        RunFunction("addons", "loadable", LoadableBody, &question);

        AddonAnswer answer = { question.answer != 0, KnownReason(question.reason), KnownReason(question.dependencyReason) };

        if (answer.reason) {
            answer.dependencyReason = EXT_ADDON_LOADABLE;
        } else if (!answer.isLoadable && !answer.dependencyReason) {
            answer.reason = EXT_ADDON_MISSING;
        }

        return answer;
    }

    bool LoadAddonWork(const char* name) {
        if (!s_source.load || !OnMainThread()) {
            return false;
        }

        Question question = { name };
        s_loading.push_back(name);
        RunFunction("addons", "load", LoadBody, &question);
        s_loading.pop_back();
        return question.answer != 0;
    }

    static void PushMetadataBody(lua_State* L, void*) {
        lua_pushstring(L, s_metadata.c_str());
    }

    void PushAddonMetadataWork(lua_State* L, const char* name, const char* key) {
        Question question = { name, key };

        if (s_source.metadata && OnMainThread()) {
            RunFunction("addons", "metadata", MetadataBody, &question);
        }

        // With the collector stopped: a finalizer that ran before the text is copied could ask for another one.
        if (!question.answer || !Guarded(L, PushMetadataBody, nullptr)) {
            lua_pushnil(L);
        }
    }

    static int ApiSetSource(const ext_addon_source* source) {
        if (!OnMainThread() || (source && source->struct_size < sizeof(ext_addon_source))) {
            return 0;
        }

        s_source = source ? *source : ext_addon_source{};
        g_addonSource = source != nullptr;
        return 1;
    }

    void AddonsForget() {
        StopServing();
        s_source = {};
        g_addonSource = false;
    }

    const ext_addons_api g_addons = {
        sizeof(ext_addons_api),
        EXT_ADDONS_VERSION,
        ApiSetSource,
    };
}
