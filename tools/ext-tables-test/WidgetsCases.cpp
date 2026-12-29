// What the table "widgets" tells of the buttons of the mouse and of a slider that is held, and the frames that let a part of the
// mouse past them: real presses, given to the object that shares the mouse out between the frames as the window of the client
// gives them, on a graphics device that draws nothing. No game runs, as on the login screens.
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "engine/base/Coordinate.h"
#include "engine/blizzard-core/files/StorageFiles.h"
#include "engine/event/CMouseEvent.h"
#include "engine/event/Types.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/ui/frames/SimpleFrameScript.h"
#include "engine/ui/regions/CSimpleTexture.h"
#include "engine/ui/script/FrameScript.h"
#include "engine/ui/xml/FrameXML.h"
#include "game/extensions/Common.h"
#include "tools/casc-test/BuiltStorage.h"
#include "tools/ext-tables-test/Checks.h"
#include "tools/ext-tables-test/Scripts.h"
#include "tools/ext-tables-test/SilentDevice.h"

// The window of the client reaches these functions through the queue of events.
#define private public
#include "engine/ui/frames/CSimpleTop.h"
#undef private

namespace {

const ext_widgets_api& s_widgets = ExtensionTables::g_widgets;

std::function<void(uint64_t, uint32_t, int)> s_onButton;

void OnButton(uint64_t widget, uint32_t button, int down) {
    s_onButton(widget, button, down);
}

int IsHeld(lua_State* L) {
    lua_pushnumber(L, s_widgets.thumb_held(s_widgets.from_script(L, 1)));
    return 1;
}

CSimpleFrame* FrameOf(const char* name) {
    return ExtensionTables::WidgetFrame(WidgetOfGlobal(name));
}

/// Frames of 100 by 100 in a root of 500 by 500, which write in LOG what they get of the mouse.
class Screen {
    public:
    Screen() : m_found(g_theGxDevicePtr) {
        g_theGxDevicePtr = &m_device;
        this->Open();
    }

    Screen(const Screen&) = delete;
    Screen& operator=(const Screen&) = delete;

    ~Screen() {
        CHECK(Number("ERRS") == -12345);
        this->Close();
        g_theGxDevicePtr = m_found;
    }

    void Open() {
        m_top = new (__FILE__, __LINE__) CSimpleTop();
        RegisterSimpleFrameScriptMethods();
        FrameXML_RegisterDefault();
        FrameScript_RegisterFunction("IsHeld", IsHeld);
        Run(R"(ERRS, ERR, LOG = nil, nil, ''
            Root = CreateFrame('Frame', 'Root') Root:SetPoint('BOTTOMLEFT', 0, 0) Root:SetWidth(500) Root:SetHeight(500)
            function Make(kind, name, x, y, level)
                local frame = CreateFrame(kind, name, Root)
                frame:SetPoint('BOTTOMLEFT', Root, 'BOTTOMLEFT', x, y) frame:SetWidth(100) frame:SetHeight(100) frame:SetFrameLevel(level)
                frame:EnableMouse(true)
                frame:SetScript('OnMouseDown', function(self, button) LOG = LOG .. name .. '+' .. button .. ' ' end)
                frame:SetScript('OnMouseUp', function(self, button) LOG = LOG .. name .. '-' .. button .. ' ' end)
                if kind == 'Button' then frame:SetScript('OnClick', function() LOG = LOG .. name .. '! ' end) end
                return frame
            end)");
    }

    void Close() {
        delete m_top;
        m_top = nullptr;
        UnregisterSimpleFrameScriptMethods();
        FrameXML_FreeHashNodes();
        FrameXML_ClearFactories();
    }

    /// Moves the mouse, as the client does at the start of its next frame. The name of what is under it.
    std::string Move(float x, float y) {
        // The frames made since have no place before.
        this->Next();
        const CRect& root = FrameOf("Root")->m_rect;
        const float unit = (root.maxX - root.minX) / 500.0f;
        DDCToNDC(root.minX + x * unit, root.minY + y * unit, &m_top->m_mousePosition.x, &m_top->m_mousePosition.y);
        return this->Next();
    }

    std::string Next() {
        m_top->m_checkFocus = 1;
        m_top->OnLayerUpdate(0.01f);
        return m_top->m_mouseFocus ? m_top->m_mouseFocus->GetName() : "none";
    }

    /// 0: a frame, or somebody else, took it.
    int Press(MOUSEBUTTON button, MOUSEMODE mode = MOUSE_MODE_NORMAL) {
        m_held |= button;
        const EVENT_DATA_MOUSE data = this->Data(button, mode);
        return CSimpleTop::OnMouseDown(&data, m_top);
    }

    int Release(MOUSEBUTTON button, MOUSEMODE mode = MOUSE_MODE_NORMAL) {
        m_held &= ~static_cast<uint32_t>(button);
        const EVENT_DATA_MOUSE data = this->Data(button, mode);
        return CSimpleTop::OnMouseUp(&data, m_top);
    }

    CSimpleTop* m_top = nullptr;

    private:
    EVENT_DATA_MOUSE Data(MOUSEBUTTON button, MOUSEMODE mode) const {
        EVENT_DATA_MOUSE data = m_top->m_mousePosition;
        data.mode = mode;
        data.button = button;
        data.buttonState = m_held;
        return data;
    }

    CGxDevice* m_found;
    SilentDevice m_device;
    uint32_t m_held = 0;
};

/// What the frames wrote since the last time.
std::string Log() {
    std::string log = String("LOG");
    Run("LOG = ''");
    return log;
}

void ToldCases() {
    Case("widgets: the buttons of the mouse are told");
    Screen screen;
    Run("Make('Frame', 'Low', 100, 100, 1) Make('Button', 'High', 250, 100, 1)");
    CHECK(screen.Move(150, 150) == "Low" && screen.Press(MOUSE_BUTTON_LEFT) == 0 && screen.Release(MOUSE_BUTTON_LEFT) == 0 && Log() == "Low+LeftButton Low-LeftButton ");

    // Before the frame gets it, without the taint of what runs, and the same frame gets it.
    std::string told;
    s_onButton = [&](uint64_t widget, uint32_t button, int down) {
        const char* name = s_widgets.name(widget);
        told += std::string(name ? name : "none") + (down ? "+" : "-") + std::to_string(button) + " ";
        CHECK(!ExtensionTables::TaintNow().tainted && s_widgets.alive(widget) == (widget != 0));
        Run("LOG = LOG .. 'told '");
    };
    CHECK(s_widgets.set_mouse_button(OnButton) == 1 && CSimpleTop::s_mouseButtonNotice);
    std::thread([] { CHECK(s_widgets.set_mouse_button(nullptr) == 0); }).join();
    CHECK(screen.Press(MOUSE_BUTTON_LEFT) == 0);
    screen.Move(300, 150);
    CHECK(screen.Release(MOUSE_BUTTON_LEFT) == 0 && told == "Low+1 Low-1 " && Log() == "told Low+LeftButton told Low-LeftButton ");

    // Over nothing: nobody, and the press goes on to whoever else wants it.
    told.clear();
    CHECK(screen.Move(450, 450) == "none" && screen.Press(MOUSE_BUTTON_RIGHT) == 1 && screen.Release(MOUSE_BUTTON_RIGHT) == 1 && told == "none+2 none-2 " && Log() == "told told ");

    // The five buttons, and a sixth nobody is told of.
    told.clear();
    CHECK(screen.Move(150, 150) == "Low");

    for (const MOUSEBUTTON button : { MOUSE_BUTTON_MIDDLE, MOUSE_BUTTON_XBUTTON1, MOUSE_BUTTON_XBUTTON2, MOUSE_BUTTON_XBUTTON3 }) {
        CHECK(screen.Press(button) == 0 && screen.Release(button) == 0);
    }

    CHECK(told == "Low+3 Low-3 Low+4 Low-4 Low+5 Low-5 ");

    // A second one while the first is held goes where the first went, wherever the mouse is.
    told.clear();
    Log();
    screen.Press(MOUSE_BUTTON_LEFT);
    CHECK(screen.Move(300, 150) == "High" && screen.Press(MOUSE_BUTTON_RIGHT) == 0 && screen.Release(MOUSE_BUTTON_LEFT) == 0 && screen.Release(MOUSE_BUTTON_RIGHT) == 0);
    CHECK(told == "Low+1 Low+2 Low-1 Low-2 " && Log() == "told Low+LeftButton told Low+RightButton told Low-LeftButton told Low-RightButton ");

    // A click of a script is no button of the mouse; one of the mouse is whole.
    told.clear();
    Run("High:Click()");
    CHECK(told.empty() && Log() == "High! " && screen.Press(MOUSE_BUTTON_LEFT) == 0 && screen.Release(MOUSE_BUTTON_LEFT) == 0 && told == "High+1 High-1 " && Log() == "told High+LeftButton told High-LeftButton High! ");

    // While the mouse is hidden the game has the buttons, unless a frame got a press before. There is no world here.
    told.clear();
    static int s_given;
    s_given = 0;
    screen.m_top->m_mouseButtonCallback = [](CMouseEvent*, bool) { s_given++; return 1; };
    CHECK(screen.Press(MOUSE_BUTTON_LEFT, MOUSE_MODE_RELATIVE) == 0 && screen.Release(MOUSE_BUTTON_LEFT, MOUSE_MODE_RELATIVE) == 0 && s_given == 2 && told == "none+1 none-1 " && Log() == "told told ");
    screen.m_top->m_mouseButtonCallback = [](CMouseEvent*, bool) { s_given++; return 0; };
    CHECK(screen.Press(MOUSE_BUTTON_LEFT) == 0 && s_given == 3 && screen.Release(MOUSE_BUTTON_LEFT, MOUSE_MODE_RELATIVE) == 0 && s_given == 3 && told == "none+1 none-1 High+1 High-1 ");
    screen.m_top->m_mouseButtonCallback = nullptr;

    // An error that leaves the function is caught: the press goes on.
    Log();
    ClearLog();
    s_onButton = [](uint64_t, uint32_t, int) { ExtensionTables::g_lua.error(FrameScript_GetContext(), "left the function"); };
    CHECK(screen.Press(MOUSE_BUTTON_LEFT) == 0 && screen.Release(MOUSE_BUTTON_LEFT) == 0 && Log() == "High+LeftButton High-LeftButton High! " && Logged("a script error left the function of set_mouse_button") == 2);
    CHECK(s_widgets.set_mouse_button(nullptr) == 1 && !CSimpleTop::s_mouseButtonNotice);
}

/// What a right press does is settled before it is told: the cursor is emptied, or the frame gets it.
void CursorCases() {
    Case("widgets: a press that only empties the cursor");
    Screen screen;
    Run("Make('Button', 'Slot', 100, 100, 1)");
    static bool s_isCursorFull;
    screen.m_top->m_emptiesCursorCallback = [](const CMouseEvent& evt) { return evt.button == MOUSE_BUTTON_RIGHT && s_isCursorFull; };
    screen.m_top->m_mouseButtonCallback = [](CMouseEvent*, bool emptiesCursor) {
        s_isCursorFull = s_isCursorFull && !emptiesCursor;
        return emptiesCursor ? 1 : 0;
    };
    CHECK(s_widgets.set_mouse_button(OnButton) == 1 && screen.Move(150, 150) == "Slot");

    for (const bool isFull : { true, false }) {
        s_isCursorFull = isFull;
        s_onButton = [&](uint64_t widget, uint32_t, int down) {
            CHECK(widget == (down || !isFull ? WidgetOfGlobal("Slot") : 0));

            if (down) {
                s_isCursorFull = !isFull;
            }
        };
        CHECK(screen.Press(MOUSE_BUTTON_RIGHT) == 0 && screen.Release(MOUSE_BUTTON_RIGHT) == (isFull ? 1 : 0));
        CHECK(Log() == (isFull ? "" : "Slot+RightButton Slot-RightButton ") && s_isCursorFull == !isFull);
    }

    s_widgets.set_mouse_button(nullptr);
}

/// What is dragged goes to the frame found under the mouse at the release, or to nobody.
void DropCases() {
    Case("widgets: a drop goes to the frame it was meant for, or to nobody");
    Screen screen;
    Run(R"(Make('Button', 'Bag', 100, 100, 1):RegisterForDrag('LeftButton') Make('Button', 'Slot', 300, 100, 1) Make('Button', 'Under', 300, 100, 0)
        for _, frame in ipairs({ Slot, Under }) do frame:SetScript('OnReceiveDrag', function(self) LOG = LOG .. 'dropped on ' .. self:GetName() end) end)");
    CHECK(s_widgets.set_mouse_button(OnButton) == 1);
    const auto drop = [&](const char* doing) {
        s_onButton = [=](uint64_t, uint32_t, int down) {
            if (!down) {
                Run(doing);
            }
        };
        CHECK(screen.Move(150, 150) == "Bag" && screen.Press(MOUSE_BUTTON_LEFT) == 0 && screen.Move(350, 150) == "Slot");
        Log();
        CHECK(screen.Release(MOUSE_BUTTON_LEFT) == 0);
        const std::string log = Log();
        Run("Slot:Show()");
        return log;
    };
    CHECK(drop("") == "dropped on Slot");
    CHECK(drop("Slot:Hide() Slot:Show()") == "dropped on Slot");
    CHECK(drop("Slot:Hide()") == "");
    s_widgets.set_mouse_button(nullptr);
}

/// What is done as a press is told gives the click to nobody else.
void KeptCases() {
    Case("widgets: a press goes to the frame it was meant for, or to nobody");
    Screen screen;
    Run("Make('Button', 'Safe', 100, 100, 1) Make('Button', 'Cover', 100, 100, 5)");
    FrameOf("Safe")->SetProtected();
    screen.m_top->m_allowProtectedActions = 0;
    CHECK(s_widgets.set_mouse_button(OnButton) == 1 && screen.Move(150, 150) == "Cover");
    std::string doing;
    bool isPress = true;
    s_onButton = [&](uint64_t, uint32_t, int down) {
        if ((down != 0) == isPress) {
            Run(doing);
        }
    };

    // Hidden, or no longer taking the mouse: the button below, that an addon cannot press in a fight, gets nothing of it.
    for (const char* const away : { "Cover:Hide()", "Cover:EnableMouse(false)" }) {
        doing = away;
        CHECK(screen.Press(MOUSE_BUTTON_LEFT) == 0 && Log().empty() && screen.Next() == "Safe" && screen.Release(MOUSE_BUTTON_LEFT) == 1 && Log().empty());
        // The next press is another one: the player sees the button.
        doing = "";
        CHECK(screen.Press(MOUSE_BUTTON_LEFT) == 0 && screen.Release(MOUSE_BUTTON_LEFT) == 0 && Log() == "Safe+LeftButton Safe-LeftButton Safe! ");
        Run("Cover:Show() Cover:EnableMouse(true)");
        CHECK(screen.Next() == "Cover");
    }

    // The frame that holds the mouse goes at a second press, which the client would give to the one below.
    screen.Press(MOUSE_BUTTON_LEFT);
    doing = "Cover:Hide()";
    CHECK(screen.Press(MOUSE_BUTTON_RIGHT) == 0 && Log() == "Cover+LeftButton " && !screen.m_top->m_mouseCapture);
    CHECK(screen.Release(MOUSE_BUTTON_RIGHT) == 1 && screen.Release(MOUSE_BUTTON_LEFT) == 1 && Log().empty());
    Run("Cover:Show()");

    // Hidden and shown again, and covered by another: it is there, and gets its click whole.
    CHECK(screen.Next() == "Cover");
    doing = "Cover:Hide() Cover:Show() Make('Button', 'Above', 100, 100, 9)";
    CHECK(screen.Press(MOUSE_BUTTON_LEFT) == 0 && Log() == "Cover+LeftButton " && screen.Move(150, 150) == "Above" && screen.Release(MOUSE_BUTTON_LEFT) == 0 && Log() == "Cover-LeftButton Cover! ");
    Run("Above:Hide()");

    // Hidden at the release: no click.
    CHECK(screen.Next() == "Cover");
    isPress = false;
    doing = "Cover:Hide()";
    CHECK(screen.Press(MOUSE_BUTTON_LEFT) == 0 && screen.Release(MOUSE_BUTTON_LEFT) == 0 && Log() == "Cover+LeftButton " && !screen.m_top->m_mouseCapture);
    Run("Cover:Show()");

    // Destroyed, with another frame at once in its place, perhaps at the same address.
    CHECK(screen.Next() == "Cover");
    s_onButton = [](uint64_t widget, uint32_t, int) {
        delete ExtensionTables::WidgetFrame(widget);
        Run("Make('Button', 'Cover', 100, 100, 5)");
    };
    CHECK(screen.Press(MOUSE_BUTTON_LEFT) == 0 && Log().empty() && !screen.m_top->m_mouseCapture && screen.Next() == "Cover");
    s_onButton = [](uint64_t, uint32_t, int) {};
    screen.Release(MOUSE_BUTTON_LEFT);
    CHECK(Log().empty());

    // All the frames go with the object that shares the mouse out, and others come, as it is told of a press, then of a release.
    for (const bool atPress : { true, false }) {
        Run("Make('Button', 'Cover', 100, 100, 6)");
        CHECK(screen.Move(150, 150) == "Cover");
        s_onButton = [&](uint64_t, uint32_t, int down) {
            if ((down != 0) == atPress) {
                screen.Close();
                screen.Open();
            }
        };
        CHECK(screen.Press(MOUSE_BUTTON_LEFT) == 0 && screen.Release(MOUSE_BUTTON_LEFT) == (atPress ? 1 : 0) && Log().empty() && !screen.m_top->m_mouseCapture);
    }

    s_widgets.set_mouse_button(nullptr);
}

void SliderCases() {
    Case("widgets: a slider that is held");
    Screen screen;
    Run(R"(Bar = Make('Slider', 'Bar', 100, 100, 1) Bar.thumb = Bar:CreateTexture() Bar.thumb:SetWidth(100) Bar.thumb:SetHeight(10) Bar:SetThumbTexture(Bar.thumb) Bar:SetMinMaxValues(0, 100) Bar:SetValue(0) Make('Button', 'Other', 300, 100, 1)
        Bar:SetScript('OnValueChanged', function(self, value) LOG = LOG .. IsHeld(self) end))");
    const uint64_t bar = WidgetOfGlobal("Bar");
    const auto isHeld = [bar] { return s_widgets.thumb_held(bar) == 1; };
    CHECK(screen.Move(150, 150) == "Bar" && !isHeld());

    // Inside the first change already, which comes before OnMouseDown; released outside.
    CHECK(screen.Press(MOUSE_BUTTON_LEFT) == 0 && Log() == "1Bar+LeftButton " && isHeld());
    CHECK(screen.Move(350, 150) == "Other" && isHeld() && screen.Release(MOUSE_BUTTON_LEFT) == 0 && !isHeld());
    std::thread([&] { CHECK(!isHeld()); }).join();
    CHECK(!s_widgets.thumb_held(WidgetOfGlobal("Other")) && !s_widgets.thumb_held(0) && !s_widgets.thumb_held(bar + 1));

    screen.Move(150, 150);
    Run("Bar:Disable()");
    CHECK(screen.Press(MOUSE_BUTTON_LEFT) == 0 && !isHeld() && screen.Release(MOUSE_BUTTON_LEFT) == 0);
    Run("Bar:Enable()");

    // Hidden, or without the mouse, while it is held: the release never comes.
    for (const char* const away : { "Bar:Hide()", "Bar:EnableMouse(false)" }) {
        screen.Move(150, 150);
        CHECK(screen.Press(MOUSE_BUTTON_LEFT) == 0 && isHeld());
        Run(away);
        CHECK(!isHeld());
        screen.Release(MOUSE_BUTTON_LEFT);
        Run("Bar:Show() Bar:EnableMouse(true)");
        CHECK(!isHeld());
    }
}

int SetMouse(const char* name, uint32_t flags, uint32_t buttons) {
    return s_widgets.set_mouse(WidgetOfGlobal(name), flags, buttons);
}

/// A press and its release there; what the frames wrote of it.
std::string Click(Screen& screen, MOUSEBUTTON button = MOUSE_BUTTON_LEFT) {
    Log();
    screen.Press(button);
    screen.Release(button);
    return Log();
}

const char* const OVER = "Over+LeftButton Over-LeftButton Over! ";
const char* const UNDER = "Under+LeftButton Under-LeftButton Under! ";
constexpr MOUSEBUTTON FIVE[] = { MOUSE_BUTTON_LEFT, MOUSE_BUTTON_RIGHT, MOUSE_BUTTON_MIDDLE, MOUSE_BUTTON_XBUTTON1, MOUSE_BUTTON_XBUTTON2 };

/// One button over another, both with the mouse.
void MakeTwo(Screen& screen) {
    Run(R"(Make('Button', 'Under', 100, 100, 1) Make('Button', 'Over', 100, 100, 5)
        for _, frame in ipairs({ Under, Over }) do
            frame:SetScript('OnEnter', function(self) LOG = LOG .. '>' .. self:GetName() .. ' ' end)
            frame:SetScript('OnLeave', function(self) LOG = LOG .. '<' .. self:GetName() .. ' ' end)
        end)");
    CHECK(screen.Move(150, 150) == "Over" && Log() == ">Over ");
}

void PastCases() {
    Case("widgets: a part of the mouse goes past a frame");
    Screen screen;
    MakeTwo(screen);

    // Nobody asked: the press is for the frame that had the movement, though another came above it since.
    Run("Late = Make('Button', 'Late', 100, 100, 9)");
    CHECK(screen.Next() == "Late");
    Run("Late:Hide()");
    CHECK(screen.Next() == "Over" && !CSimpleFrame::s_mouseApartFrames);
    Run("Late:Show()");
    CHECK(Click(screen) == OVER);
    Run("Late:Hide()");
    CHECK(screen.Next() == "Over" && Click(screen) == OVER);

    // No clicks: the movement stays, one frame gets the press, and it is the one told.
    std::string told;
    s_onButton = [&](uint64_t widget, uint32_t, int) { told += s_widgets.name(widget); };
    s_widgets.set_mouse_button(OnButton);
    CHECK(SetMouse("Over", EXT_MOUSE_NO_CLICKS, 0) == 1 && CSimpleFrame::s_mouseApartFrames == 1 && Log().empty());
    CHECK(screen.Next() == "Over" && s_widgets.mouse_focus() == WidgetOfGlobal("Over") && Click(screen) == UNDER && told == "UnderUnder");
    s_widgets.set_mouse_button(nullptr);

    // Asked again, one frame still counts for one; a sixth button goes past with the others.
    CHECK(SetMouse("Over", EXT_MOUSE_NO_CLICKS, 1) == 1 && CSimpleFrame::s_mouseApartFrames == 1);
    CHECK(SetMouse("Over", EXT_MOUSE_NO_CLICKS, 0) == 1 && Click(screen, MOUSE_BUTTON_XBUTTON3).starts_with("Under+"));

    // Each button by itself, and no other with it.
    for (uint32_t past = 0; past < std::size(FIVE); past++) {
        CHECK(SetMouse("Over", 0, 1u << past) == 1);

        for (uint32_t pressed = 0; pressed < std::size(FIVE); pressed++) {
            CHECK(Click(screen, FIVE[pressed]).starts_with(pressed == past ? "Under+" : "Over+"));
        }

        CHECK(Click(screen, MOUSE_BUTTON_XBUTTON3).starts_with("Over+"));
    }

    // No movement: OnLeave comes with the next picture, what lies below gets it, and the click is whole.
    Log();
    CHECK(!screen.m_top->m_checkFocus && SetMouse("Over", EXT_MOUSE_NO_MOTION, 0) == 1 && screen.m_top->m_checkFocus);
    CHECK(Log().empty() && screen.Next() == "Under" && Log() == "<Over >Under ");
    CHECK(Click(screen) == OVER && screen.Move(160, 150) == "Under" && Click(screen) == OVER && screen.Move(350, 150) == "none" && screen.Move(150, 150) == "Under");

    // Neither, then all of it again.
    CHECK(SetMouse("Over", EXT_MOUSE_NO_MOTION | EXT_MOUSE_NO_CLICKS, 0) == 1 && screen.Next() == "Under" && Click(screen) == UNDER);
    CHECK(SetMouse("Under", 0, 1) == 1 && CSimpleFrame::s_mouseApartFrames == 2 && screen.Press(MOUSE_BUTTON_LEFT) == 1 && screen.Release(MOUSE_BUTTON_LEFT) == 1 && !screen.m_top->m_mouseCapture);
    CHECK(SetMouse("Under", 0, 0) == 1 && SetMouse("Over", 0, 0) == 1 && !CSimpleFrame::s_mouseApartFrames && screen.Next() == "Over" && Click(screen) == OVER);

    // Before the mouse is enabled, and through each change of that; it enables nothing.
    Run("Over:EnableMouse(false)");
    CHECK(SetMouse("Over", 0, 1) == 1 && screen.Next() == "Under");
    Run("T_ENABLED = Over:IsMouseEnabled() and 1 or 0");
    CHECK(Number("T_ENABLED") == 0);

    for (int i = 0; i < 2; i++) {
        Run("Over:EnableMouse(true)");
        CHECK(screen.Next() == "Over" && Click(screen) == UNDER && Click(screen, MOUSE_BUTTON_RIGHT).starts_with("Over+"));
        Run("Over:EnableMouse(false)");
        CHECK(screen.Next() == "Under" && Click(screen, MOUSE_BUTTON_RIGHT).starts_with("Under+"));
    }

    // Refused, with nothing changed.
    Run("Over:EnableMouse(true) Picture = Over:CreateTexture()");
    const uint64_t over = WidgetOfGlobal("Over");
    CHECK(!SetMouse("Over", 4, 0) && !SetMouse("Over", 0, 32) && !SetMouse("Picture", EXT_MOUSE_NO_CLICKS, 0) && !s_widgets.set_mouse(0, 0, 0) && !s_widgets.set_mouse(over + 1, 0, 0));
    std::thread([&] { CHECK(!s_widgets.set_mouse(over, 0, 0)); }).join();
    CHECK(CSimpleFrame::s_mouseApartFrames == 1 && screen.Next() == "Over" && Click(screen) == UNDER);

    // A frame that ends takes its flags with it.
    delete FrameOf("Over");
    CHECK(!CSimpleFrame::s_mouseApartFrames && !s_widgets.set_mouse(over, 0, 0) && screen.Next() == "Under" && Click(screen) == UNDER);
}

/// The frame that got the press holds the mouse, wherever the movement goes.
void PastHeldCases() {
    Case("widgets: a frame that gets the press without the movement");
    Screen screen;
    MakeTwo(screen);
    Run(R"(Under:RegisterForDrag('LeftButton') Under:SetScript('OnDragStart', function() LOG = LOG .. 'drag ' end)
        Make('Button', 'Other', 300, 100, 1) Other:SetScript('OnReceiveDrag', function() LOG = LOG .. 'dropped ' end))");
    CHECK(SetMouse("Over", EXT_MOUSE_NO_CLICKS, 0) == 1);

    // Dragged outside, and dropped on the frame that has the movement there; without a drag, no click outside.
    screen.Press(MOUSE_BUTTON_LEFT);
    CHECK(Log() == "Under+LeftButton " && screen.Move(350, 150) == "Other" && Log() == "drag <Over " && screen.Release(MOUSE_BUTTON_LEFT) == 0 && Log() == "dropped ");
    Run("Under:RegisterForDrag()");
    CHECK(screen.Move(150, 150) == "Over");
    Log();
    screen.Press(MOUSE_BUTTON_LEFT);
    screen.Move(350, 150);
    screen.Release(MOUSE_BUTTON_LEFT);
    CHECK(Log() == "Under+LeftButton <Over Under-LeftButton ");

    // A second button while it is held goes to the holder, and a change of the flags waits for the next press.
    CHECK(SetMouse("Over", 0, 2) == 1 && screen.Move(150, 150) == "Over");
    Log();
    screen.Press(MOUSE_BUTTON_LEFT);
    screen.Press(MOUSE_BUTTON_RIGHT);
    CHECK(SetMouse("Over", EXT_MOUSE_NO_CLICKS, 0) == 1);
    screen.Release(MOUSE_BUTTON_RIGHT);
    screen.Release(MOUSE_BUTTON_LEFT);
    CHECK(Log() == "Over+LeftButton Over+RightButton Over-RightButton Over-LeftButton " && Click(screen) == UNDER);

    // Hidden while it is held: no drag of its own begins when the mouse comes over it again. The same once no frame lets a part of
    // the mouse past it any more.
    Run("Under:RegisterForDrag('LeftButton')");

    for (const uint32_t flags : { EXT_MOUSE_NO_CLICKS, 0u }) {
        CHECK(SetMouse("Over", EXT_MOUSE_NO_CLICKS, 0) == 1 && screen.Move(150, 150) == "Over");
        screen.Press(MOUSE_BUTTON_LEFT);
        CHECK(screen.m_top->m_mouseCapture == FrameOf("Under") && SetMouse("Over", flags, 0) == 1);
        Run("Under:Hide() Under:Show() Over:Hide()");
        CHECK(screen.Next() == "Under");
        Log();
        CHECK(screen.Move(190, 190) == "Under" && Log().empty() && screen.Release(MOUSE_BUTTON_LEFT) == 1);
        Run("Over:Show()");
    }

    // The frame under the mouse has just gone, and the picture still shows it: nobody gets the press, as without such frames.
    CHECK(SetMouse("Other", EXT_MOUSE_NO_CLICKS, 0) == 1 && SetMouse("Over", 0, 0) == 1 && screen.Next() == "Over");
    Run("Over:Hide()");
    CHECK(screen.Press(MOUSE_BUTTON_LEFT) == 1 && screen.Release(MOUSE_BUTTON_LEFT) == 1 && screen.Next() == "Under" && Click(screen) == UNDER);

    // A slider follows the mouse from below.
    Run(R"(Bar = Make('Slider', 'Bar', 100, 300, 1) Bar.thumb = Bar:CreateTexture() Bar.thumb:SetWidth(100) Bar.thumb:SetHeight(10) Bar:SetThumbTexture(Bar.thumb) Bar:SetMinMaxValues(0, 100) Bar:SetValue(0)
        Make('Frame', 'BarCover', 100, 300, 5))");
    CHECK(SetMouse("BarCover", EXT_MOUSE_NO_CLICKS, 0) == 1 && screen.Move(150, 350) == "BarCover");
    const auto value = [] {
        Run("T_VALUE = Bar:GetValue()");
        return Number("T_VALUE");
    };
    screen.Press(MOUSE_BUTTON_LEFT);
    CHECK(s_widgets.thumb_held(WidgetOfGlobal("Bar")) && value() > 40 && value() < 60 && screen.Move(150, 320) == "BarCover" && value() > 70);
    screen.Release(MOUSE_BUTTON_LEFT);
    CHECK(!s_widgets.thumb_held(WidgetOfGlobal("Bar")));

    // What a scroll frame cuts away gets no press from above either.
    Run(R"(Scroll = Make('ScrollFrame', 'Scroll', 300, 300, 2) Scroll:EnableMouse(false)
        Child = Make('Button', 'Child', 300, 300, 3) Child:SetParent(Scroll) Child:SetHeight(200) Scroll:SetScrollChild(Child)
        Make('Button', 'Below', 300, 200, 1) Make('Frame', 'ScrollCover', 300, 200, 9) ScrollCover:SetHeight(200))");
    CHECK(SetMouse("ScrollCover", EXT_MOUSE_NO_CLICKS, 0) == 1);
    CHECK(screen.Move(350, 350) == "ScrollCover" && Click(screen) == "Child+LeftButton Child-LeftButton Child! ");
    CHECK(screen.Move(350, 250) == "ScrollCover" && Click(screen) == "Below+LeftButton Below-LeftButton Below! ");
}

int s_refused;

/// In a fight an addon does not choose which frame below its own gets the click.
void PastProtectedCases() {
    Case("widgets: a protected button below, in a fight");
    Screen screen;
    MakeTwo(screen);
    FrameOf("Under")->SetProtected();
    s_refused = 0;
    screen.m_top->m_actionBlockedCallback = [](CScriptRegion* region) { s_refused += region == FrameOf("Over"); };
    const auto asAddon = [](uint32_t flags, uint32_t buttons) {
        const uint64_t over = WidgetOfGlobal("Over");
        const ExtensionTables::Taint found = ExtensionTables::TaintNow();
        ExtensionTables::TaintSet({ "Addon", 0, 0 });
        const int answer = s_widgets.set_mouse(over, flags, buttons);
        ExtensionTables::TaintSet(found);
        return answer;
    };
    screen.m_top->m_allowProtectedActions = 0;
    CHECK(asAddon(EXT_MOUSE_NO_CLICKS, 0) == EXT_DRAWING_BLOCKED && asAddon(0, 1) == EXT_DRAWING_BLOCKED && asAddon(EXT_MOUSE_NO_MOTION, 0) == EXT_DRAWING_BLOCKED && asAddon(0, 0) == EXT_DRAWING_BLOCKED && s_refused == 4);
    CHECK(asAddon(4, 0) == 0 && s_refused == 4 && !CSimpleFrame::s_mouseApartFrames && Click(screen) == OVER);

    // The code of the extension itself may, and what an addon set before the fight holds.
    CHECK(SetMouse("Over", EXT_MOUSE_NO_CLICKS, 0) == 1 && Click(screen) == UNDER && asAddon(0, 0) == EXT_DRAWING_BLOCKED && Click(screen) == UNDER && SetMouse("Over", 0, 0) == 1);
    screen.m_top->m_allowProtectedActions = 1;
    s_refused = 0;
    CHECK(asAddon(0, 1) == 1 && !s_refused);
    screen.m_top->m_allowProtectedActions = 0;
    CHECK(Click(screen) == UNDER);
}

/// A script shows a file by its number, and is told of each texture what it gave to that one.
void FileNumberCases() {
    Case("widgets: textures by the number of their file");
    // Files that are there and too short for a picture: nothing is read of them.
    const auto file = [](uint8_t mark) { return std::vector<uint8_t>{ 'B', mark }; };
    WriteStorage(BuildStorage(
                     {
                         { "Interface\\First.blp", 10, Casc::LANGUAGE_ALL, file(1) },
                         { "Interface\\Second.blp", 11, Casc::LANGUAGE_ALL, file(2) },
                         { "", 12, Casc::LANGUAGE_ALL, file(3) },
                     },
                     2, [](BuiltPart, std::vector<uint8_t>&) {}),
        "numbers");
    std::string error;
    CHECK(StorageFiles::Open("numbers", "", "", error));
    StorageFiles::Mount(Casc::LANGUAGE_FR_FR, {});
    CHECK(ExtensionTables::g_files.number("interface/first.BLP") == 10 && ExtensionTables::g_files.number("10") == 10 && !ExtensionTables::g_files.number("13") && !ExtensionTables::g_files.number("Interface\\None.blp"));

    {
        Screen screen;
        const auto told = [](const std::string& given) {
            Run("SET = tostring(Region:SetTexture(" + given + ")) TOLD = tostring(Region:GetTexture())");
            return String("SET") + " " + String("TOLD");
        };
        const auto textureOf = [](const char* name) { return ExtensionTables::WidgetTexture(WidgetOfGlobal(name))->m_texture; };
        Run("Other = Root:CreateTexture('Other') Region = Root:CreateTexture('Region') Other:SetTexture('Interface\\\\First')");
        // The other one keeps what it was given, and both show one texture.
        CHECK(told("10") == "1 10" && String("TOLD") == "10" && textureOf("Region") && textureOf("Region") == textureOf("Other"));
        Run("TOLD = Other:GetTexture()");
        CHECK(String("TOLD") == "Interface\\First");
        // The same file by its name, by its digits, and the way back.
        CHECK(told("'Interface\\\\First.blp'") == "1 Interface\\First" && told("'10'") == "1 10" && told("10, true") == "1 10");
        // First by its number, then by its name.
        CHECK(told("11") == "1 11" && told("'Interface\\\\Second'") == "1 Interface\\Second" && told("12") == "1 12");
        // Colours, as before; and what is no number of a file.
        CHECK(told("1") == "1 SolidTexture" && told("0") == "1 SolidTexture" && told("10, 0, 0") == "1 SolidTexture" && told("10.5") == "1 SolidTexture" && told("4294967296") == "1 SolidTexture");
        CHECK(told("12") == "1 12" && told("13") == "nil 12" && told("nil") == "1 nil");
        // The empty name is no file, and never the one that is shown.
        CHECK(told("12") == "1 12" && told("''") == "1 nil" && !textureOf("Region"));
        Run("Other, Region = nil, nil");
    }

    CHECK(!StorageFiles::Open("no storage", "", "", error) && !StorageFiles::IsOpen());
}

} // namespace

void WidgetsCases() {
    FileNumberCases();
    ToldCases();
    CursorCases();
    DropCases();
    KeptCases();
    SliderCases();
    PastCases();
    PastHeldCases();
    PastProtectedCases();
}
