// The table "variables": what is declared, saved and read back in the three scopes, for one account and character after the
// other, in files of the folder of the test. The steps of the client are called in the order it calls them.
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>
#include "engine/console/ConsoleCommand.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/DeclaredVars.h"
#include "engine/console/IConsole.h"
#include "engine/console/OldClientFile.h"
#include "engine/ui/script/FrameScript.h"
#include "game/ecs/Ecs.h"
#include "game/extensions/Common.h"
#include "tools/ext-tables-test/Checks.h"
#include "tools/ext-tables-test/Scripts.h"

namespace {

const ext_variables_api& s_api = ExtensionTables::g_variables;
constexpr const char* CONFIG = "WTF\\Config.wtf";

std::vector<std::string> s_told;

const std::thread::id s_mainThread = std::this_thread::get_id();

void Listen(const char* name, const char* value, uint32_t why) {
    CHECK(std::this_thread::get_id() == s_mainThread);
    s_told.push_back(std::string(name) + "=" + value + " " + std::to_string(why));
}

/// What was told since the last call, one after the other.
std::string Told() {
    std::string all;

    for (const std::string& one : s_told) {
        all += (all.empty() ? "" : ", ") + one;
    }

    s_told.clear();
    return all;
}

std::string Get(const char* name) {
    char text[1100];
    const uint32_t length = s_api.get(name, text, sizeof(text));
    return length == strlen(text) ? text : "another length";
}

std::string FileText(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(file), {} };
}

/// The setting is written with its line, once.
bool HasLine(const std::string& path, const std::string& line) {
    const std::string text = "\n" + FileText(path);
    const size_t at = text.find("\n" + line + "\n");
    return at != std::string::npos && text.find("\n" + line + "\n", at + 1) == std::string::npos;
}

bool Names(const std::string& path, const std::string& name) {
    return FileText(path).find("SET " + name + " ") != std::string::npos;
}

CVar* ClientRegisters(const char* name, const char* value, uint32_t scope) {
    return CVar::Register(name, "", scope, value, nullptr, CATEGORY_GAME, false, nullptr, false);
}

// What SetCVar and RegisterCVar of a script do with the setting.
void ScriptSets(const char* name, const char* value) {
    CVar* const var = CVar::LookupRegistered(name);
    CHECK(var != nullptr);

    if (var) {
        var->Set(value, true, false, false, true);
    }
}

void ScriptRegisters(const char* name, const char* value) {
    CVar::Register(name, nullptr, CVAR_FLAGS::CVAR_NONE, value, nullptr, CATEGORY_GAME, true, nullptr, true);
}

// ---- The steps of the client

/// `declare` stands for ext_host_start.
void Starts(void (*declare)()) {
    s_told.clear();
    ExtensionTables::Publish();

    if (declare) {
        declare();
    }

    ConsoleInitializeClientCommand();
    CVar::Initialize("Config.wtf");
    OldClientFile::Read();
    DeclaredVars::Start();
}

void Ends() {
    CVar::Destroy();
    ConsoleCommandDestroy();
}

void Reads(const std::string& path, uint32_t scope) {
    HOSFILE file = OsCreateFile(path.c_str(), OS_GENERIC_READ, 0, OS_OPEN_EXISTING, OS_FILE_ATTRIBUTE_NORMAL, OS_FILE_TYPE_ANY);
    CVar::Load(file, scope);

    if (file != HOSFILE_INVALID) {
        OsCloseFile(file);
    }
}

void Saves(const std::string& path, uint32_t scope) {
    HOSFILE file = OsCreateFile(path.c_str(), OS_GENERIC_WRITE, 0, OS_CREATE_ALWAYS, OS_FILE_ATTRIBUTE_NORMAL, OS_FILE_TYPE_ANY);
    CVar::SaveAll(file, scope, CVAR_FLAGS::CVAR_NONE);
    OsCloseFile(file);
}

/// The answer of the login comes on the thread of its connection: nothing is told there.
void IsAnswered() {
    const size_t told = s_told.size();
    std::thread([] { CVar::DeleteAccountCVars(); }).join();
    CHECK(s_told.size() == told);
}

void LogsIn() {
    IsAnswered();
    ExtensionTables::BeginFrame();
}

void Enters(const std::string& account, const std::string& character) {
    Reads(account + ".wtf", CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT);
    Reads(account + "-" + character + ".wtf", CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CHARACTER);
}

void Leaves(const std::string& account, const std::string& character) {
    Saves(account + ".wtf", CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT);
    Saves(account + "-" + character + ".wtf", CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CHARACTER);
    CVar::SaveAll();
    CVar::DeleteCharacterCVars();
}

void DeclareThree() {
    CHECK(s_api.declare("x.machine", "m", EXT_VARIABLE_MACHINE) == 1 && s_api.declare("x.account", "a", EXT_VARIABLE_ACCOUNT) == 1 && s_api.declare("x.character", "c", EXT_VARIABLE_CHARACTER) == 1);
    CHECK(s_api.set_changed(Listen) == 1);
}

std::string Three() {
    return Get("x.machine") + " " + Get("x.account") + " " + Get("x.character");
}

void ClearFiles() {
    for (const char* file : { CONFIG, "one.wtf", "one-a.wtf", "one-b.wtf", "two.wtf", "two-a.wtf" }) {
        DeleteFileA(file);
    }
}

// ---- Functions that do more while they are told

void ListenAndChange(const char* name, const char* value, uint32_t why) {
    Listen(name, value, why);

    if (!strcmp(name, "n.one")) {
        // Itself, by both ways: refused. Another one: told at once, inside, and it cannot come back here.
        CHECK(s_api.set("n.one", "again") == 0);
        ScriptSets("n.one", "again");
        CHECK(Get("n.one") == value && s_api.set("n.two", value) == 1 && Get("n.two") == value);
        CHECK(s_api.declare("n.three", "3", EXT_VARIABLE_CHARACTER) == 1);
    } else if (!strcmp(name, "n.two")) {
        CHECK(s_api.set("n.one", "back") == 0);
    }
}

void ListenOnce(const char* name, const char* value, uint32_t why) {
    Listen(name, value, why);
    CHECK(s_api.set_changed(nullptr) == 1);
}

void RaiseInside(const char* name, const char* value, uint32_t why) {
    Listen(name, value, why);
    lua_State* const L = FrameScript_GetContext();
    lua_pushstring(L, "left on the stack");
    luaL_error(L, "raised by the function");
}

void NothingDeclared() {
    Case("variables: the files of the client are the same when nothing is declared");
    ClearFiles();
    const std::string longer(900, 'v');
    const std::string config = "SET known \"5\"\nSET unknown \"a b\"\nSET empty \"\"\nSET longer \"" + longer + "\"\n";
    WriteFile(CONFIG, config.c_str());
    WriteFile("one.wtf", "SET ofAccount \"7\"\n");
    Starts(nullptr);
    CHECK(!DeclaredVars::g_any && Get("unknown").empty());
    ClientRegisters("known", "1", 0);
    ClientRegisters("atDefault", "1", 0);
    ClientRegisters("ofAccount", "1", CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT);
    ClientRegisters("ofCharacter", "1", CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CHARACTER);
    Enters("one", "a");
    CHECK(Get("known") == "5" && Get("ofAccount") == "7" && s_api.set("known", "6") == 0);
    ScriptSets("ofCharacter", "8");
    Leaves("one", "a");
    CHECK(FileText(CONFIG) == config && FileText("one.wtf") == "SET ofAccount \"7\"\n" && FileText("one-a.wtf") == "SET ofCharacter \"8\"\n");
    CHECK(!CVar::Lookup("ofCharacter") && CVar::Lookup("ofAccount"));
    LogsIn();
    CHECK(!CVar::Lookup("ofAccount") && CVar::Lookup("known"));
    Ends();
}

void Refusals() {
    Case("variables: names, values, scopes and their limits");
    ClearFiles();
    Starts(nullptr);
    s_api.set_changed(Listen);
    const std::string name63(63, 'n');
    const std::string name64(64, 'n');
    // 251 bytes with the name l.value, and with the longest name.
    const std::string most(244, 'v');
    const std::string over(245, 'v');
    const std::string mostOfLongest(188, 'v');
    const std::string overOfLongest(189, 'v');

    for (const char* name : { static_cast<const char*>(nullptr), "", "a b", "a-b", "a\"b", "\xC3\xA9", name64.c_str(), "help", "set", "Sound_DisableStreams" }) {
        CHECK(s_api.declare(name, "1", EXT_VARIABLE_MACHINE) == 0);
    }

    for (const char* value : { static_cast<const char*>(nullptr), "a\"b", "a\nb", "a\rb", over.c_str() }) {
        CHECK(s_api.declare("l.value", value, EXT_VARIABLE_MACHINE) == 0);
    }

    CHECK(s_api.declare("l.value", "1", 0) == 0 && s_api.declare("l.value", "1", 4) == 0 && s_api.declare("l.value", "1", 0x10) == 0 && !DeclaredVars::g_any);
    CHECK(s_api.declare(name63.c_str(), overOfLongest.c_str(), EXT_VARIABLE_MACHINE) == 0);
    CHECK(s_api.declare(name63.c_str(), mostOfLongest.c_str(), EXT_VARIABLE_MACHINE) == 1 && Get(name63.c_str()) == mostOfLongest);
    CHECK(s_api.declare("l.value", "One", EXT_VARIABLE_MACHINE) == 1 && s_api.declare("L.VALUE", "One", EXT_VARIABLE_MACHINE) == 1);
    CHECK(s_api.declare("l.value", "one", EXT_VARIABLE_MACHINE) == 0 && s_api.declare("l.value", "One", EXT_VARIABLE_ACCOUNT) == 0);

    char text[4] = "zzz";
    CHECK(s_api.get("l.value", text, 3) == 3 && !strcmp(text, "On") && s_api.get("l.value", nullptr, 9) == 3 && s_api.get("l.value", text, 0) == 3);
    CHECK(s_api.get("l.none", text, 4) == 0 && !text[0] && s_api.get(nullptr, text, 4) == 0 && s_api.set("l.none", "1") == 0 && s_api.set(nullptr, "1") == 0);

    // A value that cannot be saved leaves the old one, by every way. Another case is no change.
    for (const char* value : { "a\"b", "a\nSET l.other 1", over.c_str() }) {
        CHECK(s_api.set("l.value", value) == 0);
        ScriptSets("l.value", value);
    }

    CHECK(s_api.set("l.value", nullptr) == 0 && s_api.set("l.value", "ONE") == 1 && Get("l.value") == "One" && Told().empty());
    CHECK(s_api.set("l.value", most.c_str()) == 1 && s_api.set(name63.c_str(), "") == 1 && Get(name63.c_str()).empty());
    CHECK(Told() == "l.value=" + most + " 1, " + name63 + "= 1");
    ScriptRegisters("l.value", "9");
    CHECK(Get("l.value") == most && !(CVar::Lookup("l.value")->m_flags & CVAR_FLAGS::CVAR_UNKNOWN_80));
    // The console, with the default there is.
    ConsoleCommandExecute("l.value 12", 0);
    ConsoleCommandExecute("cvar_reset l.value", 0);
    CHECK(Get("l.value") == "One" && Told() == "l.value=12 1, l.value=One 1");
    CHECK(s_api.set("l.value", most.c_str()) == 1);
    CVar::SaveAll();
    // With its end and a zero it fills the 260 bytes the old client has for it.
    CHECK(HasLine(CONFIG, "SET l.value \"" + most + "\"") && strlen("SET l.value \"\"\n") + most.size() == 259);
    CHECK( HasLine(CONFIG, "SET " + name63 + " \"\""));

    uint32_t more = 0;

    while (more < 600 && s_api.declare(("many." + std::to_string(more)).c_str(), "0", EXT_VARIABLE_ACCOUNT)) {
        more++;
    }

    CHECK(more == EXT_VARIABLES_MOST - 2);
    Ends();

    // Both at their longest, read by the client before and after they are declared.
    Starts(nullptr);
    CHECK(s_api.declare("l.value", "One", EXT_VARIABLE_MACHINE) == 1 && Get("l.value") == most);
    Ends();
    Starts([] { s_api.declare(std::string(63, 'n').c_str(), "x", EXT_VARIABLE_MACHINE); s_api.set_changed(Listen); });
    CHECK(Get(name63.c_str()).empty() && Told() == name63 + "= 2");
    Ends();
}

void Accounts() {
    Case("variables: machine, account and character, saved and read back; nothing passes to another one");
    ClearFiles();
    Starts(DeclareThree);
    CHECK(Three() == "m a c" && Told().empty());
    LogsIn();
    CHECK(s_api.set("x.machine", "m1") == 1);
    Enters("one", "a");
    CHECK(Told() == "x.machine=m1 1" && Three() == "m1 a c");
    s_api.set("x.account", "a1");
    ScriptSets("x.character", "c1");
    CHECK(Told() == "x.account=a1 1, x.character=c1 1" && !strcmp(CVar::Lookup("x.account")->m_defaultValue.m_str, "a"));
    Leaves("one", "a");
    CHECK(FileText(CONFIG) == "SET x.machine \"m1\"\n" && FileText("one.wtf") == "SET x.account \"a1\"\n" && FileText("one-a.wtf") == "SET x.character \"c1\"\n");
    // Back on the login screens: the last value of the account, the default of the character.
    CHECK(Told() == "x.character=c 3" && Three() == "m1 a1 c");

    // Set there, for nobody yet: gone with the file of who enters.
    s_api.set("x.account", "lost");
    s_api.set("x.character", "lost");
    Told();
    Enters("one", "b");
    CHECK(Told() == "x.account=a1 2, x.character=c 2" && Three() == "m1 a1 c");
    s_api.set("x.character", "c2");
    // A reload of the interface.
    Leaves("one", "b");
    Enters("one", "b");
    CHECK(Told() == "x.character=c2 1, x.character=c 3, x.character=c2 2" && Three() == "m1 a1 c2");
    // The file is given again while one plays: what was set since stays.
    s_api.set("x.account", "a2");
    WriteFile("one-other.wtf", "SET something \"1\"\n");
    Reads("one-other.wtf", CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT);
    CHECK(Three() == "m1 a2 c2");
    Leaves("one", "b");
    Told();

    // Another account, without files. Read before the next frame, the value is already gone; it is told then.
    IsAnswered();
    CHECK(Three() == "m1 a c" && Told().empty());
    ExtensionTables::BeginFrame();
    CHECK(Told() == "x.account=a 3" && Three() == "m1 a c");
    Enters("two", "a");
    CHECK(Told().empty() && Three() == "m1 a c");
    Leaves("two", "a");
    CHECK(FileText("two.wtf").empty() && FileText("two-a.wtf").empty());

    // The first one again. Its file changed on another computer, back to the default for one and new for the other.
    LogsIn();
    WriteFile("one.wtf", "");
    WriteFile("one-a.wtf", "SET x.character \"c9\"\n");
    Enters("one", "a");
    CHECK(Told() == "x.character=c9 2" && Three() == "m1 a c9");
    s_api.set("x.account", "a3");
    Leaves("one", "a");
    // Set before the next frame: told as set, on the new account.
    IsAnswered();
    Told();
    s_api.set("x.account", "a5");
    CHECK(Told() == "x.account=a5 1");
    // The files are read before it: they find the default.
    IsAnswered();
    Reads("no-file.wtf", CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT);
    CHECK(Three() == "m1 a c" && Told() == "x.account=a 3");
    // Only the case differs from the default: not told, and not left for the next one either.
    s_api.set("x.account", "z");
    s_api.set("x.account", "A");
    Told();
    CHECK(Get("x.account") == "A");
    LogsIn();
    CHECK(Get("x.account") == "a" && Told().empty());
    Ends();

    // The next start of the client.
    Starts(DeclareThree);
    CHECK(Told() == "x.machine=m1 2" && Three() == "m1 a c");
    LogsIn();
    Enters("one", "a");
    CHECK(Told() == "x.account=a3 2, x.character=c9 2");
    Leaves("one", "a");
    CHECK(HasLine(CONFIG, "SET x.machine \"m1\"") && HasLine(CONFIG, "SET something \"1\"") && FileText("one.wtf") == "SET x.account \"a3\"\n");
    Ends();

    // A line in the file of another scope is nobody's value, and that of the machine is written back.
    WriteFile(CONFIG, "SET x.account \"old\"\nSET x.machine \"m1\"\n");
    WriteFile("one.wtf", "SET x.machine \"bad\"\nSET x.character \"bad\"\nSET x.account \"a4\"\n");
    WriteFile("one-a.wtf", "SET x.account \"bad\"\nSET x.machine \"bad\"\n");
    Starts(DeclareThree);
    CHECK(Three() == "m1 a c");
    LogsIn();
    Enters("one", "a");
    CHECK(Three() == "m1 a4 c");
    s_api.set("x.machine", "m2");
    Leaves("one", "a");
    CHECK(HasLine(CONFIG, "SET x.machine \"m2\"") && HasLine(CONFIG, "SET x.account \"old\"") && FileText("one.wtf") == "SET x.account \"a4\"\n" && FileText("one-a.wtf").empty());
    Ends();
}

void Late() {
    Case("variables: declared after the files were read");
    ClearFiles();
    WriteFile(CONFIG, "SET x.machine \"m1\"\n");
    WriteFile("one.wtf", "SET x.account \"a1\"\n");
    WriteFile("one-a.wtf", "SET x.character \"c1\"\n");
    Starts(nullptr);
    LogsIn();
    Enters("one", "a");
    DeclareThree();
    CHECK(Three() == "m1 a1 c1" && Told().empty());
    Leaves("one", "a");
    CHECK(FileText(CONFIG) == "SET x.machine \"m1\"\n" && FileText("one.wtf") == "SET x.account \"a1\"\n" && FileText("one-a.wtf") == "SET x.character \"c1\"\n");
    Ends();

    // The first declaration is made in the game: a second file for the same account leaves what was set since.
    WriteFile("one-other.wtf", "SET something \"1\"\n");
    Starts(nullptr);
    LogsIn();
    Enters("one", "a");
    DeclareThree();
    s_api.set("x.account", "a2");
    Reads("one-other.wtf", CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT);
    CHECK(Three() == "m1 a2 c1");
    Ends();
    WriteFile(CONFIG, "SET x.machine \"m1\"\n");

    // Those who gave the values have gone meanwhile: they are not for who comes next.
    Starts(nullptr);
    LogsIn();
    Enters("one", "a");
    Leaves("one", "a");
    LogsIn();
    DeclareThree();
    CHECK(Three() == "m1 a c");
    // A script had registered the name first: that is no value of a file.
    ScriptRegisters("x.script", "5");
    CHECK(s_api.declare("x.script", "0", EXT_VARIABLE_MACHINE) == 1 && Get("x.script") == "0" && s_api.set("x.script", "7") == 1);
    CVar::SaveAll();
    CHECK(HasLine(CONFIG, "SET x.script \"7\""));
    Ends();
}

int32_t OtherCommand(const char*, const char*) {
    return 1;
}

void NamesOfTheClient() {
    Case("variables: a name of the client's, before and after the client registers it");
    ClearFiles();
    WriteFile(CONFIG, "SET late.machine \"0.9\"\nSET late.account \"0.8\"\n");
    Starts([] {
        for (const char* name : { "late.machine", "late.account", "late.none", "late.set", "help", "late.command" }) {
            CHECK(s_api.declare(name, "5", strcmp(name, "late.account") ? EXT_VARIABLE_MACHINE : EXT_VARIABLE_ACCOUNT) == 1);
        }
    });
    CHECK(Logged("help is a setting of the client") == 1 && s_api.declare("farclip64", "5", EXT_VARIABLE_MACHINE) == 0 && s_api.declare("farclip", "5", EXT_VARIABLE_MACHINE) == 0 && s_api.set("help", "1") == 0 && CVar::HasOtherCommand("help"));
    CHECK(Get("late.machine") == "0.9" && Get("late.account") == "5" && s_api.set("late.set", "6") == 1 && s_api.set("late.account", "7") == 1);
    s_api.set_changed(Listen);
    s_told.clear();
    ClearLog();
    ClientRegisters("late.machine", "1", 0);
    ClientRegisters("late.account", "1", 0);
    ClientRegisters("late.none", "1", CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT);
    ClientRegisters("late.set", "1", 0);
    // What the client would have without the extension; one set for the machine is kept.
    CHECK(Get("late.machine") == "0.9" && Get("late.account") == "0.8" && Get("late.none") == "1" && Get("late.set") == "6" && Told().empty());
    CHECK(Logged("is a setting of the client, and no longer one of the extension") == 4);

    for (const char* name : { "late.machine", "late.account", "late.none", "late.set" }) {
        CHECK(!strcmp(CVar::Lookup(name)->m_defaultValue.m_str, "1") && !(CVar::Lookup(name)->m_flags & CVAR_FLAGS::CVAR_DECLARED));
        CHECK(s_api.set(name, "2") == 0 && s_api.declare(name, "5", EXT_VARIABLE_MACHINE) == 0);
    }

    // Also while the client has none of that name, between two games.
    LogsIn();
    CHECK(!CVar::Lookup("late.none") && s_api.declare("late.none", "5", EXT_VARIABLE_MACHINE) == 0 && Get("late.none").empty());
    // A command of the client takes the name in the console from a setting, and stays when that one goes.
    CHECK(ConsoleCommandRegister("late.command", OtherCommand, CATEGORY_GAME, nullptr) == 1 && CVar::HasOtherCommand("late.command") && s_api.set("late.command", "8") == 1);
    ClientRegisters("late.command", "1", 0);
    CHECK(CVar::HasOtherCommand("late.command") && Get("late.command") == "8");
    CVar::SaveAll();
    CHECK(FileText(CONFIG).size() == strlen("SET late.machine \"0.9\"\nSET late.account \"0.8\"\nSET late.set \"6\"\nSET late.command \"8\"\n"));
    CHECK(HasLine(CONFIG, "SET late.machine \"0.9\"") && HasLine(CONFIG, "SET late.account \"0.8\"") && HasLine(CONFIG, "SET late.set \"6\"") && HasLine(CONFIG, "SET late.command \"8\""));
    Ends();
}

void LinesOfThePlayer() {
    Case("variables: a line of the player stays while an extension has its name");
    ClearFiles();
    const std::string longer = "SET late.long \"" + std::string(300, 'v') + "\"";
    WriteFile(CONFIG, ("SET late.same \"5\"\n" + longer + "\n").c_str());

    // The value is the default of the extension, or too long for it. The client ends before it registers the names.
    for (int start = 0; start < 2; start++) {
        Starts([] { CHECK(s_api.declare("late.same", "5", EXT_VARIABLE_MACHINE) == 1 && s_api.declare("late.long", "5", EXT_VARIABLE_MACHINE) == 1); });
        CHECK(Get("late.same") == "5" && Get("late.long") == "5");
        CVar::m_needsSave = true;
        CVar::SaveAll();
        CHECK(HasLine(CONFIG, "SET late.same \"5\"") && HasLine(CONFIG, longer));
        Ends();
    }

    Starts([] { s_api.declare("late.same", "5", EXT_VARIABLE_MACHINE); s_api.declare("late.long", "5", EXT_VARIABLE_MACHINE); });
    ClientRegisters("late.same", "1", 0);
    ClientRegisters("late.long", "1", 0);
    CHECK(Get("late.same") == "5" && Get("late.long") == std::string(300, 'v'));
    Ends();
    CHECK(HasLine(CONFIG, "SET late.same \"5\"") && HasLine(CONFIG, longer));

    // Set by the extension, the line is the new one.
    Starts([] { s_api.declare("late.long", "5", EXT_VARIABLE_MACHINE); });
    CHECK(s_api.set("late.long", "6") == 1);
    Ends();
    CHECK(HasLine(CONFIG, "SET late.long \"6\"") && !HasLine(CONFIG, longer));
}

void Damaged() {
    Case("variables: damaged files");
    ClearFiles();
    const std::string longer(3000, 'w');
    const std::string file = "SET x.account\nSET x.account \"open\nSET x.account \"a\"b\"\nSET x.account \"" + longer + "\"\nSET x.account \"" + std::string(1024, 'w') + "\"\nSET\nSET \nSET \"\nx.account 5\nSET " + std::string(80, 'n') + " \"1\"\nSET after \"1\"\n";
    WriteFile("one.wtf", file.c_str());
    WriteFile("one-a.wtf", ("\xEF\xBB\xBFSET x.character \"c1\"\r\n\r\nset X.CHARACTER c2\r\nSET " + std::string(63, 'k') + "k \"bad\"\r\nSET x.character \"cut").c_str());
    Starts([] { DeclareThree(); s_api.declare(std::string(63, 'k').c_str(), "good", EXT_VARIABLE_CHARACTER); });
    ClientRegisters("after", "0", CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT);
    Enters("one", "a");
    CHECK(Three() == "m a c2" && Told() == "x.character=c2 2" && Get("after") == "1" && Get(std::string(63, 'k').c_str()) == "good");
    Leaves("one", "a");
    CHECK(FileText("one.wtf") == "SET after \"1\"\n" && FileText("one-a.wtf") == "SET x.character \"c2\"\n");
    Ends();
}

void Room() {
    Case("variables: 32768 bytes of lines for the account, and for the character");
    ClearFiles();
    Starts(nullptr);
    ClientRegisters("ofAccount", "1", CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT);
    // 128 lines of 256 bytes: name, value and 8.
    const std::string value(256 - 8 - 7, 'v');

    for (int i = 100; i < 230; i++) {
        const std::string name = "room" + std::to_string(i);
        CHECK(s_api.declare(name.c_str(), "0", i < 229 ? EXT_VARIABLE_ACCOUNT : EXT_VARIABLE_CHARACTER) == 1);
        CHECK(s_api.set(name.c_str(), i < 228 ? value.c_str() : "1") == 1);
    }

    ScriptSets("ofAccount", "2");
    ClearLog();
    Leaves("one", "a");
    const std::string file = FileText("one.wtf");
    CHECK(file.size() == EXT_VARIABLES_SAVED_MOST + strlen("SET ofAccount \"2\"\n") && HasLine("one.wtf", "SET ofAccount \"2\""));
    CHECK(Names("one.wtf", "room227") && !Names("one.wtf", "room228") && FileText("one-a.wtf") == "SET room229 \"1\"\n");
    CHECK(Logged("1 settings of the account are not saved") == 1);
    // One byte less in the first: the last one still has no room. Back at its default the first gives it.
    s_api.set("room100", value.substr(1).c_str());
    Leaves("one", "a");
    CHECK(!Names("one.wtf", "room228") && Names("one.wtf", "room227"));
    s_api.set("room100", "0");
    ClearLog();
    Leaves("one", "a");
    CHECK(Names("one.wtf", "room228") && !Names("one.wtf", "room100") && !Logged("not saved"));
    Ends();
}

void Inside() {
    Case("variables: a function that sets, declares, goes and raises while it is told");
    ClearFiles();
    WriteFile(CONFIG, "SET n.one \"1\"\nSET n.two \"9\"\n");
    Starts([] {
        CHECK(s_api.declare("n.one", "0", EXT_VARIABLE_MACHINE) == 1 && s_api.declare("n.two", "0", EXT_VARIABLE_MACHINE) == 1);
        s_api.set_changed(ListenAndChange);
    });
    // The second one is changed while the first is told: it is told once, with the value it has.
    CHECK(Told() == "n.one=1 2, n.two=1 1" && Get("n.three") == "3");
    s_api.set("n.one", "4");
    CHECK(Told() == "n.one=4 1, n.two=4 1" && Get("n.one") == "4" && Get("n.two") == "4");
    s_api.set_changed(ListenOnce);
    s_api.set("n.one", "5");
    s_api.set("n.one", "6");
    CHECK(Told() == "n.one=5 1" && Get("n.one") == "6");

    lua_State* const L = FrameScript_GetContext();
    const int top = lua_gettop(L);
    const ExtensionTables::Taint taint = ExtensionTables::TaintNow();
    s_api.set_changed(RaiseInside);
    ClearLog();
    CHECK(s_api.set("n.one", "7") == 1 && s_api.set("n.one", "8") == 1 && Told() == "n.one=7 1, n.one=8 1");
    CHECK(Logged("raised by the function") == 2 && lua_gettop(L) == top && SameTaint(taint, ExtensionTables::TaintNow()));
    Ends();
}

std::vector<std::string> s_anyTold;

void ListenToAll(const char* name, const char* value) {
    CHECK(std::this_thread::get_id() == s_mainThread && Get(name) == value);
    s_anyTold.push_back(std::string(name) + "=" + value);

    // One that sets itself is told a frame later, and sees that it is done.
    if (!strcmp(name, "a.level") && !strcmp(value, "12")) {
        ScriptSets("a.level", "10");
        CHECK(!strcmp(value, "12") && Get("a.level") == "10");
    }
}

void ListenToAllOnce(const char* name, const char* value) {
    s_anyTold.push_back(std::string(name) + "=" + value);
    CHECK(s_api.set_any_changed(nullptr) == 1);
}

void RaiseInsideAll(const char* name, const char* value) {
    s_anyTold.push_back(std::string(name) + "=" + value);
    luaL_error(FrameScript_GetContext(), "raised by the function of all");
}

/// What the next frame tells.
std::string AnyTold() {
    CHECK(s_anyTold.empty());
    ExtensionTables::BeginFrame();
    std::string all;

    for (const std::string& one : s_anyTold) {
        all += (all.empty() ? "" : ", ") + one;
    }

    s_anyTold.clear();
    return all;
}

void Everybody() {
    Case("variables: all settings that change, told at the next frame");
    ClearFiles();
    WriteFile(CONFIG, "SET a.known \"5\"\nSET a.nobody \"1\"\n");
    WriteFile("one.wtf", "SET a.account \"7\"\nSET a.known \"6\"\n");
    Starts([] {
        CHECK(s_api.declare("a.own", "0", EXT_VARIABLE_MACHINE) == 1 && s_api.set_any_changed(ListenToAll) == 1);
    });

    // Neither the first values, nor those of a file, nor what another thread asks.
    ClientRegisters("a.known", "1", 0);
    CVar* const level = ClientRegisters("a.level", "1", 0);
    ClientRegisters("a.other", "1", 0);
    ClientRegisters("a.account", "1", CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT);
    CVar* const hidden = ClientRegisters("a.hidden", "1", CVAR_FLAGS::CVAR_HIDDEN);
    CVar* const latched = ClientRegisters("a.latched", "1", CVAR_FLAGS::CVAR_LATCH);
    ScriptRegisters("a.script", "1");
    Enters("one", "a");
    // The file of an account changes no setting of the computer.
    CHECK(Get("a.account") == "7" && Get("a.known") == "5" && AnyTold().empty());
    std::thread([] { CHECK(s_api.set_any_changed(nullptr) == 0); }).join();

    // A script, the console, the client, an extension and another thread. Nobody inside the change.
    ScriptSets("A.SCRIPT", "2");
    ConsoleCommandExecute("a.other 3", 0);
    level->Set(4, true, false, false, true);
    s_api.set("a.own", "5");
    std::thread([&] { CVar::Lookup("a.known")->Set("8", true, false, false, true); }).join();
    CHECK(s_anyTold.empty() && AnyTold() == "a.script=2, a.other=3, a.level=4, a.own=5, a.known=8" && AnyTold().empty());
    ConsoleCommandExecute("cvar_default a.other", 0);
    CHECK(AnyTold() == "a.other=1");

    // Only what is another value: one of three, none for the way there and back, none for a line nobody registered.
    level->Set(5, true, false, false, true);
    ScriptSets("a.other", "x");
    level->Set(6, true, false, false, true);
    level->Set(7, true, false, false, true);
    ScriptSets("a.other", "1");
    ScriptSets("a.own", "5");
    ConsoleCommandExecute("set a.nobody 2", 0);
    CHECK(AnyTold() == "a.level=7");
    ScriptSets("a.other", "Word");
    CHECK(AnyTold() == "a.other=Word");
    ScriptSets("a.other", "WORD");
    CHECK(AnyTold().empty());

    // Nothing of what a script cannot read; what waits for its moment is told then.
    hidden->Set("secret", true, false, false, true);
    latched->Set("2", true, false, false, true);
    CHECK(AnyTold().empty() && latched->Update() && AnyTold() == "a.latched=2");

    // Set by the function itself: the frame after, once.
    level->Set(12, true, false, false, true);
    CHECK(AnyTold() == "a.level=12" && AnyTold() == "a.level=10" && AnyTold().empty());

    // It takes itself away, and what changes until the next one is asked for is not told.
    CHECK(s_api.set_any_changed(ListenToAllOnce) == 1);
    level->Set(13, true, false, false, true);
    ScriptSets("a.other", "2");
    CHECK(AnyTold() == "a.level=13" && AnyTold().empty());
    ScriptSets("a.other", "3");
    CHECK(s_api.set_any_changed(ListenToAll) == 1 && AnyTold().empty());

    // An error of a script ends there, and the next one is told.
    lua_State* const L = FrameScript_GetContext();
    const int top = lua_gettop(L);
    CHECK(s_api.set_any_changed(RaiseInsideAll) == 1);
    ClearLog();
    level->Set(14, true, false, false, true);
    ScriptSets("a.other", "4");
    CHECK(AnyTold() == "a.level=14, a.other=4" && Logged("raised by the function of all") == 2 && lua_gettop(L) == top);

    // A second function in the place of a first one: only what changes from there on.
    level->Set(15, true, false, false, true);
    CHECK(s_api.set_any_changed(ListenToAll) == 1 && AnyTold().empty());
    level->Set(16, true, false, false, true);
    CHECK(AnyTold() == "a.level=16");

    // A setting that is gone by then.
    ScriptSets("a.account", "9");
    Leaves("one", "a");
    IsAnswered();
    CHECK(AnyTold().empty() && s_api.set_any_changed(nullptr) == 1);
    Ends();
}

void WithTheDll(const std::wstring& probe) {
    Case("variables: the DLL goes before the client saves");
    ClearFiles();
    WriteFile(CONFIG, "SET probe.machine \"8\"\n");
    WriteFile("one.wtf", "SET probe.account \"9\"\n");
    ExtensionTables::Publish();
    ClearLog();
    CHECK(Ecs::ExtensionHostLoadFile(probe.c_str()));
    Starts(nullptr);
    LogsIn();
    Enters("one", "a");
    s_api.set("probe.character", "10");
    PrintLog("variable probe");
    CHECK(Logged("variable probe.machine=8 why 2") == 1 && Logged("variable probe.account=9 why 2") == 1 && Logged("variable probe.character=10 why 1") == 1 && Logged("variable probe") == 3);
    Ecs::ExtensionHostStage(EXT_HOST_STAGE_CLOSING);
    ClearLog();
    CHECK(s_api.set("probe.machine", "1") == 0 && s_api.declare("probe.more", "1", 1) == 0 && Get("probe.machine").empty() && s_api.set_changed(Listen) == 0);
    // A script still sets, and nobody is told.
    ScriptSets("probe.machine", "11");
    Leaves("one", "a");
    CHECK(Logged("variable probe") == 0 && s_told.empty());
    CHECK(FileText(CONFIG) == "SET probe.machine \"11\"\n" && FileText("one.wtf") == "SET probe.account \"9\"\n" && FileText("one-a.wtf") == "SET probe.character \"10\"\n");
    Ends();
    CHECK(!DeclaredVars::g_any);
    Ecs::ExtensionHostStop();
}

} // namespace

void VariablesCases(const std::wstring& probe) {
    Ends();
    CreateDirectoryA("WTF", nullptr);
    NothingDeclared();
    Refusals();
    Accounts();
    Late();
    NamesOfTheClient();
    LinesOfThePlayer();
    Damaged();
    Room();
    Inside();
    Everybody();
    WithTheDll(probe);
}
