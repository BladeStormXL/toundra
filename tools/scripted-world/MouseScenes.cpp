#include "tools/scripted-world/ScriptedWorld.h"

#include <cmath>
#include <cstdint>
#include "engine/base/Coordinate.h"
#include "engine/event/Event.h"
#include "engine/models/M2Model.h"
#include "engine/ui/frames/CSimpleTop.h"
#include "engine/ui/script/FrameScript.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/objects/WGUID.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitNamePlate.h"
#include "game/extensions/Common.h"
#include "game/ui/framework/GameUI.h"
#include "game/ui/framework/WorldFrame.h"
#include "game/ui/world-overlay/NamePlateFrame.h"
#include "tools/scripted-world/Fields.h"

// Scene "mouse-apart": a window over the whole screen has the movement of the mouse and lets its clicks go to the world. Real
// presses, through the bindings of the client: on a name plate while the world still knows the plate the mouse was over before
// the window came, beside every plate, on the body of a unit, with a button the window keeps, and with a window that lets
// nothing past it.

static const float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };
static const uint32_t FACTION_MONSTER = 14;
static const uint32_t DISPLAY = 13;

static Thing s_left, s_right;

static Thing Make(uint32_t low, const char* name, float side) {
    const uint32_t entry = 930000 + low;
    const float front = 9.0f;
    g_server.creatures[entry] = { name, "", 7, DISPLAY };
    const float x = PLACE[0] + front * cosf(PLACE[3]) - side * sinf(PLACE[3]);
    const float y = PLACE[1] + front * sinf(PLACE[3]) + side * cosf(PLACE[3]);
    Thing unit = MakeUnit(entry, low, name, x, y, PLACE[2], PLACE[3]);
    unit.Set(F_UNIT_FACTIONTEMPLATE, FACTION_MONSTER);
    return unit;
}

static Unit UnitOf(const Thing& thing) {
    return Unit::Find(WOWGUID{ thing.guid });
}

static bool IsLoaded(const Thing& thing) {
    const Unit unit = UnitOf(thing);
    return unit && unit->GetObjectModel() && unit->GetObjectModel()->IsLoaded(0, 0);
}

static uint64_t PlateUnderMouse() {
    const CGNamePlateFrame* plate = CGNamePlateFrame::GetNamePlateFocus();
    return plate ? plate->m_guid.m_guid : 0;
}

static void Post(EVENTID event, MOUSEBUTTON button) {
    EVENT_DATA_MOUSE data = CSimpleTop::GetInstance()->m_mousePosition;
    data.mode = MOUSE_MODE_NORMAL;
    data.button = button;
    data.buttonState = event == EVENT_ID_MOUSEDOWN ? button : MOUSE_BUTTON_NONE;
    data.time = ClockNow();
    EventQueuePost(nullptr, event, &data, sizeof(data));
}

static void PointAt(float x, float y) {
    EVENT_DATA_MOUSE data = {};
    data.mode = MOUSE_MODE_NORMAL;
    data.button = MOUSE_BUTTON_NONE;
    data.x = x;
    data.y = y;
    data.time = ClockNow();
    EventQueuePost(nullptr, EVENT_ID_MOUSEMOVE, &data, sizeof(data));
}

static void PointAtScreen(float x, float y) {
    float ndcX;
    float ndcY;
    DDCToNDC(x, y, &ndcX, &ndcY);
    PointAt(ndcX, ndcY);
}

static void PointAtPlate(const Thing& thing) {
    const Unit unit = UnitOf(thing);
    const CGNamePlateFrame* plate = unit ? Units::GetNamePlateFrame(unit) : nullptr;
    Check(plate != nullptr, "the unit has a name plate");

    if (plate) {
        PointAtScreen((plate->m_rect.minX + plate->m_rect.maxX) * 0.5f, (plate->m_rect.minY + plate->m_rect.maxY) * 0.5f);
    }
}

static void PointAtBody(const Thing& thing) {
    C3Vector place = UnitOf(thing)->GetPosition();
    place.z += 0.5f;
    C3Vector screen(0.0f, 0.0f, 0.0f);
    uint32_t bounds = 0;
    Check(CGWorldFrame::GetActive()->GetScreenCoordinates(place, &screen, &bounds), "the unit is on the screen");
    PointAtScreen(screen.x, screen.y);
}

static uint64_t Cover() {
    lua_State* L = FrameScript_GetContext();
    lua_getglobal(L, "ApartCover");
    const uint64_t cover = ExtensionTables::g_widgets.from_script(L, -1);
    lua_settop(L, -2);
    return cover;
}

static void LetPast(uint32_t flags, uint32_t buttons) {
    Check(ExtensionTables::g_widgets.set_mouse(Cover(), flags, buttons) == 1, "the window lets past it: flags %u, buttons %u", flags, buttons);
}

static void CheckCovered() {
    Check(ExtensionTables::g_widgets.mouse_focus() == Cover(), "the window has the movement of the mouse");
}

static void CheckTarget(const Thing* thing, const char* text) {
    const uint64_t expected = thing ? thing->guid : 0;
    Check(CGGameUI::m_lockedTarget.m_guid == expected, "%s: the target is %016llX, of %016llX", text, static_cast<unsigned long long>(CGGameUI::m_lockedTarget.m_guid), static_cast<unsigned long long>(expected));
}

static void Click(Script& script, const char* text, MOUSEBUTTON button, const Thing* target) {
    script.After(100, text, [button] { Post(EVENT_ID_MOUSEDOWN, button); });
    script.After(100, "the button is released", [button] { Post(EVENT_ID_MOUSEUP, button); });
    script.After(200, "after the click", [text, target] {
        CheckTarget(target, text);
        // The mouse has not moved since: the camera gave it back.
        CheckCovered();
    });
}

// Told of a press that has its frame already, the extension takes the flags off.
static void TakeAllAgain(uint64_t, uint32_t, int down) {
    if (down) {
        LetPast(0, 0);
    }
}

static void SceneMouseApart(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    StepsEnterWorld(script);
    script.After(1000, "two monsters come, with their name plates", [] {
        RunLua("CloseAllWindows() SetCVar('nameplateShowEnemies', 1) SetCVar('nameplateAllowOverlap', 1)"
               "CreateFrame('Frame', 'ApartCover', UIParent) ApartCover:SetAllPoints() ApartCover:SetFrameStrata('FULLSCREEN_DIALOG') ApartCover:EnableMouse(true) ApartCover:Hide()"
               "APART_PRESSES = 0 ApartCover:SetScript('OnMouseDown', function() APART_PRESSES = APART_PRESSES + 1 end)"
               // The bindings come with the settings of the account, and this server keeps none.
               "SetBinding('BUTTON1', 'CAMERAORSELECTORMOVE') SetBinding('BUTTON2', 'TURNORACTION') APART_BOUND = GetBindingAction('BUTTON1') .. ' ' .. GetBindingAction('BUTTON2')");
        std::string bound;
        Check(LuaGlobal("APART_BOUND", bound) && bound == "CAMERAORSELECTORMOVE TURNORACTION", "the buttons of the mouse are bound: %s", bound.c_str());
        s_left = Make(1, "Left", 2.5f);
        s_right = Make(2, "Right", -2.5f);
        Update().Create(s_left).Create(s_right).Send();
    });
    script.When("their models are read", [] { return IsLoaded(s_left) && IsLoaded(s_right); }, 60000);

    script.After(3000, "the mouse goes over the plate on the left", [] { PointAtPlate(s_left); });
    script.After(200, "the window comes and lets the clicks past it", [] {
        Check(PlateUnderMouse() == s_left.guid, "the world has found the plate on the left");
        RunLua("ApartCover:Show()");
        LetPast(EXT_MOUSE_NO_CLICKS, 0);
    });
    script.After(200, "the mouse goes over the plate on the right", [] { PointAtPlate(s_right); });
    script.After(200, "the mouse is there", [] {
        CheckCovered();
        Check(PlateUnderMouse() == s_left.guid, "the plate the world knows is an old one");
    });
    Click(script, "a left click on the plate on the right", MOUSE_BUTTON_LEFT, &s_right);

    script.After(100, "the mouse goes over the plate on the left", [] { PointAtPlate(s_left); });
    Click(script, "a right click on the plate on the left", MOUSE_BUTTON_RIGHT, &s_left);

    script.After(100, "the mouse goes over the plate on the right, and the window takes all of the mouse as the press is told", [] {
        PointAtPlate(s_right);
        Check(ExtensionTables::g_widgets.set_mouse_button(TakeAllAgain) == 1, "the presses are told");
    });
    Click(script, "a left click on the plate on the right, told", MOUSE_BUTTON_LEFT, &s_right);
    script.After(100, "the window lets the clicks past it again", [] {
        ExtensionTables::g_widgets.set_mouse_button(nullptr);
        LetPast(EXT_MOUSE_NO_CLICKS, 0);
    });

    script.After(100, "the mouse goes to the sky", [] { PointAt(0.5f, 0.95f); });
    Click(script, "a left click on no plate", MOUSE_BUTTON_LEFT, nullptr);

    script.After(100, "the plates are switched off, the mouse goes over the body of the monster on the right", [] {
        RunLua("SetCVar('nameplateShowEnemies', 0)");
        PointAtBody(s_right);
    });
    Click(script, "a left click on the body on the right", MOUSE_BUTTON_LEFT, &s_right);

    script.After(100, "the window lets only the right button past it, the mouse goes over the other body", [] {
        std::string presses;
        Check(LuaGlobal("APART_PRESSES", presses) && presses == "0", "the window got no press");
        LetPast(0, 2);
        PointAtBody(s_left);
    });
    Click(script, "a left click the window keeps", MOUSE_BUTTON_LEFT, &s_right);
    Click(script, "a right click on the body on the left", MOUSE_BUTTON_RIGHT, &s_left);

    script.After(100, "the window takes all of the mouse again, over the body on the right", [] {
        LetPast(0, 0);
        PointAtBody(s_right);
    });
    Click(script, "a right click the window keeps", MOUSE_BUTTON_RIGHT, &s_left);
    script.After(100, "the window goes", [] {
        std::string presses;
        Check(LuaGlobal("APART_PRESSES", presses) && presses == "2", "the window got the two presses it keeps");
        RunLua("ApartCover:Hide()");
    });
    StepsLogout(script);
    StepsQuit(script);
}

static SceneEntry s_mouseApart("mouse-apart", "clicks that go past a window to the world: name plates, units, nothing, and the buttons the window keeps", SceneMouseApart);
