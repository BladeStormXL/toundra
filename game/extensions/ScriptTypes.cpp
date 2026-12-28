#include "game/extensions/Common.h"
#include "engine/storm/storm.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/ui/script/FrameScript.h"
#include "third-party/lua-5.1/src/llex.h"
#include <algorithm>
#include <cctype>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The part of the table "widgets" about script types: names an extension declares, which the scripts then use as those of the
// client on the frames of a kind, and the call of such a script. What a frame runs for them is kept with the frame.

namespace ExtensionTables {
    // A kind of frame, the one it comes from, and the script types it adds, without those no declared name can have.
    struct FrameKind {
        const char* name;
        const char* from;
        std::vector<const char*> scripts;
    };

    static std::span<const FrameKind> Kinds() {
        static const std::vector<FrameKind> s_kinds = {
            { "Frame", nullptr, { "OnEvent", "OnLoad", "OnSizeChanged", "OnUpdate", "OnShow", "OnHide", "OnEnter", "OnLeave", "OnMouseDown", "OnMouseUp", "OnMouseWheel", "OnDragStart", "OnDragStop", "OnReceiveDrag", "OnChar", "OnKeyDown", "OnKeyUp", "OnAttributeChanged", "OnEnable", "OnDisable" } },
            { "Button", "Frame", { "OnClick", "OnDoubleClick" } },
            { "CheckButton", "Button", {} },
            { "ColorSelect", "Frame", { "OnColorSelect" } },
            { "Cooldown", "Frame", {} },
            { "EditBox", "Frame", { "OnEnterPressed", "OnEscapePressed", "OnSpacePressed", "OnTabPressed", "OnTextChanged", "OnTextSet", "OnCursorChanged", "OnInputLanguageChanged", "OnEditFocusGained", "OnEditFocusLost", "OnCharComposition" } },
            { "GameTooltip", "Frame", { "OnTooltipSetDefaultAnchor", "OnTooltipCleared", "OnTooltipAddMoney", "OnTooltipSetUnit", "OnTooltipSetItem", "OnTooltipSetSpell", "OnTooltipSetQuest", "OnTooltipSetAchievement", "OnTooltipSetEquipmentSet", "OnTooltipSetFrameStack" } },
            { "MessageFrame", "Frame", {} },
            { "Minimap", "Frame", {} },
            { "Model", "Frame", { "OnUpdateModel", "OnAnimFinished" } },
            { "PlayerModel", "Model", {} },
            { "DressUpModel", "PlayerModel", {} },
            { "TabardModel", "PlayerModel", {} },
            { "MovieFrame", "Frame", { "OnMovieFinished", "OnMovieShowSubtitle", "OnMovieHideSubtitle" } },
            { "QuestPOIFrame", "Frame", {} },
            { "ScrollFrame", "Frame", { "OnHorizontalScroll", "OnVerticalScroll", "OnScrollRangeChanged" } },
            { "ScrollingMessageFrame", "Frame", { "OnHyperlinkEnter", "OnHyperlinkLeave", "OnHyperlinkClick", "OnMessageScrollChanged" } },
            { "SimpleHTML", "Frame", { "OnHyperlinkEnter", "OnHyperlinkLeave", "OnHyperlinkClick" } },
            { "Slider", "Frame", { "OnValueChanged", "OnMinMaxChanged" } },
            { "StatusBar", "Frame", { "OnValueChanged", "OnMinMaxChanged" } },
        };
        return s_kinds;
    }

    static bool IsSame(const char* a, const char* b) {
        return !SStrCmpI(a, b, STORM_MAX_STR);
    }

    static const FrameKind* KindOf(const char* name) {
        const auto found = std::ranges::find_if(Kinds(), [name](const FrameKind& kind) { return name && IsSame(kind.name, name); });
        return found == Kinds().end() ? nullptr : &*found;
    }

    static bool ComesFrom(const FrameKind* kind, const FrameKind* from) {
        while (kind && kind != from) {
            kind = KindOf(kind->from);
        }

        return kind != nullptr;
    }

    // Whether some frame of this kind has a script of the client with this name: by its kind, one that kind comes from, or one
    // that comes from it.
    static bool IsOfClient(const FrameKind* kind, const char* name) {
        return std::ranges::any_of(Kinds(), [=](const FrameKind& other) {
            return (ComesFrom(kind, &other) || ComesFrom(&other, kind)) && std::ranges::any_of(other.scripts, [name](const char* script) { return IsSame(script, name); });
        });
    }

    struct ScriptType {
        const char* name; // One of s_names.
        std::string arguments;
        std::string wrapper; // What the client makes a function of an XML body with.
        std::vector<const FrameKind*> kinds;
    };

    struct NameLess {
        bool operator()(const std::string& a, const std::string& b) const {
            return SStrCmpI(a.c_str(), b.c_str(), STORM_MAX_STR) < 0;
        }
    };

    static std::set<std::string, NameLess> s_names; // The frames keep pointers to its texts: nothing is ever removed.
    static std::vector<ScriptType> s_declared;      // For the next load.
    static std::vector<ScriptType> s_served;        // Those of the interface in place.

    static const size_t LONGEST_NAME = 63;
    static const size_t LONGEST_ARGUMENTS = 255;
    static const int MOST_ARGUMENTS = 99; // The client writes the number of an argument with two digits, in "arg1" and the next.

    static bool IsWordByte(char c) {
        return std::isalnum(static_cast<uint8_t>(c)) || c == '_';
    }

    static bool IsScriptName(std::string_view name) {
        return name.size() > 2 && name.size() <= LONGEST_NAME && name.starts_with("On") && std::ranges::all_of(name, [](char c) { return std::isalnum(static_cast<uint8_t>(c)) != 0; });
    }

    // A name a Lua function can give an argument.
    static bool IsArgument(std::string_view name) {
        if (name.empty() || std::isdigit(static_cast<uint8_t>(name[0])) || !std::ranges::all_of(name, IsWordByte)) {
            return false;
        }

        return std::ranges::none_of(std::span(luaX_tokens, NUM_RESERVED), [name](const char* word) { return name == word; });
    }

    // "self", then the others, each after a comma alone.
    static bool AreArguments(std::string_view text) {
        if (text.size() > LONGEST_ARGUMENTS || text.substr(0, text.find(',')) != "self") {
            return false;
        }

        while (true) {
            const size_t comma = text.find(',');

            if (!IsArgument(text.substr(0, comma))) {
                return false;
            }

            if (comma == std::string_view::npos) {
                return true;
            }

            text.remove_prefix(comma + 1);
        }
    }

    static ScriptType* TypeOf(std::vector<ScriptType>& types, const char* name) {
        const auto found = std::ranges::find_if(types, [name](const ScriptType& type) { return IsSame(type.name, name); });
        return found == types.end() ? nullptr : &*found;
    }

    // The type of this name in the interface in place, when the frame is of one of its kinds.
    static const ScriptType* TypeFor(CSimpleFrame* frame, const char* name) {
        const ScriptType* type = TypeOf(s_served, name);
        return type && std::ranges::any_of(type->kinds, [frame](const FrameKind* kind) { return frame->IsA(kind->name); }) ? type : nullptr;
    }

    static FrameScript_Object::ScriptIx* ScriptOf(CSimpleFrame* frame, const ScriptType& type) {
        const auto found = std::ranges::find(frame->m_declaredScripts, type.name, &CSimpleFrame::DeclaredScript::type);
        return found == frame->m_declaredScripts.end() ? nullptr : &found->script;
    }

    static FrameScript_Object::ScriptIx* FindDeclared(CSimpleFrame* frame, const char* name, FrameScript_Object::ScriptData& data) {
        const ScriptType* type = TypeFor(frame, name);

        if (!type) {
            return nullptr;
        }

        data.m_wrapper = type->wrapper.c_str();

        if (FrameScript_Object::ScriptIx* script = ScriptOf(frame, *type)) {
            return script;
        }

        if (data.m_isRead) {
            static FrameScript_Object::ScriptIx s_none;
            return &s_none;
        }

        return &frame->m_declaredScripts.emplace_front(type->name).script;
    }

    int ApiDeclareScript(const char* kindName, const char* name, const char* arguments) {
        const FrameKind* kind = KindOf(kindName);
        const std::string taken = arguments ? arguments : "self";

        if (!OnMainThread() || !kind || !name || !IsScriptName(name) || !AreArguments(taken) || IsOfClient(kind, name)) {
            return 0;
        }

        ScriptType* type = TypeOf(s_declared, name);

        if (!type) {
            s_declared.push_back({ s_names.emplace(name).first->c_str(), taken, "return function(" + taken + ") %s end", {} });
            type = &s_declared.back();
        } else if (type->arguments != taken) {
            // The function made of an XML body is shared by all the frames of a template, whatever their kind.
            return 0;
        }

        if (std::ranges::find(type->kinds, kind) == type->kinds.end()) {
            type->kinds.push_back(kind);
        }

        RefreshLoadWork();
        return 1;
    }

    struct ScriptCall {
        CSimpleFrame* frame;
        const FrameScript_Object::ScriptIx* script;
        int count;
    };

    static void ScriptBody(void* user) {
        const ScriptCall* call = static_cast<const ScriptCall*>(user);
        call->frame->RunScript(*call->script, call->count, nullptr);
    }

    int ApiRunScript(uint64_t widget, const char* name, int count) {
        lua_State* L = OnMainThread() ? FrameScript_GetContext() : nullptr;

        if (!L || count < 0 || count > lua_gettop(L)) {
            return 0;
        }

        const int rest = lua_gettop(L) - count;
        CSimpleFrame* frame = WidgetFrame(widget);
        const ScriptType* type = frame && !frame->IsDeleted() && name && count <= MOST_ARGUMENTS ? TypeFor(frame, name) : nullptr;
        const FrameScript_Object::ScriptIx* script = type ? ScriptOf(frame, *type) : nullptr;
        const uint32_t closed = ContextsClosed();
        bool isRun = false;

        if (script && script->m_luaRef > 0) {
            // The script may destroy the frame, and what it runs with it: nothing of them is looked at after.
            ScriptCall call = { frame, script, count };
            isRun = GuardScripts(ScriptBody, &call);
        }

        if (closed == ContextsClosed()) {
            lua_settop(L, rest);
        }

        return isRun ? 1 : 0;
    }

    bool AreScriptsDeclared() {
        return !s_declared.empty();
    }

    void ScriptTypesServe() {
        s_served = s_declared;
        CSimpleFrame::s_findDeclaredScript = s_served.empty() ? nullptr : FindDeclared;
    }

    void ScriptTypesContextClosed() {
        s_served.clear();
        CSimpleFrame::s_findDeclaredScript = nullptr;
    }

    // The interface in place keeps its types, so that its scripts go on without an error: nobody runs them any more.
    void ScriptTypesForget() {
        s_declared.clear();
        RefreshLoadWork();
    }
}
