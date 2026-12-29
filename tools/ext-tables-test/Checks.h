#pragma once

#include <cstdio>
#include <filesystem>
#include <string>

inline int g_failures;
inline int g_checks;

#define CHECK(condition) do { g_checks++; if (!(condition)) { g_failures++; printf("  FAIL %s line %d: %s\n", __FILE_NAME__, __LINE__, #condition); fflush(stdout); } } while (0)

inline void Case(const char* name) {
    printf("%s\n", name);
    fflush(stdout);
}

/// The lists of the client, on elements of the test.
void ListsCases();
/// How many windows of the table "progress" are open.
int ProgressWindows();
/// The table "progress", while the tables serve.
void ProgressCases();
/// The table "files" and the opens of the world over a storage with an archive that is cut and one that another program holds, while the
/// tables serve. It leaves no storage.
void StorageCases();
/// The table "shaders", while the tables serve, over a few starts of the client. The archive of the test is open.
void ShaderCases();
/// The table "looks", while the tables serve. It leaves the rows of a few choices in the tables of the client.
void LooksCases();
/// The table "rows", while the tables serve and the client has read no table of the game.
void RowsCases();
/// The table "rows" over a Data folder of the game, only read, with host_rows.dll of the folder of the test.
void RowsOfData(const std::wstring& data, const std::wstring& folder);
/// The rows of one owner in a table, over tables made for it.
void RunsCases();
/// The same over the tables of the game, once the client has read them.
void RunsOfData();
/// Opens the archives of a Data folder of the game, only to read. False when it has none.
bool OpenData(const std::filesystem::path& data);
/// Says what every table of the client answers over a Data folder, one line for each, then the time of their reading.
void TablesOfData(const std::wstring& data);
/// The table "spells", while the tables serve and the client has read no table of the game. It leaves categories of tools
/// from the number 100 on.
void SpellsCases();
/// The buttons of the mouse and the sliders in the table "widgets", and textures by the number of their file, while the tables serve. It
/// leaves no storage.
void WidgetsCases();
/// The table "stages", while the tables serve, on frames whose models are in no file. It leaves no stage.
void StagesCases();
/// The table "amounts", while the tables serve. It leaves the real numbers.
void AmountsCases();
/// The table "drawing", while the tables serve, on frames, textures and shapes made for it.
void DrawingCases();
/// The same table asked by the scripts through host_drawing.dll of the folder of the test, until that DLL goes. The tables
/// are published anew.
void DrawingHostCases(const std::wstring& folder);
/// What an extension may do on the login screens, until the DLL of a host goes, one of the folder of the test. The tables are
/// published anew, and the script context is a new one.
void LoginCases(const std::wstring& folder);
/// The table "addons" and the list of addons of the client, until the DLL of a host goes, one of the folder of the test. The tables
/// are published anew, and the script context is a new one.
void AddonsCases(const std::wstring& folder);
/// The scripts that lead missiles, while there is a script context. It leaves the newer table empty.
void MotionCases();
/// Every script of the two tables of motions of a folder that has them in its folder DBFilesClient, only read. The script
/// context is a new one.
void MotionsOfFolder(const std::string& folder);
/// The rows of the animations and of the emotes, and what the game asks of them. It leaves both tables empty.
void EmoteCases();
/// The table "characters": the client asks a server that is not there, whose answers are made by the test. The tables are
/// published anew, and the script context is a new one before and after.
void CharactersCases();
/// The end of a connection an extension asked for, over sockets of this computer. The connection of the client is there, and
/// joined to nothing.
void ConnectionCases();
/// A character shows its first look: the function of set_shown is called when there is one.
void ShowLook();
/// The table "variables" with settings, files and a script context of its own, and `probe`, the DLL of the test. The
/// settings of the client are gone before and after it, and the tables no longer serve.
void VariablesCases(const std::wstring& probe);
/// The table "xml", while the tables serve: the archive of the test is open, and the script context in place. The
/// interface of the client runs for it on a graphics device that draws nothing.
void XmlCases();
