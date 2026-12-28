#include "tools/scripted-world/ScriptedWorld.h"

#include <cstdint>
#include <string>
#include "engine/ui/script/FrameScript.h"
#include "game/extensions/Common.h"
#include "game/network/client-services/ClientServices.h"
#include "game/network/connection/Types.h"
#include "game/ui/character-select/CharacterSelection.h"
#include "game/ui/login/CGlueMgr.h"
#include "third-party/lua-5.1/src/lua.h"

// Scene "connection-end": an extension ends the login at each of its steps, with the next login begun in the next line. The
// login screen comes back each time, not the list of realms, and that next login goes through.

static const float PLACE[4] = { -8833.38f, 628.63f, 94.01f, 0.6f };

static const ext_characters_api& s_api = ExtensionTables::g_characters;
static int s_answer;
static uint32_t s_joins;

static void Login() {
    RunLua("DefaultServerLogin('SCRIPT', 'x')");
}

/// The first screen, with nothing open over it and nothing left of the login.
static void CheckAtLogin(const char* when) {
    RunLua("CE_STATE = CURRENT_GLUE_SCREEN .. ' ' .. tostring(GlueDialog:IsShown()) .. ' ' .. tostring(RealmList:IsShown()) .. ' ' .. tostring(AccountLogin:IsShown())");
    std::string state;
    LuaGlobal("CE_STATE", state);
    Check(state == "login nil nil 1", "%s: the login screen alone is shown: %s", when, state.c_str());
    Check(CGlueMgr::m_idleState == IDLE_NONE && g_clientConnection->GetNetState() == NS_INITIALIZED && !LinkConnected() && !CCharacterSelection::s_characterList.Count(), "%s: nothing is left of the login", when);
    Check(s_api.end_connection() == 0, "%s: there is nothing more to end", when);
}

/// Ends the login, looks, and begins the next one.
static void EndAndLogin(const char* when) {
    s_joins = LinkSentCount(CMSG_AUTH_SESSION);
    Check(s_api.end_connection() == 1, "%s: the login is ended", when);
    CheckAtLogin(when);
    Login();
}

/// The client asks the realm to let it in, for the login that was begun last.
static bool Joins() {
    return LinkSentCount(CMSG_AUTH_SESSION) > s_joins;
}

/// EndFromEvent(): asked by the handler of an event.
static int EndFromEvent(lua_State*) {
    s_answer = s_api.end_connection();
    return 0;
}

static void SceneConnectionEnd(Script& script) {
    BuildPlayer(0, 1519, PLACE[0], PLACE[1], PLACE[2], PLACE[3]);
    script.When("the login screen is there", AtLogin, 120000, [] {
        Check(s_api.end_connection() == 0, "no login has begun: there is nothing to end");
        g_server.answerJoin = false;
    });
    StepsLogin(script);
    script.After(0, "the login has begun", [] {
        Check(CGlueMgr::m_idleState != IDLE_NONE, "the client waits for the login server");
        EndAndLogin("at the login server");
    });
    script.When("the realm is asked, and does not answer", Joins, 20000, [] { EndAndLogin("while the realm is joined"); });
    script.When("the realm is asked again: a queue", Joins, 20000, [] {
        Out out;
        // The 120th, and free to move to another realm: the client shows a box of its own for that.
        out.U8(AUTH_WAIT_QUEUE).U32(0).U8(0).U32(0).U8(2).U32(120).U8(1);
        out.Send(SMSG_AUTH_RESPONSE);
    });
    script.When("the queue is shown", [] { return CGlueMgr::m_displayingQueueDialog != 0; }, 20000, [] {
        g_server.answerJoin = true;
        EndAndLogin("in the queue");
    });
    script.When("the list of characters, by the login begun in the next line", AtCharacterList, 60000, [] { EndAndLogin("at the list of characters"); });
    script.When("the list again", AtCharacterList, 60000, [] {
        FrameScript_RegisterFunction("EndFromEvent", EndFromEvent);
        RunLua("local frame = CreateFrame('Frame') frame:RegisterEvent('CHARACTER_LIST_UPDATE') frame:SetScript('OnEvent', function(self) self:UnregisterAllEvents() EndFromEvent() CE_INSIDE = CURRENT_GLUE_SCREEN end) GetCharacterListUpdate()");
    });
    script.When("the end asked by the handler of an event", [] { return s_answer == 1; }, 20000, [] {
        std::string inside;
        LuaGlobal("CE_INSIDE", inside);
        Check(inside == "charselect", "it is not done in the middle of the event: %s", inside.c_str());
    });
    script.When("the login screen is back", AtLogin, 1000, [] {
        CheckAtLogin("asked by an event");
        Login();
    });
    StepsEnterWorldFromList(script);
    script.After(500, "in the world", [] { Check(s_api.end_connection() == 0, "there is nothing to end in the world"); });
    script.After(500, "still there", [] { Check(InWorld() && LinkConnected(), "the character stays in the world"); });
    StepsLogout(script);
    script.After(500, "after the world", [] { EndAndLogin("after the world"); });
    script.When("the list, by the login begun after the world", AtCharacterList, 60000);
    StepsQuit(script);
}

static SceneEntry s_connectionEnd("connection-end", "an extension ends the login at the login server, while the realm is joined, in its queue, at the list of characters and from an event; the next login begins in the next line", SceneConnectionEnd);
