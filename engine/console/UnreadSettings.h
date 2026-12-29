#pragma once

#include <cstdint>
#include <span>

/**
 * Settings of the 3.3.5 client that nothing in the code of the client reads any more.
 *
 * They are known to the console and to scripts, and a value is kept in the file of their scope: the interface of 3.3.5
 * and its addons read and write them, and a name that is missing is an error of theirs. None has limits, a callback or a
 * variable. One that the client begins to read again leaves this list.
 */
namespace UnreadSettings {

struct Setting {
    const char* name;
    const char* value;
    /// CVAR_ARCHIVE_SCOPE.
    uint32_t scope;
};

/// All of them.
std::span<const Setting> List();

/// Those of the machine. Called once at the start, after the settings that are read.
void RegisterOfMachine();

/// Those of an account and of a character. Called when the settings of a game are, which go with it.
void RegisterOfGame();

} // namespace UnreadSettings
