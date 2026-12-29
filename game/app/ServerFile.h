#pragma once

struct CVar;

/**
 * The file "realmlist.wtf" beside the program: the addresses of the server, in lines as those of Config.wtf (SET realmList "...",
 * SET storageAddress "..."). What it says goes before what the client kept of the last time, so it is the one place to change them; an
 * address that is changed in the game is written there. A file that cannot be read is never written.
 */
namespace ServerFile {

/// Sets what the file says, and registers storageAddress, storageProduct and storageKey, which are kept nowhere else: without their line they are empty.
/// Those Config.wtf still has are moved here once, when this file has neither.
void Read();
/// Whether the file has a line for a setting.
bool Has(const char* name);
/// Reads another file of settings, for a line this one does not have: it is not taken for a change by the player.
bool ReadOther(const char* path);
/// For CVar::Register of a setting that is kept in the file: a new value is written there, and the other lines stay as they are.
bool OnChanged(CVar* var, const char* before, const char* value, void* param);

} // namespace ServerFile
