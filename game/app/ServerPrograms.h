#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace Casc {

class ServerSource;
class Storage;

}

struct StorageTexts;

/**
 * The extension host and the extensions a server gives with the files of the game, in its folder "Client": they are brought before the host is
 * loaded, so that they always go with the interface of the same storage. Their list is signed: see engine/programs.
 *
 * All of it is for the main thread.
 */
namespace ServerPrograms {

/** The server and its storage, open, and what to call it. */
struct Origin {
    Casc::ServerSource& server;
    const Casc::Storage& storage;
    /// Its name alone, as a list names it.
    std::string host;
    /// As people read it.
    std::string address;
    /// The fingerprint written beside the address, empty for none.
    std::string givenKey;
    /// Where what is known of the server is kept.
    std::filesystem::path folder;
};

/**
 * Has the programs of the folder of the client be those of the storage, if it has a list of them, and asks the player before the first ones of a
 * server. False when the client must not go on: with a text for the player, or without one when the player stopped it.
 */
bool Bring(const Origin& origin, const StorageTexts& texts, std::string& error);
/**
 * For a client whose programs come from no list: ends a change that was cut, and nothing else. False as Bring.
 *
 * @param isTheirs  the player looks after the folder: what cannot be ended is only said in the log
 */
bool FinishChange(const StorageTexts& texts, bool isTheirs, std::string& error);
/// Writes what was done in the log of the extensions and in log.txt of Extensions.server. Once the host was loaded, or will not be.
void TellLog();
/// The host has loaded its extensions: another client may change the programs from here on.
void LetGo();

} // namespace ServerPrograms
