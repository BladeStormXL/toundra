#pragma once

#include <string>

class StartWindow;

/**
 * Where the client takes its files from in place of the MPQ archives (StorageFiles), and its settings.
 *
 * `storageFolder` names a storage on this computer. Without it `storageAddress`, of realmlist.wtf, names a web server that has one: its files are
 * kept in Data, and what a start needs comes before the login screen. Without either the archives are read.
 *
 * All of it is for the main thread.
 */
namespace ClientStorage {

/// Reads realmlist.wtf and registers the settings.
void ReadSettings();
/// Whether the files come from a web server.
bool HasServer();

/** What the files that are on their way wait for. */
enum class Obstacle {
    None,
    Silent, ///< the server does not answer
    DiskFull,
};

Obstacle GetObstacle();
/// What the loading screen says of it, empty for none.
std::string GetObstacleText(Obstacle obstacle);
/// What it says while the server lets the character go.
std::string GetLeavingText();
/// Whether the player closed the game while it waited: nothing comes any more.
bool IsClosing();
/// Whether they come from the MPQ archives: the settings name neither a folder nor a server.
bool UsesArchives();

/**
 * Opens the storage the settings name. True when the client can go on: with the storage, or with the archives when none is named.
 * False with a text for the player, or without one when the player stopped it: a storage that is named and cannot be read is never
 * replaced by archives.
 */
bool Open(std::string& error);
/**
 * Has the extensions of the server be those of its storage, before the extension host is loaded. False as Open.
 *
 * With a folder, with archives, and with a storage that has none, the ones that lie beside the client stay as they are.
 */
bool BringPrograms(std::string& error);
/// The language of a first start: the wanted one if the storage has it, else enUS if it has it, else the first it has. Once it is open.
const char* ChooseLanguage(const char* wanted);
/// From here on its files are found, for the language of the client, and those of the loose folders before them.
void Mount(const char* locale);

/**
 * With a server: asks the player, the first time for an address, and has what the start needs come. It goes on coming afterwards; a file
 * that is read meanwhile is waited for. False as Open.
 */
bool Fetch(std::string& error);
/// Waits for the programs of the graphics card. False when the player stopped: the client ends.
bool WaitForPrograms();
/// Waits for the rest of what the start needs, or for everything if the player chose so. False as WaitForPrograms.
bool WaitForStart();
/// The one window of the start, whether files come from a server or not.
StartWindow& GetWindow();

/// Follows the settings a script changes, and tells how the download goes in those it reads. As often as wanted.
void Tick();
/// No file comes any more, and what waits for one goes on without. For the end of the client, before anything waits for its threads.
void Stop();

} // namespace ClientStorage
