#pragma once

#include <cstdint>

/**
 * What the scripts of both interfaces, the login screen's and the game's, hear of the download of the files (ClientStorage): the functions
 * and the event of the newer clients, and an event with the amounts. DEVELOPMENT.md lists them.
 */
namespace DownloadScript {

/** How the download goes, as the settings storageState, storageDone, storageTotal and storageSpeed have it. */
struct Progress {
    int32_t state = 0;
    /// Of what is downloaded while the game is played.
    uint64_t bytesDone = 0;
    uint64_t bytesTotal = 0;
    uint64_t bytesPerSecond = 0;
    /// Something around the player waits for its file.
    bool isAwaited = false;

    bool operator==(const Progress&) const = default;
};

void RegisterFunctions();
void UnregisterFunctions();
/// Has the interface that is loaded hear of what changed since the last call. For the main thread.
void Tell(const Progress& progress);

} // namespace DownloadScript
