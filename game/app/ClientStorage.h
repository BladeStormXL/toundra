#pragma once

#include <string>

/**
 * The settings of the storage the client takes its files from in place of the MPQ archives (StorageFiles): `storageFolder`,
 * `storageProduct` and `storageLooseFolders`.
 */
namespace ClientStorage {

/**
 * Registers the settings and opens the storage they name. True when the client can go on: with the storage, or with the archives
 * when none is named. False with a text for the player: a storage that is named and cannot be read is never replaced by archives.
 */
bool Open(std::string& error);
/// From here on its files are found, for the language of the client, and those of the loose folders before them.
void Mount(const char* locale);

} // namespace ClientStorage
