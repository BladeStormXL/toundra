#include "tools/scripted-world/ScriptedWorld.h"

#include <cstdint>
#include <cstring>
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

// ---- What the functions of an extension are told, and what they do there

static std::string s_told;
/// The answers to two calls in a row, asked at this state of the list, in the answer to a request or while the login
/// interface is loaded.
static std::string s_twice;
static uint32_t s_endsAtState;
static bool s_endsAtAnswer;
static bool s_endsAtLoad;
static bool s_asksAgain;
static bool s_wasDoneInside;

static void EndTwice() {
    s_twice += std::to_string(s_api.end_connection()) + std::to_string(s_api.end_connection());
    s_wasDoneInside = s_wasDoneInside || g_clientConnection->GetNetState() == NS_INITIALIZED;
}

static void ListTold(const ext_character_list* list) {
    s_told += "list " + std::to_string(list->state) + "/" + std::to_string(list->code) + ", ";

    if (list->state == s_endsAtState) {
        s_endsAtState = 0;
        EndTwice();
    }

    if (list->state == EXT_CHARACTERS_FAILED && s_asksAgain) {
        s_asksAgain = false;
        RunLua("GetCharacterListUpdate()");
    }
}

static int AnswerTold(const ext_character_answer* answer) {
    s_told += "answer " + std::to_string(answer->what) + "/" + std::to_string(answer->result) + "/" + std::to_string(answer->code) + ", ";

    if (s_endsAtAnswer) {
        s_endsAtAnswer = false;
        EndTwice();
    }

    return 0;
}

static void Loads(uint32_t where, int after, const char*, const char*) {
    if (where == EXT_INTERFACE_GLUE && after && s_endsAtLoad) {
        s_endsAtLoad = false;
        EndTwice();
    }
}

static void CheckTold(const char* when, const char* wanted) {
    Check(s_told == wanted, "%s: told %s", when, s_told.c_str());
    s_told.clear();
}

static bool HasAskedTwice() {
    return !s_twice.empty();
}

/// The first screen, with nothing open over it and nothing left of the login.
static void CheckAtLogin(const char* when) {
    RunLua("CE_STATE = CURRENT_GLUE_SCREEN .. ' ' .. tostring(GlueDialog:IsShown()) .. ' ' .. tostring(RealmList:IsShown()) .. ' ' .. tostring(AccountLogin:IsShown())");
    std::string state;
    LuaGlobal("CE_STATE", state);
    Check(state == "login nil nil 1", "%s: the login screen alone is shown: %s", when, state.c_str());
    Check(CGlueMgr::m_idleState == IDLE_NONE && g_clientConnection->GetNetState() == NS_INITIALIZED && !LinkConnected() && !CCharacterSelection::s_characterList.Count(), "%s: nothing is left of the login", when);
    Check(s_api.end_connection() == 0, "%s: there is nothing more to end", when);
    Check(!ClientServices::GetSelectedRealm() && !strcmp(ClientServices::GetSelectedRealmName(), "Scripted"), "%s: of the realm its name alone is kept", when);
}

/// Asked twice inside a call of the client: done after it, once.
static void CheckAfterTwice(const char* when) {
    Check(s_twice == "11" && !s_wasDoneInside, "%s: two calls, each answered, and done later: %s", when, s_twice.c_str());
    s_twice.clear();
    CheckAtLogin(when);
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
    script.When("the list, for an extension that listens", AtCharacterList, 60000, [] {
        for (const GLUE_IDLE_STATE download : { IDLE_12, IDLE_13 }) {
            CGlueMgr::m_idleState = download;
            Check(s_api.end_connection() == 0 && LinkConnected(), "a download is not ended");
        }

        CGlueMgr::m_idleState = IDLE_NONE;
        s_api.set_list(ListTold);
        s_api.set_answer(AnswerTold);
        s_asksAgain = true;
        RunLua("GetCharacterListUpdate()");
        g_server.realmAddress = "another:2";
        EndAndLogin("a list asked for, and asked for again when it failed");
        // Asked, cancelled, asked again and refused for want of a connection, and the list in place is gone.
        CheckTold("a list asked for", "list 1/0, list 3/2, list 1/0, list 3/4, list 5/0, ");
    });
    script.When("the list of the other address", AtCharacterList, 60000, [] {
        const REALM_INFO* const realm = ClientServices::GetSelectedRealm();
        Check(realm && !strcmp(realm->realmAddress, "another:2"), "the realm was looked up again: %s", realm ? realm->realmAddress : "none");
        s_told.clear();
        RunLua("DeleteCharacter(1)");
        EndAndLogin("a deletion asked for");
        CheckTold("a deletion asked for", "answer 2/2/-1, list 5/0, ");
    });
    script.When("the list, to end in the answer to a request", AtCharacterList, 60000, [] {
        s_endsAtAnswer = true;
        RunLua("DeleteCharacter(1) GetCharacterListUpdate()");
    });
    script.When("asked in the answer", HasAskedTwice, 1000);
    script.When("the login screen, asked in the answer", AtLogin, 1000, [] {
        CheckAfterTwice("asked in the answer");
        Login();
    });
    script.When("the list, to end when the next one arrives", AtCharacterList, 60000, [] {
        s_endsAtState = EXT_CHARACTERS_ARRIVED;
        RunLua("GetCharacterListUpdate()");
    });
    script.When("asked at the arrival", HasAskedTwice, 10000);
    script.When("the login screen, asked at the arrival", AtLogin, 1000, [] {
        CheckAfterTwice("asked at the arrival");
        s_api.set_list(nullptr);
        s_api.set_answer(nullptr);
        Login();
    });
    StepsEnterWorldFromList(script);
    script.After(500, "in the world", [] { Check(s_api.end_connection() == 0, "there is nothing to end in the world"); });
    script.After(500, "still there", [] { Check(InWorld() && LinkConnected(), "the character stays in the world"); });
    StepsLogout(script);
    script.After(500, "after the world", [] { EndAndLogin("after the world"); });
    script.When("the list, by the login begun after the world", AtCharacterList, 60000, [] {
        ExtensionTables::g_interface.set_load(Loads);
        s_endsAtLoad = true;
        CGlueMgr::m_reload = 1;
    });
    script.When("asked while the interface is loaded again", HasAskedTwice, 20000);
    script.When("the login screen, asked at the load", AtLogin, 1000, [] {
        CheckAfterTwice("asked at the load");
        ExtensionTables::g_interface.set_load(nullptr);
        Login();
    });
    script.When("the list, by the login begun after the load", AtCharacterList, 60000);
    StepsQuit(script);
}

static SceneEntry s_connectionEnd("connection-end", "an extension ends the login at the login server, while the realm is joined, in its queue, at the list of characters, with a request under way, from an event, from its own functions and while the interface is loaded; the next login begins in the next line", SceneConnectionEnd);
