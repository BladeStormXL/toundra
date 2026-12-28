#include "game/extensions/Common.h"
#include "engine/base/Coordinate.h"
#include "engine/event/CMouseEvent.h"
#include "engine/math/cmath.h"
#include "engine/math/CImVector.h"
#include "engine/math/geometry/CRect.h"
#include "engine/models/M2Model.h"
#include "engine/ui/animations/CSimpleAnim.h"
#include "engine/ui/animations/CSimpleAnimGroup.h"
#include "engine/ui/frames/CScriptObject.h"
#include "engine/ui/frames/CScriptRegion.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/ui/frames/CSimpleRender.h"
#include "engine/ui/frames/CSimpleTop.h"
#include "engine/ui/regions/CSimpleFont.h"
#include "engine/ui/regions/CSimpleRegion.h"
#include "engine/ui/regions/CSimpleTexture.h"
#include "engine/ui/script/FrameScript.h"
#include "engine/ui/widgets/CSimpleSlider.h"
#include "game/data/db2/CreatureLooks.h"
#include "game/ui/framework/WorldFrame.h"
#include "game/ui/model-frames/CharacterModelBase.h"
#include "game/ui/model-frames/TabardModelFrame.h"
#include "game/ui/tooltips/Tooltip.h"
#include "third-party/lua-5.1/src/lobject.h"
#include "third-party/lua-5.1/src/lstate.h"
#include "third-party/lua-5.1/src/ltable.h"
#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

// The table "widgets": numbers that stand for the objects behind the script tables, and what the script methods
// answer about them, read without a script.
//
// An object knows the slot of its number, so that its destructor ends the number with one test and an object nobody
// asked about pays nothing more.

namespace ExtensionTables {
    struct Widget {
        uint64_t number; // 0: the slot is free
        FrameScript_Object* object;
    };

    static std::vector<Widget> s_widgets;
    static std::vector<uint32_t> s_widgetsFree;

    static void (*s_ended)(uint64_t widget);

    // The number is dead and its slot is free. The object is half destroyed, or its context is gone: the DLL gets nothing
    // of a table until it returns, so nothing here changes under the caller and no script error can arise.
    static void TellEnded(uint64_t number) {
        const Refusing refusing;
        const Taint found = TaintSetAside();
        s_ended(number);
        TaintSet(found);
    }

    static void End(FrameScript_Object* object) {
        uint32_t slot = object->m_handle - 1;
        object->m_handle = 0;

        if (slot < s_widgets.size() && s_widgets[slot].object == object) {
            const uint64_t number = s_widgets[slot].number;
            s_widgets[slot] = { 0, nullptr };
            s_widgetsFree.push_back(slot);

            if (s_ended) {
                TellEnded(number);
            }
        }
    }

    static void EndAll() {
        for (Widget& widget : s_widgets) {
            if (widget.object) {
                widget.object->m_handle = 0;
            }
        }

        const std::vector<Widget> over = std::move(s_widgets);
        s_widgets.clear();
        s_widgetsFree.clear();

        if (!s_ended) {
            return;
        }

        for (const Widget& widget : over) {
            if (widget.number) {
                TellEnded(widget.number);
            }
        }
    }

    // The number of an object, a new one the first time.
    static uint64_t Give(FrameScript_Object* object) {
        if (object->m_handle) {
            return s_widgets[object->m_handle - 1].number;
        }

        size_t slot = s_widgetsFree.empty() ? s_widgets.size() : s_widgetsFree.back();
        uint64_t number = NewNumber(slot);

        if (!number) {
            return 0;
        }

        if (slot == s_widgets.size()) {
            s_widgets.push_back({ number, object });
        } else {
            s_widgetsFree.pop_back();
            s_widgets[slot] = { number, object };
        }

        object->m_handle = static_cast<uint32_t>(slot) + 1;
        return number;
    }

    uint64_t WidgetNumber(FrameScript_Object* object) {
        return object ? Give(object) : 0;
    }

    FrameScript_Object* WidgetObject(uint64_t number) {
        uint32_t slot = NumberSlot(number);
        return number && slot < s_widgets.size() && s_widgets[slot].number == number ? s_widgets[slot].object : nullptr;
    }

    // The object of a number that is still its own; null for every other number, and off the main thread.
    static FrameScript_Object* Find(uint64_t number) {
        if (!number || !OnMainThread() || !FrameScript_GetContext()) {
            return nullptr;
        }

        return WidgetObject(number);
    }

    // ---- What an object is. A font is not a script object as the others are: the two families share only their base.

    static CSimpleFont* Font(FrameScript_Object* object) {
        return object && object->IsA(CSimpleFont::GetObjectType()) ? static_cast<CSimpleFont*>(object) : nullptr;
    }

    static CScriptObject* Object(FrameScript_Object* object) {
        return object && object->IsA(CScriptObject::GetObjectType()) ? static_cast<CScriptObject*>(object) : nullptr;
    }

    static CScriptRegion* Region(FrameScript_Object* object) {
        return object && object->IsA(CScriptRegion::GetObjectType()) ? static_cast<CScriptRegion*>(static_cast<CScriptObject*>(object)) : nullptr;
    }

    static CSimpleFrame* Frame(FrameScript_Object* object) {
        return object && object->IsA(CSimpleFrame::GetObjectType()) ? static_cast<CSimpleFrame*>(static_cast<CScriptObject*>(object)) : nullptr;
    }

    // A texture or a font string: the regions that are drawn.
    static CSimpleRegion* Drawn(FrameScript_Object* object) {
        if (object && (object->IsA(CSimpleTexture::GetObjectType()) || object->IsA(CSimpleFontString::GetObjectType()))) {
            return static_cast<CSimpleRegion*>(static_cast<CScriptObject*>(object));
        }

        return nullptr;
    }

    CSimpleFrame* WidgetFrame(uint64_t number) {
        return Frame(Find(number));
    }

    CSimpleRegion* WidgetDrawn(uint64_t number) {
        return Drawn(Find(number));
    }

    CSimpleTexture* WidgetTexture(uint64_t number) {
        CSimpleRegion* region = WidgetDrawn(number);
        return region && region->IsA(CSimpleTexture::GetObjectType()) ? static_cast<CSimpleTexture*>(region) : nullptr;
    }

    CScriptRegion* WidgetRegion(uint64_t number) {
        return Region(Find(number));
    }

    CSimpleAnim* WidgetAnimation(uint64_t number) {
        FrameScript_Object* object = Find(number);
        return object && object->IsA(CSimpleAnim::GetObjectType()) ? static_cast<CSimpleAnim*>(object) : nullptr;
    }

    CSimpleAnimGroup* WidgetAnimationGroup(uint64_t number) {
        FrameScript_Object* object = Find(number);
        return object && object->IsA(CSimpleAnimGroup::GetObjectType()) ? static_cast<CSimpleAnimGroup*>(object) : nullptr;
    }

    // ---- The table

    static uint64_t ApiFromScript(void* state, int index) {
        lua_State* L = OfContext(state);

        if (!L || !StackIndex(L, index) || lua_type(L, index) != LUA_TTABLE) {
            return 0;
        }

        // Read in the table itself: no value is pushed, so no taint moves and no metamethod has a say.
        const Table* table = static_cast<const Table*>(lua_topointer(L, index));
        const TValue* value = luaH_getnum(const_cast<Table*>(table), 0);

        if (!ttislightuserdata(value) || !pvalue(value)) {
            return 0;
        }

        FrameScript_Object* object = static_cast<FrameScript_Object*>(pvalue(value));
        return Object(object) || Font(object) ? Give(object) : 0;
    }

    struct Push {
        FrameScript_Object* object;
        int ref;
        bool done;
    };

    // An object nobody asked the table of has none yet: it is made on the context, as for any script.
    static void TableBody(lua_State* context, void* user) {
        Push* push = static_cast<Push*>(user);

        if (lua_checkstack(context, 4)) {
            push->ref = push->object->GetLuaObjectRef();
            push->done = true;
        }
    }

    static void PushBody(lua_State* L, void* user) {
        Push* push = static_cast<Push*>(user);

        if (lua_checkstack(L, 1)) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, push->ref);
            push->done = true;
        }
    }

    static int ApiPush(void* state, uint64_t widget) {
        lua_State* L = OfContext(state);
        FrameScript_Object* object = Find(widget);

        if (!L || !object) {
            return 0;
        }

        Taint found = TaintNow();
        lua_State* context = FrameScript_GetContext();
        int top = lua_gettop(L);
        int contextTop = lua_gettop(context);
        Push push = { object, LUA_NOREF, false };
        bool made = Guarded(context, TableBody, &push) && push.done;
        push.done = false;

        if (!made || !Guarded(L, PushBody, &push) || !push.done) {
            // The memory ran out in the middle: stacks and taint as found.
            lua_settop(context, contextTop);
            lua_settop(L, top);
            TaintSet(found);
            return 0;
        }

        return 1;
    }

    static int ApiAlive(uint64_t widget) {
        return Find(widget) != nullptr;
    }

    static const char* ApiType(uint64_t widget) {
        FrameScript_Object* found = Find(widget);

        if (CSimpleFont* font = Font(found)) {
            return font->GetObjectTypeName();
        }

        CScriptObject* object = Object(found);
        return object ? object->GetObjectTypeName() : nullptr;
    }

    static int ApiIsType(uint64_t widget, const char* type) {
        FrameScript_Object* found = Find(widget);

        if (!type) {
            return 0;
        }

        if (CSimpleFont* font = Font(found)) {
            return font->IsA(type);
        }

        CScriptObject* object = Object(found);
        return object && object->IsA(type);
    }

    static const char* ApiName(uint64_t widget) {
        FrameScript_Object* object = Find(widget);
        const char* name = object ? object->GetName() : nullptr;
        return name && *name ? name : nullptr;
    }

    static uint64_t ApiParent(uint64_t widget) {
        CScriptObject* object = Object(Find(widget));
        CScriptObject* parent = object ? object->GetScriptObjectParent() : nullptr;
        return parent ? Give(parent) : 0;
    }

    static int ApiShown(uint64_t widget) {
        FrameScript_Object* object = Find(widget);

        if (CSimpleFrame* frame = Frame(object)) {
            return frame->m_isShown != 0;
        }

        CSimpleRegion* region = Drawn(object);
        return region && region->m_shown;
    }

    static int ApiVisible(uint64_t widget) {
        FrameScript_Object* object = Find(widget);

        if (CSimpleFrame* frame = Frame(object)) {
            return frame->IsVisible();
        }

        CSimpleRegion* region = Drawn(object);
        return region && region->m_visible;
    }

    static void ResizeBody(void* user) {
        static_cast<CScriptRegion*>(user)->Resize(1);
    }

    static int ApiRect(uint64_t widget, float* left, float* bottom, float* width, float* height) {
        CScriptRegion* region = Region(Find(widget));

        if (!region) {
            return 0;
        }

        if (region->IsResizePending()) {
            // The layout runs the scripts of the frames whose size changes: they may destroy anything, this region
            // included, and they run with their own taint. The client prepares each of these calls outside any
            // protected call, where a step of the collector could run a finalizer that raises: the collector is
            // stopped for the layout, and what the memory running out would raise is caught.
            GuardScripts(ResizeBody, region);
            region = Region(Find(widget));

            if (!region) {
                return 0;
            }
        }

        CRect rect = { 0.0f, 0.0f, 0.0f, 0.0f };

        if (!region->GetRect(&rect)) {
            return 0;
        }

        // The very operations of GetRect, in their order: the answers are the same to the last bit.
        float scale = 1.0f / region->m_layoutScale;

        if (left) {
            *left = DDCToNDCWidth(CoordinateGetAspectCompensation() * 1024.0f * scale * rect.minX);
        }

        if (bottom) {
            *bottom = DDCToNDCWidth(CoordinateGetAspectCompensation() * 1024.0f * scale * rect.minY);
        }

        if (width) {
            float size = rect.maxX - rect.minX;
            *width = DDCToNDCWidth(CoordinateGetAspectCompensation() * 1024.0f * scale * size);
        }

        if (height) {
            float size = rect.maxY - rect.minY;
            *height = DDCToNDCWidth(CoordinateGetAspectCompensation() * 1024.0f * scale * size);
        }

        return 1;
    }

    static float ApiScale(uint64_t widget) {
        CSimpleFrame* frame = Frame(Find(widget));
        return frame ? frame->m_layoutScale : 0.0f;
    }

    static float ApiAlpha(uint64_t widget) {
        FrameScript_Object* object = Find(widget);

        if (CSimpleFrame* frame = Frame(object)) {
            return static_cast<float>(frame->m_alpha / 255.0);
        }

        if (CSimpleRegion* region = Drawn(object)) {
            CImVector color;
            region->GetVertexColor(color);
            return color.a * ONE_OVER_255;
        }

        CSimpleFont* font = Font(object);
        return font ? font->m_color.a * 0.00392156f : 0.0f;
    }

    void WidgetsContextClosed() {
        ScriptTypesContextClosed();
        EndAll();
    }

    static uint64_t ApiMouseFocus() {
        if (!OnMainThread() || !FrameScript_GetContext() || !CSimpleTop::s_instance) {
            return 0;
        }

        return WidgetNumber(CSimpleTop::s_instance->m_mouseFocus);
    }

    static uint64_t ApiTooltipLine(uint64_t tooltip, uint32_t line, int right) {
        CSimpleFrame* frame = WidgetFrame(tooltip);

        if (!frame || !frame->IsA(CGTooltip::GetObjectType())) {
            return 0;
        }

        const CGTooltip* found = static_cast<const CGTooltip*>(frame);

        if (line < 1 || line > found->m_maxLines) {
            return 0;
        }

        return WidgetNumber((right ? found->m_rightStrings : found->m_leftStrings).m_data[line - 1]);
    }

    void (*g_tooltipSized)(uint64_t tooltip);

    // The tooltips whose size is being told, one inside the other: none is told again of its own.
    static std::vector<uint64_t> s_sizing;

    static void SizedBody(void* user) {
        g_tooltipSized(*static_cast<const uint64_t*>(user));
    }

    bool TooltipSizedWork(CGTooltip* tooltip) {
        if (!OnMainThread() || !FrameScript_GetContext()) {
            return true;
        }

        uint64_t number = WidgetNumber(tooltip);

        if (!number || std::find(s_sizing.begin(), s_sizing.end(), number) != s_sizing.end()) {
            return true;
        }

        s_sizing.push_back(number);
        RunFunction("widgets", "set_tooltip_sized", SizedBody, &number);
        s_sizing.pop_back();
        return WidgetObject(number) != nullptr;
    }

    static int ApiSetTooltipSized(void (*fn)(uint64_t tooltip)) {
        if (!OnMainThread()) {
            return 0;
        }

        g_tooltipSized = fn;
        return 1;
    }

    static int ApiSetEnded(void (*fn)(uint64_t widget)) {
        if (!OnMainThread()) {
            return 0;
        }

        s_ended = fn;
        return 1;
    }

    // ---- The buttons of the mouse

    static void (*s_mouseButton)(uint64_t widget, uint32_t button, int down);

    struct ButtonCall {
        uint64_t widget;
        uint32_t button;
        int down;
    };

    static void ButtonBody(void* user) {
        const ButtonCall* call = static_cast<const ButtonCall*>(user);
        s_mouseButton(call->widget, call->button, call->down);
    }

    // In the order the scripts count them.
    static constexpr std::array BUTTONS = { MOUSE_BUTTON_LEFT, MOUSE_BUTTON_RIGHT, MOUSE_BUTTON_MIDDLE, MOUSE_BUTTON_XBUTTON1, MOUSE_BUTTON_XBUTTON2 };

    // From 1; 0 for one past the fifth.
    static uint32_t ButtonNumber(MOUSEBUTTON button) {
        const auto found = std::ranges::find(BUTTONS, button);
        return found == BUTTONS.end() ? 0 : static_cast<uint32_t>(found - BUTTONS.begin()) + 1;
    }

    // The function may hide or destroy the frame, and close the context: the frame is then looked for by its number, never by
    // its address, which another one may have by now.
    static bool TellMouseButton(CSimpleTop* top, CSimpleFrame* receiver, const CMouseEvent& evt) {
        const uint32_t button = ButtonNumber(evt.button);

        if (!button || !OnMainThread() || !FrameScript_GetContext()) {
            return true;
        }

        const bool isOfWorld = top->IsMouseOfWorld(evt);

        if (isOfWorld) {
            receiver = CGWorldFrame::GetActive();
        }

        ButtonCall call = { WidgetNumber(receiver), button, evt.id == EVENT_MOUSE_DOWN };
        // What is dragged is dropped on the frame under the mouse.
        CSimpleFrame* const under = call.down ? nullptr : top->m_mouseFocus;
        const uint64_t underNumber = WidgetNumber(under);
        const uint32_t closed = ContextsClosed();
        const auto isGone = [=] { return ContextsClosed() != closed || CSimpleTop::s_instance != top; };
        RunFunction("widgets", "set_mouse_button", ButtonBody, &call);

        if (isGone()) {
            return false;
        }

        // Hidden and shown again, it is under the mouse still: it gets the drop, as it gets a click.
        if (under && !top->m_mouseFocus && WidgetObject(underNumber) == under && top->TakesMouse(under)) {
            top->m_mouseFocus = under;
            under->OnLayerCursorEnter(0);

            if (isGone()) {
                return false;
            }
        }

        // The world has the buttons while the mouse is hidden even if it is, or takes no mouse: the camera would turn for ever
        // without the release.
        return !receiver || (WidgetObject(call.widget) == receiver && (isOfWorld || top->TakesMouse(receiver)));
    }

    static int ApiSetMouseButton(void (*fn)(uint64_t widget, uint32_t button, int down)) {
        if (!OnMainThread()) {
            return 0;
        }

        s_mouseButton = fn;
        CSimpleTop::s_mouseButtonNotice = fn ? TellMouseButton : nullptr;
        return 1;
    }

    static int ApiSetMouse(uint64_t number, uint32_t flags, uint32_t buttons) {
        static_assert(EXT_MOUSE_NO_MOTION == CSimpleFrame::NO_MOTION && EXT_MOUSE_NO_CLICKS == CSimpleFrame::NO_CLICKS);
        CSimpleFrame* frame = WidgetFrame(number);

        if (!frame || (flags & ~(EXT_MOUSE_NO_MOTION | EXT_MOUSE_NO_CLICKS)) || buttons >> BUTTONS.size()) {
            return 0;
        }

        // Of every frame, not of the protected ones alone: a frame of an addon would choose which protected one below gets a
        // real click, button by button.
        if (TaintNow().tainted && !frame->m_simpleTop->m_allowProtectedActions) {
            frame->m_simpleTop->NotifyActionBlocked(frame);
            return EXT_DRAWING_BLOCKED;
        }

        uint32_t passed = 0;

        for (size_t i = 0; i < BUTTONS.size(); i++) {
            passed |= buttons >> i & 1 ? BUTTONS[i] : 0;
        }

        frame->SetMouseApart(flags, passed);
        return 1;
    }

    // Every frame takes all of the mouse again.
    static void ForgetMouse() {
        if (!CSimpleFrame::s_mouseApartFrames || !CSimpleTop::s_instance) {
            return;
        }

        auto& frames = CSimpleTop::s_instance->m_frames;

        for (CSimpleFrame* frame = frames.Head(); frame; frame = frames.Next(frame)) {
            frame->SetMouseApart(0, 0);
        }
    }

    // The press is over too when the slider lost the mouse to a script: no release comes to clear its mark then.
    static int ApiThumbHeld(uint64_t slider) {
        CSimpleFrame* frame = WidgetFrame(slider);

        if (!frame || !frame->IsA(CSimpleSlider::GetObjectType())) {
            return 0;
        }

        return static_cast<const CSimpleSlider*>(frame)->m_buttonDown && frame->m_simpleTop->m_mouseCapture == frame;
    }

    // ---- The models of a window

    // The frame that shows creatures and players. The one of the guild tabards shows the player alone.
    static CGCharacterModelBase* ModelFrame(FrameScript_Object* object) {
        CSimpleFrame* frame = Frame(object);
        return frame && frame->IsA(CGCharacterModelBase::GetObjectType()) && !frame->IsA(CGTabardModelFrame::GetObjectType()) ? static_cast<CGCharacterModelBase*>(frame) : nullptr;
    }

    static void ModelBody(void* user) {
        (*static_cast<const std::function<void()>*>(user))();
    }

    // A model that is read already has its camera at once, and runs the OnUpdateModel of its frame for it: as ApiRect.
    // False: the memory ran out, or the context closed inside.
    static bool ChangeModel(const std::function<void()>& change) {
        return GuardScripts(ModelBody, const_cast<std::function<void()>*>(&change));
    }

    static int ApiSetModelDisplay(uint64_t widget, uint32_t display) {
        CGCharacterModelBase* frame = ModelFrame(Find(widget));

        if (!frame || (display && !CreatureLooks::Find(static_cast<int32_t>(display)))) {
            return 0;
        }

        return ChangeModel([=] { frame->SetDisplay(display); }) ? 1 : 0;
    }

    // The class and the numbers of a look are bytes in the messages of a server, and the caches of the looks count on it.
    static uint32_t ByteOf(uint32_t number) {
        return number <= UINT8_MAX ? number : 0;
    }

    std::unique_ptr<ModelOutfit> OutfitOf(const ext_model_outfit& given) {
        if (given.struct_size < sizeof(ext_model_outfit) || !CreatureLooks::Find(static_cast<int32_t>(given.display))) {
            return nullptr;
        }

        std::unique_ptr<ModelOutfit> outfit = std::make_unique<ModelOutfit>();
        outfit->displayId = given.display;
        CharacterPreferences& look = outfit->outfit.look;
        look.m_raceID = given.race;
        look.m_sexID = given.sex;
        look.m_classId = ByteOf(given.class_id);
        look.m_skinID = ByteOf(given.skin);
        look.m_faceId = ByteOf(given.face);
        look.m_hairStyleId = ByteOf(given.hair_style);
        look.m_hairColorId = ByteOf(given.hair_colour);
        look.m_facialHairId = ByteOf(given.facial_hair);
        std::ranges::copy(given.items, outfit->outfit.items.begin());
        return outfit->outfit.IsKnown() ? std::move(outfit) : nullptr;
    }

    static int ApiSetModelOutfit(uint64_t widget, const ext_model_outfit* given) {
        CGCharacterModelBase* frame = ModelFrame(Find(widget));
        std::unique_ptr<ModelOutfit> outfit = frame && given ? OutfitOf(*given) : nullptr;

        if (!frame || (given && !outfit)) {
            return 0;
        }

        return ChangeModel([&] { frame->SetOutfit(std::move(outfit)); }) ? 1 : 0;
    }

    static int ApiSetModelAnimation(uint64_t widget, int32_t animation, int32_t variation) {
        CGCharacterModelBase* frame = ModelFrame(Find(widget));

        // Both are numbers of 16 bits in the files.
        if (!frame || animation < -1 || animation > UINT16_MAX || variation < -1 || variation > UINT16_MAX) {
            return 0;
        }

        if (animation == -1) {
            frame->HoldAnimation(std::nullopt);
        } else {
            frame->HoldAnimation(HeldAnimation{ static_cast<uint16_t>(animation), variation == -1 ? M2_RANDOM_VARIATION : static_cast<uint32_t>(variation) });
        }

        return 1;
    }

    static int ApiKeepModel(uint64_t widget, int on) {
        CGCharacterModelBase* frame = ModelFrame(Find(widget));
        return frame && ChangeModel([=] { frame->KeepModel(on != 0); }) ? 1 : 0;
    }

    void (*g_modelReady)(uint64_t widget);

    // The frames that got a model nobody was told of yet, each once.
    static std::vector<uint64_t> s_modelsAwaited;

    static void AwaitModel(uint64_t number) {
        if (std::ranges::find(s_modelsAwaited, number) == s_modelsAwaited.end()) {
            s_modelsAwaited.push_back(number);
        }
    }

    void ModelPutWork(CGCharacterModelBase* frame) {
        if (!OnMainThread() || !FrameScript_GetContext() || !ModelFrame(frame)) {
            return;
        }

        if (const uint64_t number = WidgetNumber(frame)) {
            AwaitModel(number);
        }
    }

    static void ReadyBody(void* user) {
        g_modelReady(*static_cast<const uint64_t*>(user));
    }

    // After the network, the files read and the scripts of the frame, any of which may finish a model: it is told before the
    // interface draws it.
    static void ModelsReady() {
        const Taint found = TaintSetAside();

        // The function may put other models, in this frame or in another, take them away, and give another function.
        for (uint64_t number : std::vector<uint64_t>(s_modelsAwaited)) {
            CGCharacterModelBase* frame = ModelFrame(WidgetObject(number));

            if (frame && frame->m_model && !frame->IsModelReady()) {
                continue;
            }

            std::erase(s_modelsAwaited, number);

            if (frame && frame->m_model && g_modelReady) {
                RunFunction("widgets", "set_model_ready", ReadyBody, &number);
            }
        }

        TaintSet(found);
    }

    static int ApiSetModelReady(void (*fn)(uint64_t widget)) {
        if (!OnMainThread()) {
            return 0;
        }

        g_modelReady = fn;
        CSimpleTop::s_beforeDrawing = fn ? ModelsReady : nullptr;

        if (!fn) {
            s_modelsAwaited.clear();
        }

        return 1;
    }

    // What the DLL gave the model frames, all widgets that still have their numbers.
    static void ForgetModels() {
        for (size_t slot = 0; FrameScript_GetContext() && slot < s_widgets.size(); slot++) {
            if (CGCharacterModelBase* frame = ModelFrame(s_widgets[slot].object)) {
                ChangeModel([=] { frame->ForgetGiven(); });
            }
        }
    }

    void WidgetsForget() {
        StopServing();
        g_modelReady = nullptr;
        CSimpleTop::s_beforeDrawing = nullptr;
        s_modelsAwaited.clear();
        ForgetModels();
        g_tooltipSized = nullptr;
        CSimpleTop::s_mouseButtonNotice = nullptr;
        s_mouseButton = nullptr;
        ForgetMouse();
        s_ended = nullptr;
        ScriptTypesForget();
        EndAll();
    }

    void WidgetsPublish() {
        FrameScript_Object::s_handleEnd = End;
    }

    const ext_widgets_api g_widgets = {
        sizeof(ext_widgets_api),
        EXT_WIDGETS_VERSION,
        ApiFromScript,
        ApiPush,
        ApiAlive,
        ApiType,
        ApiIsType,
        ApiName,
        ApiParent,
        ApiShown,
        ApiVisible,
        ApiRect,
        ApiScale,
        ApiAlpha,
        ApiMouseFocus,
        ApiTooltipLine,
        ApiSetTooltipSized,
        ApiSetEnded,
        ApiSetModelDisplay,
        ApiSetModelOutfit,
        ApiSetModelAnimation,
        ApiSetModelReady,
        ApiKeepModel,
        ApiSetMouseButton,
        ApiThumbHeld,
        ApiDeclareScript,
        ApiRunScript,
        ApiSetMouse,
    };
}
