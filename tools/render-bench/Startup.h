#pragma once

#include <string>
#include <vector>

/**
 * What the engine and the world need before they run, as the client's own start-up (game/app/Client.cpp) without the
 * login, the interface and the network.
 */

/**
 * Finds the locale and opens the archives, in the client's order.
 *
 * @param basePath    the folder that holds Data, with a trailing backslash; it is only read
 * @param storage     a storage to take the files from in place of the archives of Data; empty for the archives
 * @param catalogue   the file the list of the files of the storage is kept in
 * @return            false with a required archive missing, or without the storage
 */
bool StartupOpenData(const char* basePath, const std::string& storage, const std::string& catalogue);
void StartupCloseData();

/** The names of the files of the open archives that end with the extension, in lower case, each once, sorted. */
void StartupListFiles(const char* extension, std::vector<std::string>& names);

/** The textures, the models and the screen, once the device exists, in the interactive event context. */
void StartupInitializeServices();
void StartupDestroyServices();
